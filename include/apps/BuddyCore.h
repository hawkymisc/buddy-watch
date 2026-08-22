// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

#include "BuddyState.h"

// UI-independent Claude Hardware Buddy glue: drains the NUS bridge, applies
// the protocol, answers commands, persists stats. Used by the standalone
// Claude Buddy mode and by the unified Codex + Claude mode.
namespace buddy_core {

struct Events {
  bool promptArrived = false;
  bool promptCleared = false;
  bool linkChanged = false;  // Claude heartbeat liveness flipped
  bool linkLive = false;
  bool timeSynced = false;
};

// Loads NVS (stats, name, owner). Call before the BLE bridge starts.
void begin();
Events poll(uint32_t nowMs);
const buddy_state::Snapshot& snapshot();
bool claudeLive(uint32_t nowMs);
// Sends a permission decision for the active prompt. `expectedId` (may be
// nullptr) must match the active prompt or nothing is sent. Returns true when
// a decision went out; `responseMs` receives the time since the prompt showed.
bool decide(bool approve, const char* expectedId, uint32_t* responseMs = nullptr);
uint16_t approvals();
uint16_t denials();
uint32_t promptShownAtMs();

}  // namespace buddy_core
