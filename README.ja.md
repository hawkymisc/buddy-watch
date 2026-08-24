# buddy-watch — M5Stack StopWatch マルチモードファームウェア

[English](README.md) | **日本語** | [简体中文](README.zh-CN.md)

M5Stack StopWatch Dev Kit C152 用の**起動メニュー付き**ファームウェア。電源投入時にモードを選んで起動する。

| モード | 状態 | 元プロジェクト |
| --- | --- | --- |
| **Codex + Claude**（統合） | 動作（両アプリ同時接続を実機確認） — [docs/UNIFIED_MODE.md](docs/UNIFIED_MODE.md) | 1 つの BLE 接続に HID + NUS を同居。右ボタンでビュー切替 |
| **Codex Micro** | 動作 | [digitsisyph/codex-micro-stopwatch](https://github.com/digitsisyph/codex-micro-stopwatch) `e4f5103` (MIT) |
| **Claude Buddy** | 動作 | プロトコル: [anthropics/claude-desktop-buddy REFERENCE.md](https://github.com/anthropics/claude-desktop-buddy/blob/main/REFERENCE.md)。BLE ブリッジは同リポジトリの `ble_bridge.cpp` (MIT) を流用、UI は本リポジトリ独自 |

## 操作

- 起動メニュー: ピルをタップ（一番上が **Codex + Claude** 統合モード）、または **物理 A キー = Codex Micro / B キー = Claude Buddy**。
- モード内で **A+B を 2.5 秒同時長押し** → 再起動してメニューに戻る。
- BLE 名は **Codex Micro Watch**（本物の Codex Micro と見分けるため upstream の `Codex Micro` から変更。ホスト識別は VID/PID なので名前は自由）。
- Claude Buddy モード: BLE 名 **Claude Watch XXXX**。Claude Desktop の **Help → Troubleshooting → Enable Developer Mode → Developer → Open Hardware Buddy… → Connect** でペアリング（時計に出る 6 桁パスキーを入力）。許可プロンプトが来たら **A / 左ピル = 承認、B / 右ピル = 拒否**。顔をタップで直近トランスクリプト表示。詳細は [docs/CLAUDE_BUDDY.md](docs/CLAUDE_BUDDY.md)。
- 統合モード: Codex ダッシュボードと Claude の顔が画面を共有。**右ボタン (B) でビュー切替**、Claude の許可プロンプト到着時は振動 + チャイムで自動的に Claude ビューへ。右ボタンはローカル処理になり ChatGPT へ Command Key 4 は送らない。
- 最後に選んだモードは NVS に記録され、メニューでアクセント枠が付く（自動起動はしない）。

## ビルドと書き込み（このリポジトリの手順）

```sh
python3 -m venv .venv && .venv/bin/pip install platformio==6.1.19
.venv/bin/pio run -e m5stack-stopwatch
.venv/bin/pio run -e m5stack-stopwatch -t upload --upload-port /dev/cu.YOUR_C152_PORT
python3 scripts/serial_probe.py /dev/cu.YOUR_C152_PORT --seconds 15 --expect LAUNCHER_READY
```

メニューで Codex Micro を選ぶと upstream と同じ `CODEX_MICRO_STOPWATCH_READY`、Claude Buddy を選ぶと `CLAUDE_BUDDY_STOPWATCH_READY` が出る。
その先のペアリング・ChatGPT Desktop 設定・quota companion は以下 upstream README のとおり。
設計メモは [docs/LAUNCHER.md](docs/LAUNCHER.md)。本ランチャーの `usb-mic` 実験ビルド（全モードで USB Audio マイク化）は [usb-mic/](usb-mic/) にある。詳細は [docs/USB_MIC.md](docs/USB_MIC.md)。開発時は `PLATFORMIO_BUILD_FLAGS` に `-DLAUNCHER_AUTOSTART=1|2|3` を付けるとメニューを省略できる。

ランチャーは C152 固有の `M5.begin()` フリーズ（タッチコントローラがリセット中だと M5GFX が e-paper の PaperMono と誤判定する）の回避も担う。詳細は [docs/LAUNCHER.md](docs/LAUNCHER.md)。

工場出荷復元: [M5Stack 公式手順](https://docs.m5stack.com/en/guide/restore_factory/stopwatch)。

## ライセンスと帰属

本リポジトリ全体は [MIT License](LICENSE)。由来別の著作権表示は [NOTICE.md](NOTICE.md) を参照。

| 部分 | 由来 | ライセンス |
| --- | --- | --- |
| Codex Micro モード（BLE HID、ダッシュボード、電源制御、quota companion） | [digitsisyph/codex-micro-stopwatch](https://github.com/digitsisyph/codex-micro-stopwatch) → 原型は [imliubo/codex-micro-4-core2](https://github.com/imliubo/codex-micro-4-core2) | MIT |
| Claude Buddy の BLE ブリッジ（`src/apps/claude_buddy/BuddyBle.cpp`） | [anthropics/claude-desktop-buddy](https://github.com/anthropics/claude-desktop-buddy) `ble_bridge.cpp` | MIT（Anthropic, PBC） |
| ランチャー、Claude Buddy UI/プロトコル層、統合モード、起動電源修正 | 本リポジトリ | MIT |
| Space Mono フォント | Google Fonts | SIL OFL 1.1 |

Codex / ChatGPT / OpenAI、Codex Micro / Work Louder、Claude / Anthropic、M5Stack / StopWatch は各権利者の商標で、互換性の説明のためだけに使用。非公式プロジェクトです。

ホスト側ユニットテスト:

```sh
c++ -std=c++17 -Iinclude simulator/mode_launcher_test.cpp -o /tmp/mlt && /tmp/mlt
c++ -std=c++17 -Iinclude -I.pio/libdeps/m5stack-stopwatch/ArduinoJson/src simulator/buddy_state_test.cpp -o /tmp/bst && /tmp/bst
```

---

Codex Micro モードの詳細（ペアリング、ChatGPT Desktop 設定、quota companion、トラブルシューティング）は [README.md](README.md) の "Upstream README" セクション（英語）または [README.zh-CN.md](README.zh-CN.md)（中国語）を参照。
