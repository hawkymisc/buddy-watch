# USB マイク対応 (全モード) — 設計と検証計画

作成 2026-08-25。ユーザー要望: 「Codex Micro 側も Claude Buddy 側も、StopWatch を音声入力に使えるようにしたい」。

## 背景と決定

- C152 は ES8311 + MEMS マイクを内蔵するが、既定の `m5stack-stopwatch` env は
  espressif32 6.12 (Arduino core 2.0.17) + `ARDUINO_USB_MODE=1` (HW CDC/JTAG) のため
  TinyUSB UAC を構成できず、USB 的にはシリアルデバイスとしてしか enumerate しない。
- 無線マイク化は不採用 (2026-08-25 ユーザー判断)。ESP32-S3 は Classic BT (HFP) 非搭載・
  LE Audio 非対応のため OS 標準の Bluetooth マイクにはなれず、自前 BLE/Wi-Fi ストリーム +
  ホスト側仮想オーディオデバイスが必要になり macOS/Windows 両対応の複雑性が大きすぎる。
  **まずは有線 USB マイク (UAC1) で全モード対応する。**
- upstream digitsisyph の隔離 `usb-mic` プロジェクト (pioarduino / Arduino 3.x + Bluedroid
  再ビルド + `CODEX_STOPWATCH_USB_MIC`) は Codex 単独ファーム用。fork の launcher
  ファーム (Codex / Claude Buddy / Unified) にはこれまで UAC ビルドが存在しなかった。

## 目標アーキテクチャ

fork 直下に隔離 PlatformIO プロジェクト `usb-mic/` を新設し、fork の `src/` 全体
(mode launcher + 3 モード) を UAC 対応構成でビルドする。既存の安定 env
`m5stack-stopwatch` は無変更で残す (フォールバックイメージ)。

| 項目 | 安定イメージ | usb-mic イメージ |
| --- | --- | --- |
| platform | espressif32 6.12 (Arduino 2.0.17) | pioarduino 55.03.311 (Arduino 3.x) |
| USB | `ARDUINO_USB_MODE=1` + CDC console | `ARDUINO_USB_MODE=0` (OTG/TinyUSB)、UAC1 マイクのみ、**シリアルコンソールなし** |
| BLE | Bluedroid (core 同梱) | Bluedroid (`custom_sdkconfig` で framework 再ビルド) |
| マイク | なし | 48 kHz / 16-bit / mono、macOS 名 "Codex StopWatch Mic" |

### モード別のマイク起動点

- Codex 単独 / Unified: `codex_micro_app::setup()` 内の既存 `stopwatch_usb_mic::begin()`
  (upstream 由来) がそのまま効く。
- Claude Buddy 単独: `claude_buddy_app::setup()` に `begin()` を追加 (本変更)。
- Buddy のチャイム (`M5.Speaker.tone`) は USB mic ビルドでは ES8311 の所有権が
  マイクパイプラインにあるため、`stopwatch_usb_mic::requestCompletionChime()`
  (ホスト streaming 中はスキップされるガード付きローカル音) に差し替え。

### upstream プロジェクトとの差分

- `src_dir` / `include_dir` が fork の `src/` / `include/` を指す。
- fork 固有の M5GFX パッチを追加: `patch_m5gfx_board_retry.py` + `-DM5GFX_BOARD=30`
  (C152 boot hang 対策。docs/ARCHITECTURE.md 参照)。
- boards / partitions / `add_bluedroid_api.py` / DC servo パッチは upstream と同一。

## 受入基準 (Phase A: enumeration と各モード基本動作)

| # | 条件 | 観測手段 |
| --- | --- | --- |
| M1 | `pio run -d usb-mic` が既定 2 env (prepare-bluedroid, m5stack-stopwatch-usb-mic) とも成功。synthetic env は `-e m5stack-stopwatch-usb-mic-synthetic` で別途 | ビルドログ |
| M2 | フラッシュ後、**いずれかのモードを起動すると** macOS の音声入力に "Codex StopWatch Mic" が出る (3 モードとも)。launcher メニュー滞在中は enumerate しない (仕様) | システム設定 > サウンド > 入力 |
| M3 | Codex モード: 左ボタン長押し PTT (HID `ACT10`) + マイク入力で ChatGPT Desktop の音声入力が通る | 実機 + ChatGPT |
| M4 | Buddy モード: BLE 接続 (パスキー) が従来どおり成立し、同時にマイク入力が取れる | Hardware Buddy + QuickTime 等で録音 |
| M5 | Unified モード: A1–A6 (docs/UNIFIED_MODE.md) が維持され、マイクも enumerate | 実機 |
| M6 | プロンプト到着・パスキー表示時の振動 + (idle 時のみ) チャイムが鳴る。streaming 中はチャイムがスキップされる (観測は「音が鳴らない」の消極確認) | 実機 |
| M7 | **安定イメージ回帰**: BuddyBle の 2.x/3.x 互換化は `m5stack-stopwatch` にも入るため、安定イメージでも Buddy のパスキーペアリングと JSON 受信が従来どおり動く | 実機 |

## 既知の未知数

- Buddy の Bluedroid LE Secure Connections (パスキー) が Arduino 3.x + custom_sdkconfig
  環境で従来どおり動くか (Codex の Just Works は upstream で実証済み、SC+MITM は未検証)。
- USB mic イメージにはシリアルコンソールがないため、READY マーカー検証は不可。
  代替: UAC enumeration / BLE / 画面表示で確認。CDC+UAC 複合ディスクリプタの実験は
  enumeration 安定確認後の別タスク。
- マイク名 "Codex StopWatch Mic" は全モード共通 (UsbMic.cpp のラッパー文字列)。
  Buddy 単独モードでは名前が不釣り合いだが、既存ドキュメント・検証スクリプトとの
  整合を優先して Phase A では据え置き。中立名への変更は必要になったら別途。
- Unified モードは BLE 2 本 + UAC の複合負荷が未検証 (電力・CPU)。
- USB mic ビルドでは Buddy の 2 種のチャイム (プロンプト 1800 Hz / パスキー 1400 Hz) が
  同一の完了音 (~270 ms) に集約される。周波数・長さ指定は捨てられる (chime() の差し替え仕様)。
- `requestCompletionChime()` の戻り値と `snapshotChimeStatus()` は UI に未表示。
  Phase A では消極観測で受け入れ、必要ならデバッグ表示を後続タスクで追加。

## 検証結果 (実機確認後に追記)

🔲 未実施
