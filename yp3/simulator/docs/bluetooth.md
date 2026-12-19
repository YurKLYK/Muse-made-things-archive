# Materia-UI Bluetooth実配線（2026-12-12, materia-bt1）

## tar単体では修正できない理由

`rockbox-yp3-materia-loop-button-preview-261212.tar.xz` は
MANIFEST / SHA256SUMS / flash/0x0000e000.bin / card/.rockbox/codecs /
materia-version.txt のバイナリパッケージで、ソースは含まれない。
修正は手元のソース（ゆう提供zip＋opt1最適化済みソース）側で行い、
同じ形式で再パッケージした。

## 配線内容

- `apps/materia/device/materia_device.c` に実スタックブリッジ追加。
  Rockboxフォークの `firmware/export/bluetooth.h` +
  `apps/bluetooth_policy.c` をそのまま使う（A2DP+AVRCP、HID、
  ペアリングJust Works/PIN 0000/キーボードコード、自動接続、
  音声ルーティング、絶対音量）。
- POWER行: `bluetooth_set_power()`（ルーティング＋自動接続＋設定保存）。
- SCAN行: `bt_scan()` トグル。inquiryはスタックthreadで約10秒、
  UIは2Hzポーリングで結果を反映（デコードを止めない）。
- デバイス行: ペアリング済み優先＋発見分（アドレスで重複排除、最大8）。
  CENTER/RIGHTで接続（未ペアならペアリング込み）、LINK中は切断、
  CENTER長押しでペアリング解除（forget）。
- 状態表示: LINK / PAIRED / NEW、フッターに
  OFF / SEARCHING / CONNECTING / CONNECTED / A2DP STREAMING /
  TYPE <code> + ENTER / 電池残量。
- 重要: Materiaループは従来 `SYS_BT_*` イベントを捨てていたため、
  ヘッドセットへ音声が切り替わらなかった。`default_event_handler()`
  へ渡すよう修正（ルーティング、AVRCP音量・再生/一時停止）。
- シミュレーターは従来通りサンプルデータ（`bluetooth_real=false`）。
- opt1最適化（SRAM常駐、damage、部分LCD転送、除算廃止）は維持。
  BTブリッジはホットパス外（XIP実行、ポーリングのみ）。

## ビルド検証

- `rockbox-yp3-materia-bt1-261212.tar.xz`（775KiB）ビルド成功、
  MANIFEST target=yp3・expect行あり、SHA256SUMS検証OK。
- elf text 773,068（opt1比 +1,608）/ bss 178,740（+816）。
- 実機ペアリング・接続・音声切替は未検証（ゆうのヘッドセット待ち）。

## 実機テスト手順

1. flasher USE A FILEで上記tar.xzを選択して書き込み（解凍しない）。
2. メニュー BLUETOOTH → POWER ON → SCAN START。
3. ヘッドセットをペアリングモードにして、名前が出たらCENTER。
4. LINK表示＋曲再生でヘッドセットから鳴るか確認。
5. CENTERで切断、CENTER長押しでペアリング解除も確認。
6. 戻し方: opt1パッケージ再書き込み／公式rockslop／「標準に戻す」。
