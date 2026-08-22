// SPDX-License-Identifier: MIT
#include "apps/BuddyCore.h"

#include <Arduino.h>
#include <M5Unified.h>
#include <Preferences.h>

#include "apps/BuddyBle.h"

namespace buddy_core {
namespace {

constexpr size_t kLineCapacity = 4608;
constexpr char kPrefsNamespace[] = "buddy";

Preferences prefs;
DynamicJsonDocument json(buddy_state::kJsonCapacity);
buddy_state::Snapshot snap;
char lineBuf[kLineCapacity];
size_t lineLen = 0;
bool lineOverflow = false;
char txBuf[512];
uint16_t approvalCount = 0;
uint16_t denialCount = 0;
uint32_t promptShownAt = 0;
bool wasLive = false;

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
      approvalCount,
      denialCount,
  };
  send(txBuf, buddy_state::buildStatus(txBuf, sizeof(txBuf), in));
}

void saveStats() {
  prefs.putUShort("appr", approvalCount);
  prefs.putUShort("deny", denialCount);
}

void handleLine(const char* line, uint32_t now, Events& ev) {
  const buddy_state::Outcome o = buddy_state::applyLine(line, snap, now, json);
  switch (o.kind) {
    case buddy_state::Kind::Invalid:
      Serial.printf("BUDDY rx invalid len=%u\n", static_cast<unsigned>(strlen(line)));
      return;
    case buddy_state::Kind::Snapshot:
      if (o.promptArrived) {
        promptShownAt = now;
        ev.promptArrived = true;
        Serial.printf("BUDDY prompt id=%s tool=%s\n", snap.prompt.id, snap.prompt.tool);
      }
      if (o.promptCleared) {
        ev.promptCleared = true;
        Serial.println("BUDDY prompt cleared by desktop");
      }
      return;
    case buddy_state::Kind::Time:
      ev.timeSynced = true;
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

}  // namespace

void begin() {
  if (!prefs.begin(kPrefsNamespace, false)) {
    Serial.println("BUDDY prefs open failed; stats will not persist");
  }
  approvalCount = prefs.getUShort("appr", 0);
  denialCount = prefs.getUShort("deny", 0);
  prefs.getString("name", snap.name, sizeof(snap.name));
  if (!snap.name[0]) strncpy(snap.name, "Buddy", sizeof(snap.name));
  prefs.getString("owner", snap.owner, sizeof(snap.owner));
}

Events poll(uint32_t now) {
  Events ev;
  while (buddy_ble::available()) {
    const int c = buddy_ble::read();
    if (c < 0) break;
    if (c == '\n' || c == '\r') {
      if (lineOverflow) {
        Serial.println("BUDDY rx line dropped: too long");
        lineOverflow = false;
      } else if (lineLen > 0 && lineBuf[0] == '{') {
        lineBuf[lineLen] = 0;
        handleLine(lineBuf, now, ev);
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
  const bool live = buddy_state::connected(snap, now);
  if (live != wasLive) {
    ev.linkChanged = true;
    ev.linkLive = live;
    wasLive = live;
    Serial.printf("BUDDY claude_link=%s\n", live ? "live" : "lost");
  }
  return ev;
}

const buddy_state::Snapshot& snapshot() { return snap; }
bool claudeLive(uint32_t now) { return buddy_state::connected(snap, now); }

bool decide(bool approve, const char* expectedId, uint32_t* responseMs) {
  if (!snap.prompt.active) return false;
  if (expectedId && strcmp(expectedId, snap.prompt.id) != 0) {
    Serial.printf("BUDDY decision ignored: prompt changed (%s -> %s)\n", expectedId,
                  snap.prompt.id);
    return false;
  }
  const uint32_t elapsed = millis() - promptShownAt;
  send(txBuf, buddy_state::buildPermission(txBuf, sizeof(txBuf), snap.prompt.id, approve));
  Serial.printf("BUDDY decision=%s id=%s response_ms=%lu\n", approve ? "once" : "deny",
                snap.prompt.id, static_cast<unsigned long>(elapsed));
  if (approve) approvalCount++; else denialCount++;
  saveStats();
  // Clear locally so a double press cannot answer twice; the next heartbeat
  // confirms the desktop's view either way.
  snap.prompt = buddy_state::Prompt{};
  if (responseMs) *responseMs = elapsed;
  return true;
}

uint16_t approvals() { return approvalCount; }
uint16_t denials() { return denialCount; }
uint32_t promptShownAtMs() { return promptShownAt; }

}  // namespace buddy_core
