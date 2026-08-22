// SPDX-License-Identifier: MIT
#pragma once

// Codex Micro + Claude Hardware Buddy on one BLE identity. Two views share
// the panel: the Codex dashboard and the Claude Buddy face. The right key
// toggles views; a Claude permission prompt jumps to the Claude view.
// See docs/UNIFIED_MODE.md.
namespace unified_app {
void setup();
void loop();
void releaseControls();
}  // namespace unified_app
