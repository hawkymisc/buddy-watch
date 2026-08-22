# Claude Buddy mode

Claude Desktop（macOS / Windows）の **Hardware Buddy** BLE API を喋るモード。
プロトコルは [REFERENCE.md](https://github.com/anthropics/claude-desktop-buddy/blob/main/REFERENCE.md)（Nordic UART Service + 改行区切り JSON）。

## 構成

| ファイル | 役割 |
| --- | --- |
| `include/BuddyState.h` | 受信 JSON の適用・ペルソナ導出・ack / status / permission の組み立て。M5 非依存で `simulator/buddy_state_test.cpp` が検証 |
| `src/apps/claude_buddy/BuddyBle.cpp` | NUS サービス（Bluedroid）。LE Secure Connections + パスキー表示 (DisplayOnly)。upstream `ble_bridge.cpp` 由来 |
| `src/apps/ClaudeBuddyApp.cpp` | 466×466 UI・入力・NVS・glue |

## 対応している機能

| 機能 | 状態 |
| --- | --- |
| Heartbeat snapshot（total/running/waiting/msg/entries/tokens/prompt） | ✅ |
| Permission decision（`once` / `deny`） | ✅ A / 左ピル = 承認、B / 右ピル = 拒否 |
| `status` ack（name/owner/sec/bat/sys/stats） | ✅ 電池は M5Unified の値。`mA` は REFERENCE の「負 = 充電中」に合わせて符号反転 |
| `name` / `owner` | ✅ NVS 永続化。`owner` は画面に出さない（ユーザー要望） |
| `unpair` | ✅ bond 消去 |
| `time` 同期 | ✅ 画面下部に HH:MM |
| Turn event (`evt: turn`) | 受信して無視 |
| Folder push（GIF キャラクター） | ❌ 未対応。`char_begin` を ack しないので Desktop 側が失敗として扱う |
| LE Secure Connections (passkey) | ✅ 時計に 6 桁表示 → Claude Desktop に入力 |

## 画面

- **通常**: 顔（persona: sleep / idle / busy / attention）、`msg`、セッション数、今日のトークン、承認 / 拒否回数、BLE 状態、電池、時計
- **許可要求**: ツール名 + hint、APPROVE / DENY ピル。到着時に振動 2 回 + チャイム。5 秒以内に承認するとハート
- **トランスクリプト**: 顔をタップで `entries` 最大 4 行
- **パスキー**: ペアリング中のみ

30 秒無操作で減光（プロンプト中・パスキー中は減光しない）。A+B 2.5 秒長押しでメニューへ。

## Bluetooth アドレスはモードごとに別

Codex モードは工場出荷の BT アドレス、Claude Buddy モードは **locally-administered ビットを立てた別アドレス**
（例: `28:84:…` → `2A:84:…`）で広告する。macOS は GAP 名とボンドをアドレス単位でキャッシュするため、
同一アドレスだと先にボンドした「Codex Micro Watch」の名前が残り、Claude Desktop のピッカー（`Claude` で始まる名前だけ表示）に
出てこない。アドレスを分けることで両モードのペアリング記録が独立する。

`BUDDY bt_mac=…` がシリアルに出る。アドレス変更前にボンドした記録が Mac に残っている場合は、
**システム設定 → Bluetooth** で古い「Codex Micro Watch」を削除しても Codex モード側の再ペアリングが必要になるだけで、
Buddy 側はそのまま新しいデバイスとして出る。

## ペアリング手順（macOS）

1. 時計のメニューで **Claude Buddy** を選ぶ（`CLAUDE_BUDDY_STOPWATCH_READY`）
2. Claude Desktop: **Help → Troubleshooting → Enable Developer Mode**
3. **Developer → Open Hardware Buddy…** → **Connect** → `Claude Watch XXXX` を選ぶ
4. 時計に出た 6 桁パスキーを macOS のダイアログに入力
5. Hardware Buddy ウィンドウの stats に電池・承認数が出れば `status` 往復成功

以降は自動再接続。Desktop 側で **Forget** すると `unpair` が飛び bond が消える。

## シリアルマーカー

`BUDDY ble advertising name=…` / `BUDDY ble connected` / `BUDDY ble passkey=…` / `BUDDY ble auth=ok` /
`BUDDY claude_link=live|lost` / `BUDDY prompt id=… tool=…` / `BUDDY decision=once|deny id=… response_ms=…`

## 実機検証チェックリスト

| # | 操作 | 期待 | 結果 |
| --- | --- | --- | --- |
| 1 | メニューで Claude Buddy | 顔（sleep）+ `BLE: advertising` | 🔲 |
| 2 | Hardware Buddy → Connect | パスキー画面 → 入力後 `BUDDY ble auth=ok`、`BLE: secure` | 🔲 |
| 3 | 接続後 | `BUDDY claude_link=live`、Hardware Buddy ウィンドウに bat / stats | 🔲 |
| 4 | Claude Code でツール実行 → 許可待ち | 振動 + チャイム、ツール名・hint 表示、persona attention | 🔲 |
| 5 | A キー / 左ピル | Desktop 側で承認される、`BUDDY decision=once` | 🔲 |
| 6 | B キー / 右ピル | 拒否される、`BUDDY decision=deny` | 🔲 |
| 7 | セッション稼働中 | persona busy（汗）; 停止で idle | 🔲 |
| 8 | 顔タップ | entries 表示 → 再タップで戻る | 🔲 |
| 9 | Desktop で Forget | `BUDDY ble cleared bonds=1`、再 Connect で新パスキー | 🔲 |
| 10 | Desktop 終了 30 秒後 | persona sleep、`BUDDY claude_link=lost` | 🔲 |
| 11 | 長文応答（turn event ≈ 4 KB）を受信 | 落ちない。超過時は `BUDDY rx line dropped: too long` のみ | 🔲 |
| 12 | ピル押下中に別プロンプトへ差し替わる | 離しても送信されず `BUDDY decision ignored: prompt changed` | 🔲 |
