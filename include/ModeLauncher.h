// SPDX-License-Identifier: MIT
#pragma once

#include <cstdint>

// Boot-time mode selection for the M5Stack StopWatch firmware. Pure logic
// (no M5 dependencies) so the simulator tests can cover it.
namespace mode_launcher {

enum class Mode : std::uint8_t {
  None = 0,
  CodexMicro = 1,
  ClaudeBuddy = 2,
  Unified = 3,
};

struct Entry {
  Mode mode;
  const char* title;
  const char* subtitle;
  bool available;
};

constexpr int kEntryCount = 3;
constexpr Entry kEntries[kEntryCount] = {
    {Mode::Unified, "Codex + Claude", "both on one BLE link (beta)", true},
    {Mode::CodexMicro, "Codex Micro", "BLE controller for ChatGPT", true},
    {Mode::ClaudeBuddy, "Claude Buddy", "Claude Desktop hardware buddy", true},
};

// 466 x 466 round panel: pills are centred horizontally, stacked vertically.
constexpr int kPanelWidth = 466;
constexpr int kPanelHeight = 466;
constexpr int kPillWidth = 300;
constexpr int kPillHeight = 76;
constexpr int kPillLeft = (kPanelWidth - kPillWidth) / 2;
constexpr int kFirstPillTop = 122;
constexpr int kPillGap = 16;

constexpr int pillTop(int index) {
  return kFirstPillTop + index * (kPillHeight + kPillGap);
}

// Returns the entry index under (x, y), or -1.
inline int entryAtPoint(int x, int y) {
  for (int i = 0; i < kEntryCount; ++i) {
    const int top = pillTop(i);
    if (x >= kPillLeft && x < kPillLeft + kPillWidth && y >= top &&
        y < top + kPillHeight) {
      return i;
    }
  }
  return -1;
}

constexpr bool selectable(int index) {
  return index >= 0 && index < kEntryCount && kEntries[index].available;
}

inline const char* modeName(Mode mode) {
  switch (mode) {
    case Mode::CodexMicro:
      return "codex_micro";
    case Mode::ClaudeBuddy:
      return "claude_buddy";
    case Mode::Unified:
      return "unified";
    case Mode::None:
      break;
  }
  return "none";
}

}  // namespace mode_launcher
