// SPDX-License-Identifier: MIT
#include <cstdio>
#include <cstdlib>
#include <string_view>

#include "ModeLauncher.h"

using namespace mode_launcher;

#define EXPECT(cond)                                                   \
  do {                                                                 \
    if (!(cond)) {                                                     \
      std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); \
      std::exit(1);                                                    \
    }                                                                  \
  } while (0)

int main() {
  // Pills are inside the 466 px round panel and do not overlap.
  for (int i = 0; i < kEntryCount; ++i) {
    EXPECT(pillTop(i) >= 0);
    EXPECT(pillTop(i) + kPillHeight <= kPanelHeight);
    if (i > 0) EXPECT(pillTop(i) >= pillTop(i - 1) + kPillHeight);
  }

  // Hit testing: centre of each pill resolves to it, gaps resolve to nothing.
  const int cx = kPanelWidth / 2;
  EXPECT(entryAtPoint(cx, pillTop(0) + kPillHeight / 2) == 0);
  EXPECT(entryAtPoint(cx, pillTop(1) + kPillHeight / 2) == 1);
  EXPECT(entryAtPoint(cx, pillTop(0) + kPillHeight + kPillGap / 2) == -1);
  EXPECT(entryAtPoint(cx, 20) == -1);
  EXPECT(entryAtPoint(cx, pillTop(0)) == 0);                    // top inclusive
  EXPECT(entryAtPoint(cx, pillTop(0) + kPillHeight - 1) == 0);  // bottom inclusive
  EXPECT(entryAtPoint(cx, pillTop(0) + kPillHeight) == -1);     // seam exclusive
  EXPECT(entryAtPoint(cx, pillTop(1) - 1) == -1);
  EXPECT(entryAtPoint(cx, pillTop(1)) == 1);
  EXPECT(entryAtPoint(kPillLeft - 1, pillTop(0) + 1) == -1);
  EXPECT(entryAtPoint(kPillLeft + kPillWidth, pillTop(0) + 1) == -1);

  // Both modes are launchable.
  EXPECT(kEntries[0].mode == Mode::Unified);
  EXPECT(kEntries[1].mode == Mode::CodexMicro);
  EXPECT(kEntries[2].mode == Mode::ClaudeBuddy);
  EXPECT(selectable(0) && selectable(1) && selectable(2));
  EXPECT(entryAtPoint(cx, pillTop(2) + kPillHeight / 2) == 2);
  EXPECT(pillTop(2) + kPillHeight <= 400);  // footer hints start at y=404
  EXPECT(!selectable(-1));
  EXPECT(!selectable(kEntryCount));

  EXPECT(std::string_view(modeName(Mode::CodexMicro)) == "codex_micro");
  EXPECT(std::string_view(modeName(Mode::None)) == "none");
  EXPECT(std::string_view(modeName(Mode::Unified)) == "unified");

  std::puts("mode_launcher_test OK");
  return 0;
}
