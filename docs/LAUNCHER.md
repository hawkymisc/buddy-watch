# Mode launcher (起動メニュー)

このファームウェアは起動時にメニューを表示し、選んだモードへ main loop を委譲する。

## 構成

| ファイル | 役割 |
| --- | --- |
| `src/main.cpp` | ランチャー本体。`M5.begin()`、NVS、メニュー描画、モードへの委譲 |
| `include/ModeLauncher.h` | モード一覧・ピル配置・ヒットテスト（M5 非依存、`simulator/mode_launcher_test.cpp` で検証） |
| `src/apps/CodexMicroApp.cpp` | upstream `src/main.cpp` を `namespace codex_micro_app { setup(); loop(); }` に包んだもの |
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
| Claude Buddy ピル / 物理 B キー | 未実装。長めの振動で拒否してメニューに留まる |
| モード内で A+B 同時 2.5 秒長押し | HID キーを release してから `esp_restart()` でメニューに戻る（Codex モードでは押した瞬間に PTT / Voice Chat が一瞬発火する） |

## シリアルマーカー

- `LAUNCHER_READY last_mode=<codex_micro|claude_buddy|none>` — メニュー表示完了
- `LAUNCHER mode=codex_micro` — モード起動
- `CODEX_MICRO_STOPWATCH_READY` — Codex Micro モードの準備完了（upstream と同じ）
- `LAUNCHER return_to_menu=restart` — A+B 長押しで再起動

## Claude Buddy を追加するとき

1. `src/apps/ClaudeBuddyApp.cpp` / `include/apps/ClaudeBuddyApp.h` に `namespace claude_buddy_app { setup(); loop(); }` を実装する。
2. `ModeLauncher.h` の `kEntries[1].available` を `true` にし、副題を更新する。
3. `src/main.cpp` の `launch()` と `loop()` の `case Mode::ClaudeBuddy` を配線する。
4. BLE スタック（Bluedroid）は両モードで共有するため、再初期化が必要ならモード切替は再起動経由のままにする。

## 実機検証チェックリスト

ビルド成功・シリアルマーカーだけでは「動作確認済み」としない。以下を C152 実機で観測して記録する。

| # | 操作 | 期待（画面） | 期待（シリアル） | 結果 |
| --- | --- | --- | --- | --- |
| 1 | 電源投入 | 「Select mode」と 2 つのピル、円形端で欠けなし | `LAUNCHER_READY last_mode=none` | 🔲 |
| 2 | Codex Micro ピルをタップ | 押下中はピルが明るくなり、離すと短い振動 → Codex ダッシュボード | `LAUNCHER touch ... entry=0` → `LAUNCHER mode=codex_micro` → `CODEX_MICRO_STOPWATCH_READY` | 🔲 |
| 3 | ピルを押したまま外へずらして離す | 起動しない、メニューのまま | `entry=0` のあと mode 行なし | 🔲 |
| 4 | Claude Buddy ピル / 物理 B キー | 長めの振動、メニューのまま | `LAUNCHER rejected=claude_buddy` | 🔲 |
| 5 | 物理 A キー | Codex Micro 起動 | `LAUNCHER mode=codex_micro` | 🔲 |
| 6 | Codex モードで A+B を 2.5 秒長押し | 振動 → 再起動 → メニュー。Codex Micro ピルにアクセント枠 | `LAUNCHER return_to_menu=restart` → `LAUNCHER_READY last_mode=codex_micro` | 🔲 |
| 7 | 6 の直後、Mac 側 ChatGPT | PTT が押しっぱなしになっていない | — | 🔲 |
| 8 | 電源 OFF → ON | アクセント枠が残る（NVS 永続化） | `last_mode=codex_micro` | 🔲 |
