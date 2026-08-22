// SPDX-License-Identifier: MIT
#pragma once

// Codex Micro + Claude Hardware Buddy on one BLE identity. Phase A
// (feasibility): Codex dashboard UI, Claude protocol running alongside with
// serial/haptic signalling only. See docs/UNIFIED_MODE.md.
namespace unified_app {
void setup();
void loop();
void releaseControls();
}  // namespace unified_app
