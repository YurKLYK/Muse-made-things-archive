# 実機移植（2026-12-12 開始）

実機確定：無印YP3（YP3-Sではない）。純正 `yp3_2.0.43`、Bluetooth名
`YP3_95`、microSD左、電源スライドスイッチなし。rockslop版Rockbox
`822b9f5e99-261122` を公式flasherで書き込み済み、純正バックアップ
`yp3-6daada51-20261212-060351-stock.bin` 保存済み、実機で音楽再生確認済み。

## フォーク／パッケージ調査（2026-12-12、HEAD = 実機と同じ 822b9f5e）

- Rockboxフォーク: `jaydens-tasty-slop/rockbox`。HEADが実機に焼かれた
  版と一致したため、以下の制約は実機そのものの制約として読める。
- flasher: `jaydens-tasty-slop/rockslop`。**USE A FILE** で
  `rockbox-yp3-<version>.tar.xz` パッケージを受け取る。パッケージは
  フォーク側 `tools/yp3/release.sh` が作る：ARMツールチェーン
  （gcc-arm-none-eabi 10.3-2021.10、sha256ピン留め）で
  `tools/configure --target=yp3 --ram=1 --type=N` →
  `rockbox.elf` + XIPコーデック（`codecs.flash`、flash
  0x0e0000..0x150000）→ `make fulltar` のカードツリー（`.rockbox/`：
  コーデック、フォント、アイコン、テーマ等）→ rockslop側
  `packaging/mkpkg.py` でtar.xz化。書き込み前にflasherが必ず
  純正フラッシュ全体をバックアップし、ブートセクタ照合に失敗した
  個体は拒否する。SD同期だけ失敗した場合は再書き込みなしで
  カード同期のみ再実行できる。
- SD側 `.rockbox/` にテーマ／WPS／SBS／フォント／アイコンが入る。
  つまり**テーマは再書き込みなしでSDコピーだけで差し替えられる**。
- `firmware/export/config/yp3.h` で確認した制約：
  - `HAVE_NO_BACKDROP_FILES`：backdrop画像は読み込まれない
    （1枚40KiBのヒープを食い、cabbiev2の2枚で再生バッファが
    確保できずOOMしたため）。色・フォント・アイコンは残る。
  - `HAVE_ALBUMART` 未定義：ジャケット表示は無効。cabbiev2 YP3用
    WPSの `%Cl` は常に不成立側に落ちる。
  - `CODEC_SIZE = PLUGIN_BUFFER_SIZE = 128KiB - retained`、
    `HAVE_SHARED_CODEC_PLUGIN_BUFFER`：プラグイン起動で再生停止。
  - `MAX_FONT_SIZE 4000`（フォント確保バッファ上限バイト）、
    `TARGET_SKIN_FONT_GLYPHS 48`（スキンフォントのグリフキャッシュ）。
  - `HAVE_BUILTIN_LANGUAGE_ONLY`：UI言語は英語のみ。メタデータの
    コードページ変換は保持されるので、日本語曲名はフォント次第で出る。
  - 音声バッファ上限64KiB、ガード24KiB、PCMリング32KiB
    （arena側56KiB）。重いテーマは再生を圧迫しうる。
- キーマップ（`apps/keymaps/keymap-yp3.c`）：一覧は上下移動、
  右／中央離しで決定、左離しで戻る、中央長押しでコンテキスト、
  Up+Leftでホーム。再生画面は中央離しで再生／一時停止、左右離しで
  前／次曲、左右長押しでシーク、上離しで音量+、上長押しで停止、
  下で音量-、Up+Leftでメニュー。シミュレーターの操作系とほぼ一致。
- フォント：カードには全BDF変換済み `.fnt` が入る
  （`12-Sazanami-Mincho.fnt` 等の日本語フォント含む）。
  美咲ゴシックBDFも `tools/convbdf -f` で `.fnt` 化できることを
  VMで確認（248KiB、7171グリフ）。

## Stage A：テーマ／WPSのみ（再書き込みなし）— 作成済み

`device-theme/.rockbox/` にSDコピー用パッケージを用意した。
生成スクリプトは `tools/make_device_theme.py`。

- `themes/ff7materia.cfg`：深青背景、白文字、シアンの選択文字、
  グラデーション選択バー、日本語UIフォント（さざなみ12）。
  cfgの値はベース名形式（Rockboxがパスと拡張子を補う）。
- `wps/ff7materia.wps`：NOW PLAYING画面。
  - backdrop不可のため、グラデーションは8段の単色ビューポート帯で代替。
    **正直な限界：四隅からにじむmateria-uiの放射グラデーションは
    テーマでは再現できない。** 帯状の段差は残る。
  - 銀枠は4辺の薄いBMPストリップ（各4px厚）。
  - 指差しカーソル（materia-ui素材18×11、シミュレーターと同一）。
  - ノクティス正面2コマ（35×35×2、縦ストリップ）を0.3秒間隔で
    その場歩行アニメーション。**歩き回りはテーマでは不可能**
    （位置は固定。移動はStage Bのコア描画が要る）。
  - ATB風プログレスバー（実再生位置連動、`%pb` + 緑グラデーションBMP）。
  - 曲名／アーティスト／アルバム（スクロール）、再生状態、
    リピート／シャッフル、次曲、音量、バッテリー。
  - スキン画像合計 11,440バイト（RGB565換算）。純正cabbiev2
    YP3用WPSの画像合計約11,002バイトと同水準に抑えた。
- `wps/ff7materia.sbs`：深青タイトルバー＋バッテリー＋時計。
- `fonts/08-MisakiGothic.fnt`：WPS内蔵フォント用に同梱。

### Stage A インストール／テスト／ロールバック（ゆうの作業）

1. YP3をUSB接続し、SDカードがドライブとして見える状態にする。
2. ZIP内の `device-theme/.rockbox` フォルダの中身を、SDカードの
   `.rockbox` フォルダへ上書きマージコピーする（既存ファイルは消さない）。
3. USBを安全に取り外し、本体で
   Settings > Theme Settings > Browse Themes > ff7materia を選ぶ。
4. 確認：NOW PLAYING画面の見た目、日本語曲名が文字化けしないか、
   再生が途切れないか、メニューが開けるか、データベースが開けるか。
5. ロールバック：Browse Themesで元のテーマ（cabbiev2等）を選び直すだけ。
   SD上の追加ファイルを消す必要はない。再書き込みは一切不要。

未検証：checkwps（WPS構文検証ツール）はSDL開発ヘッダーがVMに無く
ビルドできなかったため、WPS構文の機械検証は未実施。タグは純正
cabbiev2 YP3用WPSで使われているもの中心に限定したが、実機で
テーマが弾かれた／表示が崩れた場合はその画面写真が次の手がかりになる。

## Stage B：コアC統合計画（テーマで不可能なもの）

| 機能 | テーマ可否 | 組み込み先（フォーク内） |
|---|---|---|
| 歩き回るマスコット（再生中常駐） | 不可（固定位置アニメのみ） | `apps/gui/skin_engine/skin_render.c` のWPS描画後、または `apps/gui/statusbar-skinned.c` 相当の定期描画にoverlay。プラグイン不可（再生停止） |
| SOUND MODE DSP | 不可 | `lib/rbcodec/dsp/dsp_core.c` の `dsp_process` チェーンに段を追加。`src/dsp.c` は整数演算・状態約1,080バイトで移植前提の作り。Bluetooth／スピーカー／有線すべてPCM経路共通かは要確認 |
| BGMoreシームレスループ | 不可 | `apps/playback.c` の曲終端処理で `.bgmore` サイドカーのloop_end到達時にloop_startへシーク。サイドカー読みは曲開始時のみ |
| 日本語タイトル | 可（フォント次第） | Stage Aでさざなみ12＋美咲8を投入済み。グリフキャッシュ48個での再描画頻度は実機確認 |
| ジャケット画像 | 不可（HAVE_ALBUMART無効） | 有効化はメモリ次第。48×48 RGB565で4.6KiB＋デコーダ作業領域。PC側事前変換（Companion）でSDに置く方式が安全。まずは有効化可否をビルドで試す |
| メインメニュー完全置き換え | 不可（色と選択バーまで） | `apps/gui/list.c` / `apps/root_menu.c` の描画差し替え。影響範囲が大きいので最後 |

メモリ予算（Stage B追加分）：UI状態2KiB未満、スプライトは
パレット＋1フレーム（35×35 indexed=1,225バイト）、DSP状態約1.1KiB、
追加フレームバッファ禁止（既存40KiB再利用）、再生中の大きなmalloc禁止。

### ビルド経路の検証結果（2026-12-12 VM）

- ARMツールチェーン gcc-arm-none-eabi 10.3-2021.10 を公式配布から
  取得しsha256一致を確認（展開時の所有者変更エラーは無害）。
- フォークHEAD（822b9f5e、実機と同一版）で
  `tools/configure --target=yp3 --ram=1 --rbdir=/.rockbox --type=N`
  → `make rockbox.elf lib/rbcodec/codecs/xip/codecs.flash` が
  **成功**。`rockbox.elf` text 721,116 / bss 169,124 バイト、
  `codecs.flash` 448KiB（flash 0x0e0000..0x150000、5コーデック）。
- 未実施：プラグイン全ビルド、`make fulltar`、rockslop
  `mkpkg.py` によるパッケージ化（flasher用tar.xz生成）。
  カスタムファームを焼く段階になったら、release.sh一式を通して
  USE A FILEで渡す。書き込み自体はゆうが行う。
- UISimulator／checkwpsはSDL開発環境が無く未ビルド。

## 次の実機テスト

Stage AテーマをSDへコピーして適用し、NOW PLAYING画面の写真と、
日本語曲名・再生の途切れ有無を教えてほしい。それが通れば
Stage Bの最初のコア変更（マスコットoverlayかDSPか）を決める。

## Stage B-1：歩き回るマスコットoverlay（2026-12-12、要再書き込み）

ゆうの許可（フォークを信頼してビルド継続・再書き込み可）を受けて実装。

- フォーク `~/workspace/yp3-port-work/rockbox` master `ee750cf2`
  （親 822b9f5e＝実機版）。変更は2ファイルのみ、pushなし。
  - `apps/gui/skin_engine/skin_display.c`：`skin_update` のWPS描画後に
    overlay。再生中のみ、正面4コマ、120msごとに1px・1コマ、
    x=6..87 を一定速度で往復（位置は current_tick から算出するので
    WPS更新間隔に依らず等速）。レーン背景（128×35）を保存・復元して
    残像を防ぐ。追加フレームバッファなし。
  - `apps/gui/skin_engine/ff7_mascot_data.h`：自作ノクティス正面行の
    indexed変換（23色パレット＋4フレーム、約4.9KiB）。
- メモリ影響：elf text 721,116→726,308（+5,192）、bss
  169,124→178,100（+8,976、うちレーン背景8,960）。ヒープ確保なし。
- ビルド検証：release同条件（`-DYP3_RECOVERY_WATCHDOG`）で
  rockbox.elf＋XIPコーデック＋プラグイン（-k、入らない大型数個と
  scrambleイメージのみ失敗＝release.shでも想定内）＋fulltar成功。
  Stage Aテーマ ff7materia をカードツリーに同梱。
- パッケージ：`device-package/rockbox-yp3-ff7mascot1-261212.tar.xz`
  （約12MB、sha256同梱）。MANIFEST target=yp3、expect行あり
  （ブートローダ不一致個体はflasherが拒否）。カード1223ファイル。
  注意：公式assets（追加テーマ束・RockGPTモデル）は含まない。
  SD同期がミラー方式だとそれらが消える可能性があるが、
  公式パッケージ再書き込みで戻る。音楽ファイルには触れない想定。
- 未検証：実機表示（歩行・残像・文字重なり）、再生途切れ、
  テーマ未適用時の見え方。シミュレーター表示も未実施。

### 書き込み手順（ゆうの作業）

1. 本体充電、microSD挿入のままPC接続。
2. rockslop-flasherを起動し **USE A FILE** で
   `rockbox-yp3-ff7mascot1-261212.tar.xz` を選ぶ。
3. 画面の案内に従う。ダウンロードモードを求められたら電源OFFで
   下ボタン押しながらUSB接続（画面が点かなければ成功）。
4. 書き込み＋SD同期が終わるまでUSBを抜かない。
5. 起動したらテーマ ff7materia を選び、曲を再生して
   NOW PLAYING画面を写真で送ってほしい（ノクティスの位置・残像・
   文字の重なり・再生の途切れ有無）。

### ロールバック

- 素のrockslopへ：flasherで公式 `822b9f5e99-261122` を選び直して
  書き込むだけ。
- 純正へ：flasherの「標準に戻す」で、保存済み純正バックアップ
  `yp3-6daada51-20261212-060351-stock.bin` から復元。
- 起動しない場合：下ボタン＋USBでダウンロードモード（ブートROM）
  に入り、flasherから再書き込み／標準に戻す。

## Stage B-2：materia UIをデフォルト化＋コア描画NOW PLAYING（2026-12-12）

実機写真で「マスコットは歩くがテーマ未適用のWPSに重なる」ことを確認。
ゆうの指示「設定から選ぶ形式でなく最初からmateriaUIでいい」を受けて実装。

- フォーク `f7a7cfbc`（親 ee750cf2、pushなし）。注意：このコミットには
  作業ツリーに既にあった大量の削除（sparse checkout由来と思われる）も
  含まれてしまった。ビルド／パッケージはコミット前に生成済みで影響なし。
  フォークを他所へpushする前に要確認。
  - `apps/gui/skin_engine/skin_display.c`：WPS表示をコア描画に置き換え。
    per-pixel深青グラデーション（四隅 bilinear、backdrop不要）、銀枠、
    指差しカーソル、曲名／アーティスト／アルバム（マーキー、影付き）、
    ATB風プログレス（実再生位置）、リピート／シャッフル／音量／次曲。
    マスコットは予約レーン y=64..98 のみを歩き、文字に重ならない。
    一時停止中は静止、停止中は左端で静止。
  - `apps/gui/skin_engine/ff7_cursor_data.h`：materia-uiカーソル18×11。
  - `apps/settings.c`：起動時（settings_apply）にフォント
    12-Sazanami-Mincho、WPS/SBS ff7materia、materia配色を強制。
    保存済みテーマ選択や設定リセットに依らず最初からmateria UI。
  - `apps/settings_list.c`：YP3のデフォルト値自体も同内容に変更。
- メモリ：elf text 726,308→728,388（+2,080）、bss 178,100→169,124
  （-8,976、レーン背景保存が不要になった分）。追加フレームバッファ・
  ヒープ確保なし。
- WPSテーマ側もレーンを空けるよう修正済み（コア描画が主、テーマは予備）。
- ビルド検証：release同条件（EXTRA_DEFINES=-DYP3_RECOVERY_WATCHDOG）で
  rockbox.elf＋XIPコーデック＋プラグイン（-k、大型数個失敗は想定内）＋
  fulltar成功。パッケージ `device-package/rockbox-yp3-ff7materia2-261212.tar.xz`
  （約12MB、sha256同梱、MANIFEST target=yp3・expect行あり、カード1223ファイル、
  ff7materiaテーマ＋さざなみフォント同梱確認済み）。
- 未検証：実機表示（グラデーション・文字・マーキー・歩行・残像）、
  再生途切れ、メニュー配色／日本語フォントの見え方、Bluetooth／FM。
  プレビュー画像はPC上のレイアウト再現で実機写真ではない。
  公式assets（追加テーマ束・RockGPTモデル）未同梱の注意はB-1と同じ。

### 書き込み手順（ゆうの作業）

1. 本体充電、microSD挿入のままPC接続。
2. rockslop-flasherで **USE A FILE** →
   `rockbox-yp3-ff7materia2-261212.tar.xz` を選ぶ（解凍しない）。
3. 案内に従う。ダウンロードモードを求められたら電源OFFで
   下ボタン押しながらUSB接続。
4. 終わるまでUSBを抜かない。
5. 起動したら**テーマ選択は不要**。そのまま曲を再生して
   NOW PLAYING画面とメニュー画面の写真を送ってほしい
   （文字の重なり・日本語曲名・歩行・再生の途切れ有無）。

### ロールバック

- 前版へ：`rockbox-yp3-ff7mascot1-261212.tar.xz` をUSE A FILEで再書き込み。
- 素のrockslopへ：公式 `822b9f5e99-261122` を選び直して書き込む。
- 純正へ：flasherの「標準に戻す」で純正バックアップから復元。
- 起動しない場合：下ボタン＋USBでダウンロードモードから再書き込み。
