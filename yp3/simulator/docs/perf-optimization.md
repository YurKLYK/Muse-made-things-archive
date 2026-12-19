# Materia-UI 実機パフォーマンス最適化（2026-12-12）

対象ソース: ゆう提供 `Materia-YP3-…2.zip`（preview5相当、damage描画・2Hz制限・
PCM低残量時1Hz・ノクト1px/秒・PERF計測は既に入っていた）。
展開先 `~/workspace/yp3-port-work/materia-yp3-src/`、ビルドは
`~/workspace/yp3-port-work/materia-build/`（822b9f5e worktree +
integration.patch + apps/materia）。

## 特定したボトルネック（コード証拠）

1. **描画コードがキャッシュ無しXIPフラッシュ実行**（最大要因と推定）。
   フォーク `app.lds` はホット関数をSRAM常駐（SRAM_FUNCTIONS / .icode）
   させる設計で、コメントに「Now Playing描画100–120ms」「フラッシュ実行の
   EQ等で途切れた」とある。Materiaの fb/font/sprite/app/dsp はその対象外で
   全てXIP実行だった。
2. **ピクセル毎の除算**。`yp3_fb_window` は1ピクセルに65025除算×4、
   `yp3_fb_gradient_rect` は除算×4。背景＋窓で画面の大半を占める。
3. **LCD転送が常に全幅**。`lcd_update_rect` がx/widthを無視して行全体を
   DMAしていた（パネル窓はx/width対応済みなのに未使用）。
   `present()` も `lcd_update_rect(0, y, 128, h)` と全幅指定。
4. `yp3_fb_pixel` が毎ピクセル dirty_union + intersects を実行
   （文字・カーソル描画の内側ループ）。
5. SOUND MODE DSPもXIP実行（NORMAL時はスキップされるため通常再生では無関係）。

既存の対策（damage、2Hz、PCM critical時描画延期、スプライト事前変換、
フォント事前変換）は維持。デザイン・機能・ノクトは削除していない。

## 実施した最適化

- `YP3_HOT`（.icode = SRAM常駐）を fb 全プリミティブ、draw_text/shadow、
  カーソル、sprite_draw、render_region / render_now_playing / render_menu、
  dsp_process に付与。elfでアドレス 0x0080xxxx（SRAM）配置を確認。
- 窓グラデーション／背景グラデーションを固定小数点インクリメンタル化し
  ピクセル毎除算を全廃。画素差は最大1 LSB（ホストで旧/新比較、3636px差）。
- LCD部分転送を実装（フォーク lcd-yp3.c `push_rect`、行毎DMA、
  x/width偶数アライン、奇数時は全幅フォールバック）。
  `present()` は damage のx区間だけ転送する。
- dirty_union に「既存dirty内なら即return」を追加。
- クリップ外グリフのスキップ（マーキー時）。

## 計測（ホスト、gcc -O2、同一ベンチ）

| 処理 | 前 | 後 |
|---|---|---|
| full_render | 240 µs | 122 µs |
| region 12行 | 24 µs | 12 µs |
| window 124×94 | 46 µs | 16 µs |
| 背景グラデーション | 118 µs | 52 µs |
| text_shadow | 5.3 µs | 5.6 µs（誤差） |

ホスト数値は相対比較のみ。実機ではXIP→SRAM化の効果が上乗せされる見込み
だが、**実機計測は未実施**。断定しない。

LCD転送量: damage区間幅に比例するようになった。例: ノクト区間
（幅約40px）は全幅比で約31%、秒表示区間（32px）は25%。
転送回数は従来通り（damage生成2Hz、12行スライス）。

メモリ: elf text 771,460 / bss 177,924 バイト。.data（SRAM常駐コード含む）
34,748バイト。追加フレームバッファ・ヒープ確保なし。

## ビルド結果

- 通常版 `rockbox-yp3-materia-opt1-261212.tar.xz`（774KiB、
  sha256 e58d8dd4…）: ビルド成功、MANIFEST target=yp3・expect行あり、
  SHA256SUMS検証OK。
- 計測版 `rockbox-yp3-materia-opt1-perf-261212.tar.xz`（776KiB、PERF=1）。
- BASE純正イメージはVMに無いため mkpkg の --base 照合は省略
  （baseは照合のみでパッケージ内容には使われないことをmkpkg.pyで確認）。

## 残存・実機検証項目

- 実機での途切れ有無、歩行・マーキーの見え方、残像、メニュー操作、
  Bluetooth/FM、長時間再生は未検証。
- 段階検証: 計測版で `/.rockbox/materia-perf.cfg` に
  `record=1` + `mode=off` / `static` / `damage` / `full` を同一曲で比較し、
  `materia-perf.txt` と途切れ有無を記録する。
- まだ軽くできる余地: 静的背景の事前合成キャッシュ（RAM 40KiBと引換え）、
  damageスライスの統合、フォント資産のSRAM化（455KBは不可、頻出グリフのみ）、
  CPU boost条件の見直し。まず今回の効果を実機で測ってから判断する。

## 書き込み／ロールバック

flasher USE A FILE で上記tar.xzを選択（解凍しない）。SD挿入のまま、
ダウンロードモードを求められたら電源OFFで下ボタン＋USB。
戻し方は公式rockslop再書き込み、または「標準に戻す」で純正復元。
