// SPDX-License-Identifier: MIT
#pragma once

#include "apps/BuddyCore.h"

// Claude Desktop Hardware Buddy mode (Nordic UART Service, newline JSON).
// Requires M5.begin() to have been called by the launcher before setup().
namespace claude_buddy_app {
void setup();
void loop();
// Unified mode: the view only. buddy_core / buddy_ble are owned by the
// unified app, which feeds poll() events in. The right key is not a deny
// key here because it toggles views.
void setupEmbedded();
void loopEmbedded(const buddy_core::Events& events);
void suspendUi();
void resumeUi();
// Nothing is held on the host side in this mode; kept for launcher symmetry.
void releaseControls();
}  // namespace claude_buddy_app
