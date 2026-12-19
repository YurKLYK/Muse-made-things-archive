# Materia-UI ループ再生chord（2026-12-12, materia-loop1）

Discord雑談でゆう本人から依頼：「YP3のやつループ再生を上キーと右キーで
ループ再生に切り替えれるようにしといて」。メインchatで順送り仕様を承認。

## 挙動

- **上＋右 同時押し**（どちらの順でも可）で REPEAT を順送り：
  OFF → ONE（1曲）→ ALL（全曲）→ BGMORE → OFF …
- 切り替え時にステータスポップアップ「REPEAT ONE」等を約1.8秒表示。
  NOW PLAYING の REP 表示・CONFIG の REPEAT 項目も連動（同じ状態）。
- どの画面でも有効（アイドル画面では復帰してから適用）。
- chord成立時は上（音量＋）・右（次曲）の単独アクションを抑制。
  単独アクションは離した時／400ms長押しリピートで発火するので、
  400ms以内に両押しすれば綺麗にchordだけが効く。
- 既存の上＋左＝HOME chord、opt1最適化、bt1 Bluetooth配線は維持。

## 実装

- `apps/materia/include/yp3ff7.h`: `YP3_BUTTON_REPEAT` 追加。
- `apps/materia/include/yp3_input.h` / `src/input.c`: `right_held` 追加、
  上＋右chord検出（2キー目押下で発火、heldクリアで単独抑制、
  全キー離すと再アーム）。
- `apps/materia/src/app.c`: REPEATボタン処理。enum順は
  OFF/ALL/ONE/BGMORE のため明示マッピングで OFF→ONE→ALL→BGMORE。
- `apps/materia/tests/test_core.c`: サイクル順・ポップアップ文言・
  chord抑制（音量/曲が変わらない）・押下順逆・単独上キーの回帰テスト追加。

## 検証

- シミュレータ `make test` 全合格（core tests passed）。
- ファームウェアビルド成功：elf text 773,192（bt1比 +124）/
  bss 178,740（増減なし）。追加バッファ・ヒープなし。
- `rockbox-yp3-materia-loop1-261212.tar.xz`（776KiB）
  MANIFEST target=yp3・version=materia-loop1-261212・expect行あり、
  SHA256SUMS検証OK。sha256
  `75dcb2f6408bc7a208929cfd505b2a33b0f6d4767b18aaedfc71c7553f4dd925`。
- 未検証：実機でのchord感触（同時押し判定のしやすさ）、
  ポップアップ表示、実際のループ再生遷移。

## 実機テスト手順

1. flasher USE A FILEで上記tar.xzを選択して書き込み（解凍しない）。
2. 曲再生中に上＋右を同時押し → 「REPEAT ONE」ポップアップ確認。
3. 続けて同時押しで ALL → BGMORE → OFF と巡るか、REP表示も確認。
4. 上単独で音量＋、右単独で次曲が今まで通り効くか確認。
5. 戻し方：bt1パッケージ再書き込み／公式rockslop／「標準に戻す」。
