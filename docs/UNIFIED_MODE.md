# Unified mode (Codex + Claude 同時接続) — 設計と検証計画

作成 2026-08-23。ユーザー要望: 「スマホのように、一方を使っていてももう一方の通知を受け取りたい」。

## 目標アーキテクチャ

1 つの BLE アイデンティティ（アドレス・名前 `Claude Watch XXXX`）に **Codex Micro の HID サービス** と
**Claude Hardware Buddy の Nordic UART Service** を同居させ、ChatGPT Desktop と Claude Desktop が
同じ 1 台を同時に掴む。

| 層 | 役割 |
| --- | --- |
| `CodexMicroBle` | 既存どおり HID + quota GATT を構築。`Options` で名前・追加サービスフック・広告 UUID・リンクイベントフックを受ける |
| `buddy_ble::attach(BLEServer*)` | 既存サーバーに NUS を追加。`BLEDevice::init` / 広告開始はしない |
| `buddy_core` | Buddy プロトコル（受信行の適用・ack/status・permission 送信・NVS）。UI 非依存 |
| `unified_app` | 上記を束ねる。画面は Codex ダッシュボード、Claude の許可プロンプトはオーバーレイ（Phase B） |

アドレスは Claude Buddy 単独モードと同じ locally-administered 版を使う（Mac の名前キャッシュに
「Codex Micro Watch」が残っている工場アドレスを避けるため）。

## 前提（ホスト側の識別方法）

- ChatGPT Desktop: HID PnP ID `303A:8360` + ベンダー HID で判別。名前は見ない（「Codex Micro Watch」改名で実証済み）。
- Claude Desktop: 名前が `Claude` で始まる NUS デバイスをピッカーに表示（REFERENCE.md）。
- macOS は HID を IOBluetooth、NUS を CoreBluetooth で扱うが、同一ペリフェラルへの ACL は 1 本で共有される。

## ボンディングのセキュリティレベル

Codex は Just Works（`ESP_IO_CAP_NONE` + `ESP_LE_AUTH_BOND`）、Buddy 単独は SC + MITM（パスキー）。
1 つのリンクは 1 つのボンドしか持てないので、統合モードでは **Just Works に揃える**。
NUS の特性は `ENCRYPTED`（MITM 不要）にする。REFERENCE.md は非暗号デバイスも許容しているので
プロトコル上は問題ないが、リンクは暗号化されるものの相手認証は無い（`sec:true` は暗号化済みの意味で報告）。
不採用案: HID 側をパスキーにする — macOS の HID ペアリング UI が変わり Codex 側の挙動が未知のため。

## 受入基準（Phase A: フィージビリティ）

| # | 条件 | 観測手段 |
| --- | --- | --- |
| A1 | 統合モード起動で `CODEX_MICRO_STOPWATCH_READY` と `BUDDY nus attached` の両方が出る | シリアル |
| A2 | macOS Bluetooth に `Claude Watch XXXX` が 1 台だけ出てペアリングできる | システム設定 |
| A3 | ChatGPT Desktop → Settings に Codex Micro が出て、Agent ライトが時計に反映される | 画面 + `BLE` ログ |
| A4 | 同時に Claude Desktop → Hardware Buddy → Connect のリストに同じ `Claude Watch XXXX` が出て接続できる | Hardware Buddy ウィンドウ |
| A5 | 接続後、Claude の heartbeat が届く（`BUDDY claude_link=live`）**かつ** Codex の HID 操作（左ボタン PTT 等）が引き続き効く | シリアル + ChatGPT |
| A6 | Claude の許可プロンプト到着で振動 + `BUDDY prompt id=…` が出る（承認操作は Phase B） | 実機 |

A3 または A4 が失敗した場合は「同居」が成立しない → 案 2（別アドレス二重広告）か案 3（排他）へ戻す判断をユーザーに仰ぐ。

## 既知の未知数

- ChatGPT Desktop が未知の 128-bit サービス（NUS / quota）を含む Micro を拒否しないか（quota GATT が既に同居して動いている実績があるので楽観）。
- 広告パケット: 16-bit HID UUID + 128-bit NUS + 128-bit quota は 31 byte に収まらない → NUS は広告、quota はスキャン応答側へ。Claude のピッカーが広告パケットの UUID を見ている場合に備え NUS を優先。
- Claude Desktop が同じアドレスの HID ボンドを持つデバイスに CoreBluetooth から接続できるか（別プロセスでの共有接続）。
- Bluedroid の同時接続数（デフォルト 4）で、HID + CoreBluetooth + quota companion の 3 本目が通るか。

## Phase B（Phase A が通ったら）

- Codex ダッシュボード上に Claude 状態インジケータ（idle/busy/attention）
- 許可プロンプト到着時にオーバーレイ: ツール名 + hint、**左ボタン = 承認 / 右ボタン = 拒否**（オーバーレイ表示中は Codex への PTT/Voice Chat 送信を抑止）、タップでも可
- 承認後は元の画面へ

## 検証結果

| # | 結果 | 日付 / 証拠 |
| --- | --- | --- |
| A1 | ✅ | 2026-08-23 シリアル: `UNIFIED bt_mac=2A:…:… name=Claude Watch XXXX` → `BUDDY nus attached` → `BLE vendor HID ready VID=303A PID=8360` → `CODEX_MICRO_STOPWATCH_READY` → `UNIFIED_STOPWATCH_READY` |
| A2 | 🔲 | ユーザー実機確認待ち |
| A3 | 🔲 | |
| A4 | 🔲 | |
| A5 | 🔲 | |
| A6 | 🔲 | |
