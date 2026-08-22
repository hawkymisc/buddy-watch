// SPDX-License-Identifier: MIT
// Mode launcher for the M5Stack StopWatch Dev Kit C152.
//
// Boots into a small menu, lets the user pick a firmware mode, then hands the
// main loop to that mode. Codex Micro mode is the upstream
// digitsisyph/codex-micro-stopwatch firmware; Claude Buddy mode is reserved.

#include <Arduino.h>
#include <M5Unified.h>
#include <Preferences.h>
#include <Wire.h>

#include "ModeLauncher.h"
#include "apps/ClaudeBuddyApp.h"
#include "apps/CodexMicroApp.h"
#include "apps/UnifiedApp.h"

namespace {

using mode_launcher::Mode;

constexpr uint8_t kMenuBrightness = 120;
constexpr uint8_t kSelectHapticIntensity = 176;
constexpr uint32_t kSelectHapticMs = 40;
constexpr uint32_t kRejectHapticMs = 90;
constexpr uint32_t kReturnToMenuHoldMs = 2500;
constexpr char kPrefsNamespace[] = "launcher";
constexpr char kPrefsLastMode[] = "last_mode";

// Palette shared with DashboardUi.h so the menu feels like the same device.
constexpr uint16_t kBackground = 0x0000;
constexpr uint16_t kPanel = 0x10C4;
constexpr uint16_t kPanelPressed = 0x1946;
constexpr uint16_t kText = 0xEF7E;
constexpr uint16_t kMuted = 0x7C53;
constexpr uint16_t kAccent = 0x16B6;

// C152 power tree (official mapping): M5PM1 @0x6E owns the 3.3 V LDO/DCDC,
// M5IOE1 @0x4F owns the shared L3B rail (P8: AMOLED/touch/audio/motor), the
// touch reset (P4) and the panel reset (P5). Both chips keep their state
// across an ESP32 reset, so a rail left off by a previous mode's desk sleep
// would make M5GFX's StopWatch probe fail (no CST820 ACK) on the next boot.
constexpr int kStopWatchSda = 47;
constexpr int kStopWatchScl = 48;
constexpr uint8_t kPm1Addr = 0x6E;
constexpr uint8_t kIoe1Addr = 0x4F;
constexpr uint8_t kIoeMaskRailAndResets = 0b10011101;  // P1 MUX, P3 AUDIO_EN, P4 TP_RST, P5 OLED_RST, P8 L3B_EN
constexpr uint8_t kIoeOutHigh = 0b10011001;            // P1, P4, P5, P8 high
constexpr uint8_t kIoeMaskResets = 0b00011000;         // P4, P5

M5Canvas canvas(&M5.Display);
Preferences prefs;
Mode activeMode = Mode::None;
Mode lastMode = Mode::None;
int pressedEntry = -1;
bool touchTracking = false;
uint32_t bothButtonsSinceMs = 0;
bool bothButtonsHeld = false;

bool i2cWrite8(uint8_t addr, uint8_t reg, uint8_t value) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

int i2cRead8(uint8_t addr, uint8_t reg) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return -1;
  if (Wire.requestFrom(addr, static_cast<uint8_t>(1)) != 1) return -1;
  return Wire.read();
}

// Mirrors the register sequence M5GFX applies once its StopWatch probe has
// succeeded, but runs it *before* the probe so the probe can succeed.
void prepareStopWatchRails() {
  Wire.begin(kStopWatchSda, kStopWatchScl, 100000);
  const int pm1Cfg = i2cRead8(kPm1Addr, 0x06);
  const int ioeOut = i2cRead8(kIoe1Addr, 0x05);
  Serial.printf("LAUNCHER rails pm1_pwr_cfg=0x%02X ioe1_out_l=0x%02X l3b=%d\n", pm1Cfg,
                ioeOut, ioeOut < 0 ? -1 : ((ioeOut >> 7) & 1));
  bool ok = pm1Cfg >= 0 && ioeOut >= 0;
  ok &= i2cWrite8(kPm1Addr, 0x09, 0x00);  // PM1: no I2C idle sleep
  ok &= i2cWrite8(kPm1Addr, 0x0A, 0x00);  // PM1: watchdog off
  ok &= i2cWrite8(kPm1Addr, 0x06, static_cast<uint8_t>((pm1Cfg < 0 ? 0 : pm1Cfg) | 0x17));
  ok &= i2cWrite8(kIoe1Addr, 0x23, 0x00);  // IOE1: no I2C sleep
  const int drv = i2cRead8(kIoe1Addr, 0x13);
  const int mode = i2cRead8(kIoe1Addr, 0x03);
  ok &= i2cWrite8(kIoe1Addr, 0x13, static_cast<uint8_t>((drv < 0 ? 0 : drv) & ~kIoeMaskRailAndResets));
  ok &= i2cWrite8(kIoe1Addr, 0x03, static_cast<uint8_t>((mode < 0 ? 0 : mode) | kIoeMaskRailAndResets));
  const uint8_t base = static_cast<uint8_t>((ioeOut < 0 ? 0 : ioeOut) | kIoeOutHigh);
  ok &= i2cWrite8(kIoe1Addr, 0x05, base);
  delay(10);
  ok &= i2cWrite8(kIoe1Addr, 0x05, static_cast<uint8_t>(base & ~kIoeMaskResets));  // reset TP + OLED
  delay(8);
  ok &= i2cWrite8(kIoe1Addr, 0x05, base);
  delay(30);  // CST820 boot time before M5GFX probes it
  Wire.end();
  Serial.printf("LAUNCHER rails prepared ok=%d\n", ok ? 1 : 0);
}

void pulseHaptic(uint32_t durationMs) {
  M5.Power.setVibration(kSelectHapticIntensity);
  delay(durationMs);
  M5.Power.setVibration(0);
}

void drawMenu() {
  canvas.fillScreen(kBackground);
  canvas.setTextDatum(middle_center);
  canvas.setTextWrap(false);

  canvas.setFont(&fonts::FreeSans12pt7b);
  canvas.setTextColor(kMuted, kBackground);
  canvas.drawString("M5 STOPWATCH", mode_launcher::kPanelWidth / 2, 74);
  canvas.setFont(&fonts::FreeSansBold18pt7b);
  canvas.setTextColor(kText, kBackground);
  canvas.drawString("Select mode", mode_launcher::kPanelWidth / 2, 108);

  for (int i = 0; i < mode_launcher::kEntryCount; ++i) {
    const auto& entry = mode_launcher::kEntries[i];
    const int top = mode_launcher::pillTop(i);
    const int centerY = top + mode_launcher::kPillHeight / 2;
    const bool pressed = pressedEntry == i;
    const uint16_t fill = pressed ? kPanelPressed : kPanel;
    canvas.fillRoundRect(mode_launcher::kPillLeft, top,
                         mode_launcher::kPillWidth, mode_launcher::kPillHeight,
                         mode_launcher::kPillHeight / 2, fill);
    if (entry.mode == lastMode && entry.available) {
      canvas.drawRoundRect(mode_launcher::kPillLeft, top,
                           mode_launcher::kPillWidth,
                           mode_launcher::kPillHeight,
                           mode_launcher::kPillHeight / 2, kAccent);
    }
    canvas.setFont(&fonts::FreeSansBold18pt7b);
    canvas.setTextColor(entry.available ? kText : kMuted, fill);
    canvas.drawString(entry.title, mode_launcher::kPanelWidth / 2,
                      centerY - 12);
    canvas.setFont(&fonts::FreeSans9pt7b);
    canvas.setTextColor(entry.available ? kAccent : kMuted, fill);
    canvas.drawString(entry.subtitle, mode_launcher::kPanelWidth / 2,
                      centerY + 20);
  }

  canvas.setFont(&fonts::FreeSans9pt7b);
  canvas.setTextColor(kMuted, kBackground);
  canvas.drawString("A: Codex Micro   B: Claude Buddy",
                    mode_launcher::kPanelWidth / 2, 404);
  canvas.drawString("Hold A+B 2.5s in a mode to return",
                    mode_launcher::kPanelWidth / 2, 426);
  canvas.pushSprite(0, 0);
}

void launch(Mode mode) {
  activeMode = mode;
  prefs.putUChar(kPrefsLastMode, static_cast<uint8_t>(mode));
  Serial.printf("LAUNCHER mode=%s\n", mode_launcher::modeName(mode));
  pulseHaptic(kSelectHapticMs);
  canvas.deleteSprite();  // the mode allocates its own framebuffer
  M5.Display.fillScreen(kBackground);

  switch (mode) {
    case Mode::CodexMicro:
      codex_micro_app::setup();
      break;
    case Mode::ClaudeBuddy:
      claude_buddy_app::setup();
      break;
    case Mode::Unified:
      unified_app::setup();
      break;
    case Mode::None:
      // Unreachable: selectable() gates the menu. Fall back to the menu.
      activeMode = Mode::None;
      Serial.println("LAUNCHER mode unavailable; staying in menu");
      break;
  }
}

void selectEntry(int index) {
  if (!mode_launcher::selectable(index)) {
    if (index >= 0) {
      Serial.printf("LAUNCHER rejected=%s\n",
                    mode_launcher::modeName(mode_launcher::kEntries[index].mode));
      pulseHaptic(kRejectHapticMs);
    }
    return;
  }
  launch(mode_launcher::kEntries[index].mode);
}

void menuLoop() {
  M5.update();

  const auto touch = M5.Touch.getDetail();
  if (touch.wasPressed()) {
    touchTracking = true;
    pressedEntry = mode_launcher::entryAtPoint(touch.x, touch.y);
    Serial.printf("LAUNCHER touch x=%d y=%d entry=%d\n", touch.x, touch.y,
                  pressedEntry);
    drawMenu();
  }
  if (touch.wasReleased() && touchTracking) {
    touchTracking = false;
    const int released = mode_launcher::entryAtPoint(touch.x, touch.y);
    const int chosen = released == pressedEntry ? released : -1;
    pressedEntry = -1;
    if (chosen >= 0) {
      selectEntry(chosen);
    }
    if (activeMode == Mode::None) drawMenu();
  }

  if (M5.BtnA.wasClicked()) selectEntry(1);
  if (M5.BtnB.wasClicked()) selectEntry(2);
  delay(8);
}

// Holding both physical keys inside a mode reboots into the menu. The mode
// already called M5.update() this iteration, so the button state is fresh.
void updateReturnToMenu() {
  const bool both = M5.BtnA.isPressed() && M5.BtnB.isPressed();
  if (!both) {
    bothButtonsHeld = false;
    return;
  }
  const uint32_t now = millis();
  if (!bothButtonsHeld) {
    bothButtonsHeld = true;
    bothButtonsSinceMs = now;
    return;
  }
  if (now - bothButtonsSinceMs < kReturnToMenuHoldMs) return;
  Serial.println("LAUNCHER return_to_menu=restart");
  if (activeMode == Mode::CodexMicro) codex_micro_app::releaseControls();
  if (activeMode == Mode::ClaudeBuddy) claude_buddy_app::releaseControls();
  if (activeMode == Mode::Unified) unified_app::releaseControls();
  Serial.flush();
  pulseHaptic(kRejectHapticMs);
  esp_restart();
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.println("M5 StopWatch mode launcher boot");

  auto config = M5.config();
  config.clear_display = true;
#if defined(CODEX_STOPWATCH_USB_MIC)
  // Parity with upstream: the optional USB-mic image uses the internal mic
  // and disables the speaker. Not built by this repository today.
  config.internal_spk = false;
  config.internal_mic = true;
#endif
  prepareStopWatchRails();
  Serial.println("LAUNCHER step=m5_begin");
  M5.begin(config);
  Serial.println("LAUNCHER step=m5_begun");
  M5.Display.setRotation(0);
  M5.Display.setBrightness(kMenuBrightness);
  M5.Display.setTextWrap(false);

  Serial.println("LAUNCHER step=prefs");
  if (!prefs.begin(kPrefsNamespace, false)) {
    Serial.println("LAUNCHER prefs open failed; last mode not persisted");
  }
  lastMode = static_cast<Mode>(prefs.getUChar(kPrefsLastMode, 0));
  if (lastMode != Mode::CodexMicro && lastMode != Mode::ClaudeBuddy && lastMode != Mode::Unified) {
    lastMode = Mode::None;
  }

  Serial.println("LAUNCHER step=canvas");
  canvas.setColorDepth(16);
  canvas.setPsram(true);
  if (canvas.createSprite(M5.Display.width(), M5.Display.height()) == nullptr) {
    M5.Display.fillScreen(kBackground);
    M5.Display.setTextColor(TFT_RED);
    M5.Display.setTextDatum(middle_center);
    M5.Display.drawString("Canvas allocation failed", M5.Display.width() / 2,
                          M5.Display.height() / 2);
    Serial.println("LAUNCHER canvas allocation failed");
    while (true) delay(1000);
  }
  Serial.println("LAUNCHER step=draw");
  drawMenu();
  Serial.printf("LAUNCHER_READY last_mode=%s\n",
                mode_launcher::modeName(lastMode));
#if defined(LAUNCHER_AUTOSTART)
  // Development aid: -DLAUNCHER_AUTOSTART=1 (Codex) / 2 (Claude) skips the
  // menu so a mode can be exercised over serial without touching the device.
  Serial.println("LAUNCHER autostart (build flag)");
  launch(static_cast<Mode>(LAUNCHER_AUTOSTART));
#endif
}

void loop() {
  switch (activeMode) {
    case Mode::CodexMicro:
      codex_micro_app::loop();
      updateReturnToMenu();
      break;
    case Mode::ClaudeBuddy:
      claude_buddy_app::loop();
      updateReturnToMenu();
      break;
    case Mode::Unified:
      unified_app::loop();
      updateReturnToMenu();
      break;
    case Mode::None:
      menuLoop();
      break;
  }
}
