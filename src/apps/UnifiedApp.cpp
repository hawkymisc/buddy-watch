// SPDX-License-Identifier: MIT
#include "apps/UnifiedApp.h"

#include <Arduino.h>
#include <BLEServer.h>
#include <M5Unified.h>
#include <esp_mac.h>
#include <esp_system.h>

#include "apps/BuddyBle.h"
#include "apps/BuddyCore.h"
#include "apps/CodexMicroApp.h"

namespace unified_app {
namespace {

constexpr char kNusServiceUuid[] = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
char deviceName[24] = "Claude Watch";
bool hapticActive = false;
uint32_t hapticUntilMs = 0;

void attachBuddy(BLEServer* server) { buddy_ble::attach(server); }
void onLink(bool connected, uint16_t connId) {
  Serial.printf("UNIFIED link connected=%d conn_id=%u\n", connected ? 1 : 0, connId);
  // Codex keeps advertising for a second app-level connection; the Buddy
  // bridge only needs to know whether any link exists.
  buddy_ble::noteLink(connected);
}
void onMtu(uint16_t mtu) { buddy_ble::noteMtu(mtu); }

void startHaptic(uint32_t ms) {
  M5.Power.setVibration(176);
  hapticActive = true;
  hapticUntilMs = millis() + ms;
}

void updateHaptic() {
  if (!hapticActive || static_cast<int32_t>(millis() - hapticUntilMs) < 0) return;
  M5.Power.setVibration(0);
  hapticActive = false;
}

}  // namespace

void setup() {
  Serial.println("Unified Codex + Claude StopWatch boot");
  // Same locally-administered address as the standalone Claude Buddy mode so
  // macOS treats this as a fresh device (see docs/UNIFIED_MODE.md).
  uint8_t base[6] = {};
  esp_efuse_mac_get_default(base);
  base[0] |= 0x02;
  const esp_err_t macErr = esp_base_mac_addr_set(base);
  if (macErr != ESP_OK) {
    Serial.printf("UNIFIED base mac override failed err=%d\n", static_cast<int>(macErr));
  }
  uint8_t mac[6] = {};
  esp_read_mac(mac, ESP_MAC_BT);
  snprintf(deviceName, sizeof(deviceName), "Claude Watch %02X%02X", mac[4], mac[5]);
  Serial.printf("UNIFIED bt_mac=%02X:%02X:%02X:%02X:%02X:%02X name=%s\n", mac[0], mac[1],
                mac[2], mac[3], mac[4], mac[5], deviceName);

  buddy_core::begin();
  CodexMicroBle::Options options;
  options.deviceName = deviceName;
  options.serviceHook = attachBuddy;
  options.extraAdvertisedUuid = kNusServiceUuid;
  options.linkHook = onLink;
  options.mtuHook = onMtu;
  codex_micro_app::setup(options);
  Serial.println("UNIFIED_STOPWATCH_READY");
}

void loop() {
  codex_micro_app::loop();
  const uint32_t now = millis();
  const buddy_core::Events ev = buddy_core::poll(now);
  if (ev.promptArrived) {
    startHaptic(120);
    M5.Speaker.tone(1800, 70);
  }
  if (ev.linkChanged) {
    Serial.printf("UNIFIED claude=%s codex_ui=unchanged\n", ev.linkLive ? "live" : "lost");
  }
  updateHaptic();
}

void releaseControls() {
  M5.Power.setVibration(0);
  codex_micro_app::releaseControls();
}

}  // namespace unified_app
