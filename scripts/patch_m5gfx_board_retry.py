# SPDX-License-Identifier: MIT
"""Patch M5GFX autodetect so a failed StopWatch probe never falls into a full
board scan.

At the pinned M5GFX revision, init_impl() retries autodetect() with the NVS
board hint, but the hint is lost after the first failure (``board`` becomes
``board_unknown``), so the second attempt runs a full scan.  On the C152 the
CST820 touch controller occasionally does not answer right after a hard
reset; the full scan then misdetects the board as M5PaperS3 and the SSD1677
e-paper driver spins forever inside M5.begin() with the AMOLED left
uninitialised (observed with OpenOCD/GDB, 2026-08-22).  The StopWatch probe
block is shared with PaperMono, so even a fixed StopWatch hint can yield the
SSD1677 panel when the CST820 is silent; a mismatching result is therefore
treated as a failed probe.

With this patch the hint is retried with a short delay.  When the firmware is
built with -DM5GFX_BOARD=<board> that board is the only one ever tried and a
persistent failure restarts the chip instead of scanning.
"""

from pathlib import Path

Import("env")  # type: ignore[name-defined]  # Provided by PlatformIO/SCons.


def replace_once(text: str, old: str, new: str, path: Path) -> str:
    count = text.count(old)
    if count != 1:
        raise RuntimeError(
            f"M5GFX board-retry patch expected one matching block in {path}, found {count}"
        )
    return text.replace(old, new, 1)


libdeps_dir = Path(env.subst("$PROJECT_LIBDEPS_DIR"))  # type: ignore[name-defined]
pio_env = env.subst("$PIOENV")  # type: ignore[name-defined]
source = libdeps_dir / pio_env / "M5GFX" / "src" / "M5GFX.cpp"
if not source.is_file():
    raise RuntimeError(
        "Pinned M5GFX dependency is missing; let PlatformIO install lib_deps "
        f"for {pio_env} before compiling"
    )

text = source.read_text(encoding="utf-8")
original = text
marker = "M5STOPWATCH_BOARD_RETRY_PATCH"
if marker not in text:
    text = replace_once(
        text,
        """    auto board = (board_t)nvs_board;

    int retry = 4;
    do
    {
      if (retry == 1) use_reset = true;
      board = autodetect(use_reset, board);
      //ESP_LOGD(LIBRARY_NAME,"autodetect board:%d", (int)board);
    } while (board_t::board_unknown == board && --retry >= 0);
    _board = board;
""",
        """    // M5STOPWATCH_BOARD_RETRY_PATCH: keep the board hint across retries.
#if defined ( M5GFX_BOARD )
    nvs_board = M5GFX_BOARD;
#endif
    const auto board_hint = (board_t)nvs_board;
    auto board = board_hint;

    int retry = 4;
    do
    {
      if (retry == 1) use_reset = true;
      board = autodetect(use_reset, board_hint);
#if defined ( M5GFX_BOARD )
      // The StopWatch probe shares its block with PaperMono (same RTC/IMU,
      // no touch controller). A CST820 that is still waking up therefore
      // yields an e-paper panel, whose driver never returns. Treat any
      // board other than the fixed one as a failed probe.
      if (board != board_t::board_unknown && board != board_hint) {
        ESP_LOGE(LIBRARY_NAME, "[Autodetect] fixed board:%d but probe returned board:%d; retrying", (int)board_hint, (int)board);
        board = board_t::board_unknown;
      }
#endif
      if (board_t::board_unknown == board && board_hint != board_t::board_unknown) {
        ESP_LOGE(LIBRARY_NAME, "[Autodetect] board:%d not responding, retry:%d", (int)board_hint, retry);
        lgfx::delay(100);
      }
    } while (board_t::board_unknown == board && --retry >= 0);
#if defined ( M5GFX_BOARD )
    if (board_t::board_unknown == board) {
      ESP_LOGE(LIBRARY_NAME, "[Autodetect] fixed board:%d never responded; restarting", (int)board_hint);
      lgfx::delay(100);
      esp_restart();
    }
#else
    if (board_t::board_unknown == board && board_hint != board_t::board_unknown) {
      board = autodetect(true, board_t::board_unknown);
    }
#endif
    _board = board;
""",
        source,
    )
    if "#include <esp_system.h>" not in text:
        text = text.replace('#include "M5GFX.h"\n', '#include "M5GFX.h"\n#include <esp_system.h>\n', 1)

if text != original:
    source.write_text(text, encoding="utf-8")
    print(f"Applied StopWatch board-retry patch in {source}")
else:
    print(f"Verified StopWatch board-retry patch in {source}")
