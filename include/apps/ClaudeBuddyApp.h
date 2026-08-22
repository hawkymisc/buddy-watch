// SPDX-License-Identifier: MIT
#pragma once

// Claude Desktop Hardware Buddy mode (Nordic UART Service, newline JSON).
// Requires M5.begin() to have been called by the launcher before setup().
namespace claude_buddy_app {
void setup();
void loop();
// Nothing is held on the host side in this mode; kept for launcher symmetry.
void releaseControls();
}  // namespace claude_buddy_app
