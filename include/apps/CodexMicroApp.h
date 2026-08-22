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
// While true, the physical keys are not forwarded to ChatGPT (the unified
// mode borrows them for a Claude permission overlay).
void setKeysSuppressed(bool suppressed);
void loop();
// Release every held HID key/joystick before the launcher reboots.
void releaseControls();
}  // namespace codex_micro_app
