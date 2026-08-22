// SPDX-License-Identifier: MIT
#pragma once

// Codex Micro-compatible BLE controller mode (upstream:
// digitsisyph/codex-micro-stopwatch). Requires M5.begin() to have been called
// by the launcher before setup().
namespace codex_micro_app {
void setup();
void loop();
// Release every held HID key/joystick before the launcher reboots.
void releaseControls();
}  // namespace codex_micro_app
