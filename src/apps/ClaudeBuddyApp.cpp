// SPDX-License-Identifier: MIT
// Claude Desktop Hardware Buddy mode for the M5Stack StopWatch C152.
// Protocol: https://github.com/anthropics/claude-desktop-buddy/blob/main/REFERENCE.md

#include "apps/ClaudeBuddyApp.h"

#include <Arduino.h>
#include <M5Unified.h>
#include <Preferences.h>
#include <esp_mac.h>
#include <esp_system.h>

#include <cmath>

#include "BuddyState.h"
#include "apps/BuddyBle.h"

namespace claude_buddy_app {
namespace {

constexpr int kW = 466;
constexpr int kH = 466;
constexpr int kCx = 233;
constexpr uint8_t kActiveBrightness = 120;
constexpr uint8_t kDimBrightness = 16;
constexpr uint32_t kDimAfterMs = 30000;
constexpr uint32_t kFrameMs = 50;
constexpr uint32_t kHeartMs = 1500;
constexpr uint32_t kDecisionBannerMs = 1200;
constexpr uint8_t kHaptic = 176;
constexpr size_t kLineCapacity = 4608;
constexpr char kPrefsNamespace[] = "buddy";

// Approve / deny pills on the prompt screen.
constexpr int kPillTop = 366;
constexpr int kPillHeight = 66;
constexpr int kApproveLeft = 52;
constexpr int kDenyLeft = 246;
constexpr int kPillWidth = 168;

uint16_t kBackground, kPanel, kText, kMuted, kAccent, kAccentDim, kGreen, kRed,
    kBlue, kPink, kTrack;

M5Canvas canvas(&M5.Display);
Preferences prefs;
DynamicJsonDocument json(buddy_state::kJsonCapacity);
buddy_state::Snapshot snap;
char lineBuf[kLineCapacity];
size_t lineLen = 0;
bool lineOverflow = false;
char deviceName[24] = "Claude Watch";
char txBuf[512];

uint16_t approvals = 0;
uint16_t denials = 0;
uint32_t promptShownAtMs = 0;
uint32_t heartUntilMs = 0;
uint32_t decisionBannerUntilMs = 0;
bool decisionWasApprove = false;
uint32_t lastActivityMs = 0;
uint8_t appliedBrightness = kActiveBrightness;
uint32_t lastFrameMs = 0;
bool transcriptPage = false;
bool hapticActive = false;
uint32_t hapticUntilMs = 0;
int pressedPill = 0;  // 0 none, 1 approve, 2 deny
char pressedPromptId[sizeof(buddy_state::Prompt::id)] = "";
bool touchTracking = false;
bool wasConnected = false;
uint32_t lastPasskey = 0;

void startHaptic(uint32_t ms) {
  M5.Power.setVibration(kHaptic);
  hapticActive = true;
  hapticUntilMs = millis() + ms;
}

void updateHaptic() {
  if (!hapticActive || static_cast<int32_t>(millis() - hapticUntilMs) < 0) return;
  M5.Power.setVibration(0);
  hapticActive = false;
}

void chime(uint16_t freq, uint32_t ms) { M5.Speaker.tone(freq, ms); }

void send(const char* s, int len) {
  if (len <= 0) return;
  buddy_ble::write(reinterpret_cast<const uint8_t*>(s), static_cast<size_t>(len));
}

void sendAck(const char* cmd, bool ok, const char* error = nullptr) {
  send(txBuf, buddy_state::buildAck(txBuf, sizeof(txBuf), cmd, ok, 0, error));
}

void sendStatus() {
  const int level = M5.Power.getBatteryLevel();
  const int current = M5.Power.getBatteryCurrent();  // M5Unified: +charging
  buddy_state::StatusInput in{
      snap.name,
      snap.owner,
      buddy_ble::secure(),
      level < 0 ? 0 : level,
      M5.Power.getBatteryVoltage(),
      -current,
      M5.Power.getVBUSVoltage() > 4000,
      millis() / 1000,
      ESP.getFreeHeap(),
      approvals,
      denials,
  };
  send(txBuf, buddy_state::buildStatus(txBuf, sizeof(txBuf), in));
}

void saveStats() {
  prefs.putUShort("appr", approvals);
  prefs.putUShort("deny", denials);
}

bool noteActivity() {
  lastActivityMs = millis();
  if (appliedBrightness == kActiveBrightness) return true;
  appliedBrightness = kActiveBrightness;
  M5.Display.setBrightness(kActiveBrightness);
  return false;  // the waking tap is swallowed
}

// `expectedId` binds the decision to the prompt that was on screen when the
// gesture started; a prompt swapped in by a heartbeat mid-gesture is not
// answered by accident.
void decide(bool approve, const char* expectedId) {
  if (!snap.prompt.active) return;
  if (expectedId && strcmp(expectedId, snap.prompt.id) != 0) {
    Serial.printf("BUDDY decision ignored: prompt changed (%s -> %s)\n", expectedId,
                  snap.prompt.id);
    return;
  }
  const uint32_t responseMs = millis() - promptShownAtMs;
  send(txBuf, buddy_state::buildPermission(txBuf, sizeof(txBuf), snap.prompt.id, approve));
  Serial.printf("BUDDY decision=%s id=%s response_ms=%lu\n",
                approve ? "once" : "deny", snap.prompt.id,
                static_cast<unsigned long>(responseMs));
  if (approve) {
    approvals++;
    if (responseMs < 5000) heartUntilMs = millis() + kHeartMs;
  } else {
    denials++;
  }
  saveStats();
  decisionWasApprove = approve;
  decisionBannerUntilMs = millis() + kDecisionBannerMs;
  // Clear locally so a double press cannot answer twice; the next heartbeat
  // confirms the desktop's view either way.
  snap.prompt = buddy_state::Prompt{};
  startHaptic(45);
}

void handleLine(const char* line) {
  const uint32_t now = millis();
  const buddy_state::Outcome o = buddy_state::applyLine(line, snap, now, json);
  switch (o.kind) {
    case buddy_state::Kind::Invalid:
      Serial.printf("BUDDY rx invalid len=%u\n", static_cast<unsigned>(strlen(line)));
      return;
    case buddy_state::Kind::Snapshot:
      if (o.promptArrived) {
        promptShownAtMs = now;
        transcriptPage = false;
        noteActivity();
        startHaptic(120);
        chime(1800, 70);
        Serial.printf("BUDDY prompt id=%s tool=%s\n", snap.prompt.id, snap.prompt.tool);
      }
      if (o.promptCleared) Serial.println("BUDDY prompt cleared by desktop");
      return;
    case buddy_state::Kind::Time:
      Serial.println("BUDDY time synced");
      return;
    case buddy_state::Kind::Turn:
      return;
    case buddy_state::Kind::Ignored:
      if (o.cmd[0]) Serial.printf("BUDDY cmd=%s ignored\n", o.cmd);
      return;
    case buddy_state::Kind::Command:
      break;
  }
  if (o.wantsStatus) {
    sendStatus();
  } else if (o.wantsUnpair) {
    buddy_ble::clearBonds();
    sendAck("unpair", true);
  } else if (o.needsAck) {
    if (strcmp(o.cmd, "name") == 0 && o.ackOk) prefs.putString("name", snap.name);
    if (strcmp(o.cmd, "owner") == 0 && o.ackOk) prefs.putString("owner", snap.owner);
    sendAck(o.cmd, o.ackOk, o.ackOk ? nullptr : "unsupported");
  }
}

void pumpBle() {
  while (buddy_ble::available()) {
    const int c = buddy_ble::read();
    if (c < 0) break;
    if (c == '\n' || c == '\r') {
      if (lineOverflow) {
        Serial.println("BUDDY rx line dropped: too long");
        lineOverflow = false;
      } else if (lineLen > 0 && lineBuf[0] == '{') {
        lineBuf[lineLen] = 0;
        handleLine(lineBuf);
      }
      lineLen = 0;
      continue;
    }
    if (lineOverflow) continue;
    if (lineLen + 1 >= kLineCapacity) {
      lineOverflow = true;
      continue;
    }
    lineBuf[lineLen++] = static_cast<char>(c);
  }
}

// ---------------------------------------------------------------- drawing

void drawFace(buddy_state::Persona persona, uint32_t now) {
  const float t = now / 1000.0f;
  int bob = 0;
  uint16_t body = kAccent;
  switch (persona) {
    case buddy_state::Persona::Sleep:
      body = kAccentDim;
      bob = static_cast<int>(2.0f * sinf(t * 1.2f));
      break;
    case buddy_state::Persona::Idle:
      bob = static_cast<int>(4.0f * sinf(t * 2.0f));
      break;
    case buddy_state::Persona::Busy:
      bob = static_cast<int>(5.0f * sinf(t * 5.0f));
      break;
    case buddy_state::Persona::Attention:
      bob = static_cast<int>(6.0f * sinf(t * 9.0f));
      break;
  }
  const int cy = 186 + bob;
  const int bw = 168, bh = 124;
  canvas.fillRoundRect(kCx - bw / 2, cy - bh / 2, bw, bh, 44, body);
  // Little feet.
  canvas.fillRoundRect(kCx - 58, cy + bh / 2 - 6, 30, 16, 8, body);
  canvas.fillRoundRect(kCx + 28, cy + bh / 2 - 6, 30, 16, 8, body);

  const int ex = 34;  // eye x offset
  const int ey = cy - 6;
  const bool blink = persona != buddy_state::Persona::Sleep &&
                     (now % 3400) < 120;
  if (persona == buddy_state::Persona::Sleep || blink) {
    canvas.fillRoundRect(kCx - ex - 12, ey - 2, 24, 5, 2, kBackground);
    canvas.fillRoundRect(kCx + ex - 12, ey - 2, 24, 5, 2, kBackground);
  } else {
    const int r = persona == buddy_state::Persona::Attention ? 13 : 9;
    canvas.fillCircle(kCx - ex, ey, r, kBackground);
    canvas.fillCircle(kCx + ex, ey, r, kBackground);
    canvas.fillCircle(kCx - ex + 3, ey - 3, 3, kText);
    canvas.fillCircle(kCx + ex + 3, ey - 3, 3, kText);
  }
  // Mouth.
  if (persona == buddy_state::Persona::Attention) {
    canvas.fillCircle(kCx, cy + 28, 9, kBackground);
  } else if (persona == buddy_state::Persona::Sleep) {
    canvas.fillRoundRect(kCx - 8, cy + 26, 16, 4, 2, kBackground);
  } else {
    canvas.fillRoundRect(kCx - 16, cy + 24, 32, 5, 2, kBackground);
  }

  if (persona == buddy_state::Persona::Sleep) {
    canvas.setFont(&fonts::FreeSansBold12pt7b);
    canvas.setTextColor(kMuted, kBackground);
    canvas.setTextDatum(middle_center);
    const int phase = (now / 600) % 3;
    canvas.drawString("z", kCx + 100, cy - 60 - phase * 6);
    if (phase > 0) canvas.drawString("z", kCx + 116, cy - 82 - phase * 4);
  } else if (persona == buddy_state::Persona::Busy) {
    const int drop = static_cast<int>((now % 900) / 90);
    canvas.fillCircle(kCx + 96, cy - 40 + drop, 6, kBlue);
    canvas.fillTriangle(kCx + 96, cy - 54 + drop, kCx + 90, cy - 40 + drop,
                        kCx + 102, cy - 40 + drop, kBlue);
  } else if (persona == buddy_state::Persona::Attention) {
    canvas.setFont(&fonts::FreeSansBold24pt7b);
    canvas.setTextColor(kRed, kBackground);
    canvas.setTextDatum(middle_center);
    canvas.drawString("!", kCx + 104, cy - 62 + bob);
  }
  if (static_cast<int32_t>(now - heartUntilMs) < 0) {
    const float p = 1.0f - static_cast<float>(heartUntilMs - now) / kHeartMs;
    for (int i = 0; i < 3; ++i) {
      const int hx = kCx - 60 + i * 60;
      const int hy = cy - 80 - static_cast<int>(p * 50) - i * 8;
      canvas.fillCircle(hx - 6, hy, 7, kPink);
      canvas.fillCircle(hx + 6, hy, 7, kPink);
      canvas.fillTriangle(hx - 13, hy + 2, hx + 13, hy + 2, hx, hy + 16, kPink);
    }
  }
}

void drawHeader() {
  canvas.setTextDatum(middle_center);
  canvas.setFont(&fonts::FreeSans9pt7b);
  canvas.setTextColor(kMuted, kBackground);
  canvas.drawString("CLAUDE BUDDY", kCx, 56);
  canvas.setFont(&fonts::FreeSansBold12pt7b);
  canvas.setTextColor(kText, kBackground);
  char title[64];
  if (snap.owner[0]) {
    snprintf(title, sizeof(title), "%s  for %s", snap.name, snap.owner);
  } else {
    snprintf(title, sizeof(title), "%s", snap.name);
  }
  canvas.drawString(title, kCx, 84);
}

void drawFooter(bool connected, uint32_t now) {
  // Link + battery line.
  canvas.setFont(&fonts::FreeSans9pt7b);
  canvas.setTextDatum(middle_center);
  const char* link = !buddy_ble::connected() ? "BLE: advertising"
                     : buddy_ble::secure()   ? (connected ? "BLE: secure  Claude live"
                                                         : "BLE: secure  waiting")
                                             : "BLE: connected (unencrypted)";
  canvas.setTextColor(connected ? kGreen : kMuted, kBackground);
  canvas.drawString(link, kCx, 398);

  char line[48];
  const int battery = M5.Power.getBatteryLevel();
  const bool usb = M5.Power.getVBUSVoltage() > 4000;
  const int32_t sod = buddy_state::localSecondsOfDay(snap, now);
  if (sod >= 0) {
    snprintf(line, sizeof(line), "%02d:%02d   bat %d%%%s", sod / 3600, (sod / 60) % 60,
             battery, usb ? " USB" : "");
  } else {
    snprintf(line, sizeof(line), "bat %d%%%s", battery, usb ? " USB" : "");
  }
  canvas.setTextColor(kMuted, kBackground);
  canvas.drawString(line, kCx, 420);
}

void drawStatusLines() {
  canvas.setTextDatum(middle_center);
  canvas.setFont(&fonts::FreeSans12pt7b);
  canvas.setTextColor(kText, kBackground);
  char msg[40];
  snprintf(msg, sizeof(msg), "%.34s", snap.msg[0] ? snap.msg : "No Claude connected");
  canvas.drawString(msg, kCx, 292);

  char counts[64];
  snprintf(counts, sizeof(counts), "%u sessions   %u running   %u waiting",
           snap.total, snap.running, snap.waiting);
  canvas.setFont(&fonts::FreeSans9pt7b);
  canvas.setTextColor(kMuted, kBackground);
  canvas.drawString(counts, kCx, 322);

  char tokens[48];
  if (snap.tokensToday >= 1000) {
    snprintf(tokens, sizeof(tokens), "today %lu.%luk tokens   appr %u  deny %u",
             static_cast<unsigned long>(snap.tokensToday / 1000),
             static_cast<unsigned long>((snap.tokensToday % 1000) / 100), approvals,
             denials);
  } else {
    snprintf(tokens, sizeof(tokens), "today %lu tokens   appr %u  deny %u",
             static_cast<unsigned long>(snap.tokensToday), approvals, denials);
  }
  canvas.drawString(tokens, kCx, 346);
  canvas.drawString("tap: transcript   A+B hold: menu", kCx, 370);
}

void drawWrapped(const char* text, int y, int lineHeight, int maxLines, int maxChars) {
  char line[64];
  if (maxChars > static_cast<int>(sizeof(line)) - 1) maxChars = sizeof(line) - 1;
  const size_t len = strlen(text);
  size_t pos = 0;
  for (int i = 0; i < maxLines && pos < len; ++i) {
    size_t n = len - pos;
    if (n > static_cast<size_t>(maxChars)) n = maxChars;
    memcpy(line, text + pos, n);
    line[n] = 0;
    canvas.drawString(line, kCx, y + i * lineHeight);
    pos += n;
  }
}

void drawPrompt() {
  canvas.setTextDatum(middle_center);
  canvas.setFont(&fonts::FreeSans9pt7b);
  canvas.setTextColor(kRed, kBackground);
  canvas.drawString("PERMISSION REQUEST", kCx, 270);
  canvas.setFont(&fonts::FreeSansBold18pt7b);
  canvas.setTextColor(kText, kBackground);
  canvas.drawString(snap.prompt.tool, kCx, 300);
  canvas.setFont(&fonts::FreeSans9pt7b);
  canvas.setTextColor(kMuted, kBackground);
  drawWrapped(snap.prompt.hint, 330, 20, 2, 34);

  const uint16_t approveFill = pressedPill == 1 ? kGreen : kPanel;
  const uint16_t denyFill = pressedPill == 2 ? kRed : kPanel;
  canvas.fillRoundRect(kApproveLeft, kPillTop, kPillWidth, kPillHeight, kPillHeight / 2,
                       approveFill);
  canvas.drawRoundRect(kApproveLeft, kPillTop, kPillWidth, kPillHeight, kPillHeight / 2,
                       kGreen);
  canvas.fillRoundRect(kDenyLeft, kPillTop, kPillWidth, kPillHeight, kPillHeight / 2,
                       denyFill);
  canvas.drawRoundRect(kDenyLeft, kPillTop, kPillWidth, kPillHeight, kPillHeight / 2,
                       kRed);
  canvas.setFont(&fonts::FreeSansBold12pt7b);
  canvas.setTextColor(pressedPill == 1 ? kBackground : kGreen, approveFill);
  canvas.drawString("A  APPROVE", kApproveLeft + kPillWidth / 2, kPillTop + kPillHeight / 2);
  canvas.setTextColor(pressedPill == 2 ? kBackground : kRed, denyFill);
  canvas.drawString("B  DENY", kDenyLeft + kPillWidth / 2, kPillTop + kPillHeight / 2);
}

void drawDecisionBanner() {
  const uint16_t color = decisionWasApprove ? kGreen : kRed;
  canvas.fillRoundRect(kCx - 120, 356, 240, 56, 28, color);
  canvas.setFont(&fonts::FreeSansBold12pt7b);
  canvas.setTextColor(kBackground, color);
  canvas.setTextDatum(middle_center);
  canvas.drawString(decisionWasApprove ? "APPROVED" : "DENIED", kCx, 384);
}

void drawTranscript() {
  canvas.setTextDatum(middle_center);
  canvas.setFont(&fonts::FreeSans9pt7b);
  canvas.setTextColor(kMuted, kBackground);
  canvas.drawString("RECENT", kCx, 120);
  canvas.setTextDatum(middle_left);
  canvas.setFont(&fonts::FreeSans9pt7b);
  canvas.setTextColor(kText, kBackground);
  if (snap.entryCount == 0) {
    canvas.setTextDatum(middle_center);
    canvas.drawString("(nothing yet)", kCx, 200);
  }
  for (int i = 0; i < snap.entryCount; ++i) {
    char line[44];
    snprintf(line, sizeof(line), "%.40s", snap.entries[i]);
    canvas.drawString(line, 60, 160 + i * 44);
  }
  canvas.setTextDatum(middle_center);
  canvas.setTextColor(kMuted, kBackground);
  canvas.drawString("tap: back", kCx, 370);
}

void drawPasskey(uint32_t pk) {
  canvas.setTextDatum(middle_center);
  canvas.setFont(&fonts::FreeSans12pt7b);
  canvas.setTextColor(kMuted, kBackground);
  canvas.drawString("Type this passkey in Claude", kCx, 150);
  char digits[8];
  snprintf(digits, sizeof(digits), "%06lu", static_cast<unsigned long>(pk));
  canvas.setFont(&fonts::FreeSansBold24pt7b);
  canvas.setTextSize(2);
  canvas.setTextColor(kAccent, kBackground);
  canvas.drawString(digits, kCx, 236);
  canvas.setTextSize(1);
  canvas.setFont(&fonts::FreeSans9pt7b);
  canvas.setTextColor(kMuted, kBackground);
  canvas.drawString(deviceName, kCx, 320);
}

void drawScreen() {
  const uint32_t now = millis();
  const bool connected = buddy_state::connected(snap, now);
  const buddy_state::Persona persona = buddy_state::derive(snap, now);
  canvas.fillScreen(kBackground);
  canvas.setTextWrap(false);

  const uint32_t pk = buddy_ble::passkey();
  if (pk) {
    drawHeader();
    drawPasskey(pk);
    drawFooter(connected, now);
  } else if (transcriptPage) {
    drawHeader();
    drawTranscript();
    drawFooter(connected, now);
  } else {
    drawHeader();
    drawFace(persona, now);
    if (snap.prompt.active) {
      drawPrompt();
    } else {
      drawStatusLines();
      if (static_cast<int32_t>(now - decisionBannerUntilMs) < 0) drawDecisionBanner();
    }
    drawFooter(connected, now);
  }
  canvas.pushSprite(0, 0);
  lastFrameMs = now;
}

int pillAt(int x, int y) {
  if (!snap.prompt.active) return 0;
  if (y < kPillTop || y >= kPillTop + kPillHeight) return 0;
  if (x >= kApproveLeft && x < kApproveLeft + kPillWidth) return 1;
  if (x >= kDenyLeft && x < kDenyLeft + kPillWidth) return 2;
  return 0;
}

void updateDimming() {
  if (snap.prompt.active || buddy_ble::passkey()) {
    lastActivityMs = millis();
    return;
  }
  const uint8_t target = millis() - lastActivityMs >= kDimAfterMs ? kDimBrightness
                                                                    : kActiveBrightness;
  if (target != appliedBrightness) {
    appliedBrightness = target;
    M5.Display.setBrightness(target);
  }
}

}  // namespace

void setup() {
  Serial.println("Claude Buddy StopWatch boot");
  kBackground = canvas.color565(0, 0, 0);
  kPanel = canvas.color565(0x11, 0x18, 0x20);
  kText = canvas.color565(0xE8, 0xEE, 0xF5);
  kMuted = canvas.color565(0x7D, 0x8A, 0x98);
  kAccent = canvas.color565(0xD9, 0x77, 0x57);  // Claude terracotta
  kAccentDim = canvas.color565(0x6A, 0x3B, 0x2C);
  kGreen = canvas.color565(0x3D, 0xD6, 0x8C);
  kRed = canvas.color565(0xFF, 0x5D, 0x6C);
  kBlue = canvas.color565(0x5B, 0xB8, 0xFF);
  kPink = canvas.color565(0xFF, 0x8A, 0xB8);
  kTrack = canvas.color565(0x26, 0x32, 0x3D);

  M5.Display.setRotation(0);
  M5.Display.setBrightness(kActiveBrightness);
  M5.Speaker.setVolume(96);

  if (!prefs.begin(kPrefsNamespace, false)) {
    Serial.println("BUDDY prefs open failed; stats will not persist");
  }
  approvals = prefs.getUShort("appr", 0);
  denials = prefs.getUShort("deny", 0);
  prefs.getString("name", snap.name, sizeof(snap.name));
  if (!snap.name[0]) strncpy(snap.name, "Buddy", sizeof(snap.name));
  prefs.getString("owner", snap.owner, sizeof(snap.owner));

  canvas.setColorDepth(16);
  canvas.setPsram(true);
  if (canvas.createSprite(kW, kH) == nullptr) {
    M5.Display.fillScreen(TFT_BLACK);
    M5.Display.setTextColor(TFT_RED);
    M5.Display.setTextDatum(middle_center);
    M5.Display.drawString("Canvas allocation failed", kCx, kH / 2);
    Serial.println("BUDDY canvas allocation failed");
    while (true) delay(1000);
  }

  // Both modes run on the same chip, so by default they would share one BLE
  // address. macOS caches the GAP name and bond per address, and the Claude
  // Desktop picker only lists names starting with "Claude" — a watch first
  // bonded as "Codex Micro Watch" would therefore never appear. Give this mode
  // its own public address by setting the locally-administered bit on the
  // factory base MAC (must happen before the BT controller starts).
  uint8_t base[6] = {};
  esp_efuse_mac_get_default(base);
  base[0] |= 0x02;
  const esp_err_t macErr = esp_base_mac_addr_set(base);
  if (macErr != ESP_OK) {
    Serial.printf("BUDDY base mac override failed err=%d\n", static_cast<int>(macErr));
  }
  // REFERENCE.md: advertise a name starting with "Claude"; a MAC suffix keeps
  // several devices distinguishable in the desktop picker.
  uint8_t mac[6] = {};
  esp_read_mac(mac, ESP_MAC_BT);
  Serial.printf("BUDDY bt_mac=%02X:%02X:%02X:%02X:%02X:%02X\n", mac[0], mac[1], mac[2], mac[3],
                mac[4], mac[5]);
  snprintf(deviceName, sizeof(deviceName), "Claude Watch %02X%02X", mac[4], mac[5]);
  buddy_ble::begin(deviceName);

  lastActivityMs = millis();
  drawScreen();
  Serial.println("CLAUDE_BUDDY_STOPWATCH_READY");
}

void loop() {
  M5.update();
  pumpBle();
  const uint32_t now = millis();

  const uint32_t pk = buddy_ble::passkey();
  if (pk && !lastPasskey) {
    noteActivity();
    chime(1400, 60);
  }
  lastPasskey = pk;
  const bool connectedNow = buddy_state::connected(snap, now);
  if (connectedNow != wasConnected) {
    Serial.printf("BUDDY claude_link=%s\n", connectedNow ? "live" : "lost");
    wasConnected = connectedNow;
    if (connectedNow) noteActivity();
  }

  const auto touch = M5.Touch.getDetail();
  if (touch.wasPressed()) {
    if (noteActivity()) {
      touchTracking = true;
      pressedPill = pillAt(touch.x, touch.y);
      strncpy(pressedPromptId, snap.prompt.id, sizeof(pressedPromptId) - 1);
      pressedPromptId[sizeof(pressedPromptId) - 1] = 0;
    } else {
      startHaptic(20);
    }
  }
  if (touch.wasReleased() && touchTracking) {
    touchTracking = false;
    const int released = pillAt(touch.x, touch.y);
    if (pressedPill != 0 && released == pressedPill) {
      decide(pressedPill == 1, pressedPromptId);
    } else if (pressedPill == 0 && !snap.prompt.active && !pk) {
      transcriptPage = !transcriptPage;
      startHaptic(25);
    }
    pressedPill = 0;
  }

  // Physical keys: a press that only woke a dark screen is swallowed, same as
  // touch. (updateDimming keeps the screen lit while a prompt is pending, so
  // today this only matters if that policy changes.)
  if (M5.BtnA.wasClicked()) {
    if (noteActivity() && snap.prompt.active) decide(true, nullptr);
  }
  if (M5.BtnB.wasClicked()) {
    if (noteActivity() && snap.prompt.active) decide(false, nullptr);
  }

  updateDimming();
  updateHaptic();
  if (now - lastFrameMs >= kFrameMs) drawScreen();
  delay(8);
}

void releaseControls() {
  // No host-side key state to release; flush any haptic so the reboot is quiet.
  M5.Power.setVibration(0);
}

}  // namespace claude_buddy_app
