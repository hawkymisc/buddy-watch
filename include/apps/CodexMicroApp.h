// SPDX-License-Identifier: MIT
#pragma once

// Codex Micro-compatible BLE controller mode (upstream:
// digitsisyph/codex-micro-stopwatch). Requires M5.begin() to have been called
// by the launcher before setup().
#include "CodexMicroBle.h"

namespace codex_micro_app {
void setup();
// Unified mode: co-host other GATT services / a different BLE identity.
void setup(const CodexMicroBle::Options& options);
// Unified mode: the right key toggles views locally instead of sending
// Command Key 4 to ChatGPT.
void setRightKeyReserved(bool reserved);
// Unified mode view switching. While suspended, loopBackground() keeps the
// BLE protocol and alerts running but never touches input or the panel.
void suspendUi();
void resumeUi();
bool uiIsActive();
void loopBackground();
void loop();
// Release every held HID key/joystick before the launcher reboots.
void releaseControls();
}  // namespace codex_micro_app
