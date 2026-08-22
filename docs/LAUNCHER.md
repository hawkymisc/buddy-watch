# Mode launcher (起動メニュー)

このファームウェアは起動時にメニューを表示し、選んだモードへ main loop を委譲する。

## 構成

| ファイル | 役割 |
| --- | --- |
| `src/main.cpp` | ランチャー本体。`M5.begin()`、NVS、メニュー描画、モードへの委譲 |
| `include/ModeLauncher.h` | モード一覧・ピル配置・ヒットテスト（M5 非依存、`simulator/mode_launcher_test.cpp` で検証） |
| `src/apps/CodexMicroApp.cpp` | upstream `src/main.cpp` を `namespace codex_micro_app { setup(); loop(); }` に包んだもの |
| `src/apps/ClaudeBuddyApp.cpp` + `src/apps/claude_buddy/BuddyBle.cpp` + `include/BuddyState.h` | Claude Buddy モード。詳細は `docs/CLAUDE_BUDDY.md` |
| `include/apps/CodexMicroApp.h` | 上記のエントリポイント宣言 |

upstream との差分は `CodexMicroApp.cpp` の `setup()` 先頭のみ（`Serial.begin` / `M5.begin` をランチャー側へ移動）。
それ以外のロジックは upstream `e4f5103` のまま。

## 契約

- ランチャーが `Serial.begin(115200)` と `M5.begin(config)`（`clear_display = true`）を呼ぶ。各モードの `setup()` はこれを前提にしてよい。
- ランチャーはメニュー用 466x466 PSRAM キャンバスを `launch()` 直前に `deleteSprite()` する。モードは自分のキャンバスを確保する。
- `M5.config()` は起動時に一度だけ決まる。モード固有の周辺機器フラグ（例: upstream の `CODEX_STOPWATCH_USB_MIC` → `internal_mic`/`internal_spk`）はランチャーの `setup()` に置く。モード選択後に `M5.begin()` をやり直す設計ではない。
- A+B 長押しでの再起動前に、ランチャーは `codex_micro_app::releaseControls()` を呼び、押下中の HID キーを release してから `esp_restart()` する。
- 各モードの `loop()` は自分で `M5.update()` を呼ぶ。ランチャーはその直後に `updateReturnToMenu()` でボタン状態を読む。
- 選択したモードは NVS（namespace `launcher`, key `last_mode`）に保存し、次回メニューでアクセント枠を付ける。自動起動はしない。

## 操作

| 入力 | 動作 |
| --- | --- |
| ピルをタップ / 物理 A キー | Codex Micro を起動 |
| Claude Buddy ピル / 物理 B キー | Claude Buddy を起動 |
| モード内で A+B 同時 2.5 秒長押し | HID キーを release してから `esp_restart()` でメニューに戻る（Codex モードでは押した瞬間に PTT / Voice Chat が一瞬発火する） |

## シリアルマーカー

- `LAUNCHER_READY last_mode=<codex_micro|claude_buddy|none>` — メニュー表示完了
- `LAUNCHER mode=codex_micro` — モード起動
- `CODEX_MICRO_STOPWATCH_READY` — Codex Micro モードの準備完了（upstream と同じ）
- `CLAUDE_BUDDY_STOPWATCH_READY` — Claude Buddy モードの準備完了
- `LAUNCHER return_to_menu=restart` — A+B 長押しで再起動
- `LAUNCHER autostart (build flag)` — `-DLAUNCHER_AUTOSTART=1|2` でメニューを飛ばす開発用ビルド

## 3 つ目のモードを追加するとき

1. `src/apps/<Name>App.cpp` / `include/apps/<Name>App.h` に `namespace <name>_app { setup(); loop(); releaseControls(); }` を実装する。
2. `ModeLauncher.h` の `Mode` と `kEntries` に追加する（ピルは縦に積まれるので 3 つ目は `kFirstPillTop` を詰める）。
3. `src/main.cpp` の `launch()` / `loop()` / `updateReturnToMenu()` に配線する。
4. BLE スタック（Bluedroid）は全モードで共有するため、モード切替は再起動経由のままにする。

## 起動時の電源レール初期化と M5GFX パッチ（2026-08-22 の不具合対応）

症状: 起動直後に `M5.begin()` から戻らず、AMOLED に未初期化の模様が出る。OpenOCD/GDB でメインタスクを見ると
`Panel_SSD1677_4Gray::display → IPanel::endWrite → display …`（e-paper ドライバ）で無限再帰していた。

原因: M5GFX の StopWatch 判定は PaperMono（同じ RTC/IMU、タッチ無し）と同じブロックで、
CST820 タッチが I2C に応答しないと **PaperMono と誤判定**して SSD1677 パネルを生成する。
タッチが応答しなかったのは、IOE1 の P4 (TP_RST) が LOW のまま ESP リセットを跨いで保持されていたため
（観測値 `ioe1_out_l=0xB5` = bit3 が 0）。IOE1/PM1 は ESP とは独立に状態を保持する。

対策（二段構え）:
1. `src/main.cpp` の `prepareStopWatchRails()` — `M5.begin()` の前に PM1 (0x6E) の LDO/DCDC を ON、
   IOE1 (0x4F) の P1/P4/P5/P8 を出力 HIGH にしてから P4/P5 をパルスし、タッチとパネルをリセットする。
   シリアルに `LAUNCHER rails pm1_pwr_cfg=… ioe1_out_l=… l3b=…` で事前状態を出す。
2. `scripts/patch_m5gfx_board_retry.py` + `-DM5GFX_BOARD=30` — M5GFX の自動検出を StopWatch 固定にし、
   判定結果が一致しなければ 100 ms 待って再試行、5 回失敗で `esp_restart()`（フリーズせず再起動に倒す）。

検証: 対策後、連続 6 回のリセットすべてで `LAUNCHER_READY`。

## 実機検証チェックリスト

ビルド成功・シリアルマーカーだけでは「動作確認済み」としない。以下を C152 実機で観測して記録する。

| # | 操作 | 期待（画面） | 期待（シリアル） | 結果 |
| --- | --- | --- | --- | --- |
| 1 | 電源投入 | 「Select mode」と 2 つのピル、円形端で欠けなし | `LAUNCHER_READY last_mode=none` | 🔲 |
| 2 | Codex Micro ピルをタップ | 押下中はピルが明るくなり、離すと短い振動 → Codex ダッシュボード | `LAUNCHER touch ... entry=0` → `LAUNCHER mode=codex_micro` → `CODEX_MICRO_STOPWATCH_READY` | 🔲 |
| 3 | ピルを押したまま外へずらして離す | 起動しない、メニューのまま | `entry=0` のあと mode 行なし | 🔲 |
| 4 | Claude Buddy ピル / 物理 B キー | Claude Buddy の顔画面 | `LAUNCHER mode=claude_buddy` → `CLAUDE_BUDDY_STOPWATCH_READY` | 🔲 |
| 5 | 物理 A キー | Codex Micro 起動 | `LAUNCHER mode=codex_micro` | 🔲 |
| 6 | Codex モードで A+B を 2.5 秒長押し | 振動 → 再起動 → メニュー。Codex Micro ピルにアクセント枠 | `LAUNCHER return_to_menu=restart` → `LAUNCHER_READY last_mode=codex_micro` | 🔲 |
| 7 | 6 の直後、Mac 側 ChatGPT | PTT が押しっぱなしになっていない | — | 🔲 |
| 8 | 電源 OFF → ON | アクセント枠が残る（NVS 永続化） | `last_mode=codex_micro` | 🔲 |
