# YP3 FFVII風カスタム音楽プレイヤー

安価なMP3プレイヤー「YP3」（SmartLink SL6801、128×160 RGB565、物理ボタン5個）を対象に、FINAL FANTASY VIIのクラシックなメニュー画面を参考にしたカスタム音楽プレイヤーの試作品です。

実機到着前なので、まずはPCシミュレーターでUI・操作・再生状態・キャラクター表示を検証できる形にしています。実機向けは既存のYP3向けRockbox移植をベースにし、テーマ機能で足りない部分だけをC言語でコアUIへ組み込む方針です。React、WebView、ブラウザエンジンを実機で動かす前提にはしていません。

![シミュレーター画面](screenshots/contact-sheet.png)

## 現在できていること

- 128×160、RGB565フレームバッファ（40KiB）への直接描画
- 濃紺グラデーション＋細い銀色ウィンドウ枠＋指差しカーソルのFFVII風UI
- メインメニュー
  - NOW PLAYING
  - MUSIC
  - PLAYLIST
  - FAVORITES
  - EQUALIZER
  - CONFIG
- 曲一覧、プレイリスト、お気に入り、再生画面、イコライザー、設定画面
- 再生画面
  - MP3埋め込みジャケット画像（ID3v2 APIC／ID3v2.2 PIC、JPEG／PNG）
  - 曲名・アーティスト名・アルバム名
  - 現在時間／全体時間と連動するATB風再生進捗バー
  - 再生・一時停止、リピート、シャッフル、音量表示
- 物理ボタン5個を想定した操作（短押し／長押し／リピート／Up+Left同時押し）
- 音楽ファイルの再帰スキャン（最大400曲）
- WAVの長さ・LIST INFOメタデータ、MP3のID3v2メタデータ読み取り
- 日本語を含むUTF-8曲名表示
  - 美咲ゴシックBDFを同梱し、既定で読み込み
  - BDFが無い環境向けの内蔵日本語サブセット
  - `--font-bdf` で別BDFへ差し替え、`--font-bdf none` で無効化
- 画面内を歩き回るドット絵キャラクター
  - 待機／歩行アニメーション
  - 上下左右の向き
  - 一定時間無操作で待機画面へ移行
  - microSD上の素材へ差し替え可能な `.ysp` 形式
- 設定・お気に入りの保存（ジャケット表示サイズ32／40／48pxを含む）
- スクリーンショット保存、デバッグログ、FPS／描画時間／dirty領域／メモリ使用量表示
- ヘッドレス実行と自動テスト

デモ曲はこの試作品用に生成したオリジナルの短いチップチューン風WAVです。キャラクターはクラウドをイメージした仮素材で、最終的には自作ノクティスドット絵へ差し替える想定です。

## ビルド

### Linux

必要なもの:

- C99コンパイラ
- make または CMake
- X11開発ヘッダー（GUIシミュレーター用）
- 任意: `ffplay`（PCで実際に音を出す場合）
- 任意: libjpeg／libpng開発ヘッダー（ジャケット画像デコード用。無い場合はデフォルト画像）

```sh
make
./build/yp3ff7-sim
```

CMakeの場合:

```sh
cmake -S . -B build-cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-cmake -j
./build-cmake/yp3ff7-sim
```

### Windows

Visual Studio 2022 Build Tools（MSVC）とCMakeを使います。GUIはWin32/GDI、音声はWindows MCI、ジャケット画像はWindows標準のWICでデコードします。UTF-8ソース対応の `/utf-8` と `S_ISREG` 互換マクロは組み込み済みなので、手動指定は不要です。

Visual Studioはマルチコンフィグジェネレーターなので、`CMAKE_BUILD_TYPE` は指定しません。

```powershell
cmake -S . -B build
cmake --build build --config Release
.\build\Release\yp3ff7-sim.exe
```

MinGWなどのシングルコンフィグジェネレーターでは、必要に応じて `-DCMAKE_BUILD_TYPE=Release` を付けてください。その場合、実行ファイルは `build\yp3ff7-sim.exe` にできます。

## 使い方

デモ曲で起動:

```sh
./build/yp3ff7-sim
```

自分の音楽フォルダを指定:

```sh
./build/yp3ff7-sim --music ~/Music
```

日本語曲名は同梱の美咲ゴシックBDFで表示されます。別フォントを使う場合:

```sh
./build/yp3ff7-sim --music ~/Music --font-bdf another-font.bdf
```

キャラクター素材を差し替える:

```sh
python3 tools/png2sprite.py my-noctis.png character.ysp 35 35
./build/yp3ff7-sim --sprite character.ysp
```

メモリ使用量を確認:

```sh
./build/yp3ff7-sim --music ~/Music --memory-report
```

ヘッドレスでスクリーンショット:

```sh
./build/yp3ff7-sim --headless --screen now --playing \
  --position-ms 4200 --screenshot now-playing.bmp --scale 3
```

キー入力を流し込む:

```sh
# D=Down, C=Center, U=Up, H=Home。小文字は長押し
./build/yp3ff7-sim --headless --keys DCDCUH --screenshot flow.bmp
```

## 操作

PCシミュレーターでは矢印キーとEnter/SpaceがYP3の十字キー＋中央ボタンに対応します。

| 操作 | メニュー／一覧 | 再生画面 |
|---|---|---|
| Up / Down | 選択移動 | 音量調整 |
| Left | 戻る | 前の曲 |
| Right | 決定 | 次の曲 |
| Center | 決定／再生 | 再生・一時停止 |
| Center長押し | お気に入り切替 | お気に入り切替 |
| Left / Right長押し | ページ移動 | シーク |
| Up長押し | リピート移動 | 停止 |
| Up+Left同時押し | ホーム | ホーム |

シミュレーター専用キー:

- `H` / `Esc`: Up+Left同時押しの代わり
- `F1`: デバッグ表示
- `F2`: `screenshot.bmp` 保存
- `[` / `]`: バッテリー残量の疑似変更（通常画面には表示しません）
- `Q`: 終了

実機の中央ボタン長押しは電源操作と競合するため、Rockbox統合時は既存キーマップに合わせて調整します。既存YP3 Rockbox移植ではUp+Leftがメニュー／ホームジェスチャーです。

## テスト

```sh
make test
```

CMakeの場合:

```sh
ctest --test-dir build-cmake --output-on-failure
```

スクリーンショット一式:

```sh
make screenshots
```

## ディレクトリ構成

```text
include/yp3ff7.h       ポータブルなUIコアの公開API
src/fb.c               RGB565フレームバッファと描画プリミティブ
src/font.c             UTF-8、ビットマップフォント、BDF読み込み
src/player.c           曲スキャン、メタデータ、再生状態
src/album_art.c        ID3ジャケット抽出とJPEG/PNGデコード
src/sprite.c           .yspスプライト読み込みと描画
src/app.c              画面遷移、入力、FFVII風UI描画、キャラクター
src/main_sim.c         Linux X11 / Windows Win32 / ヘッドレス前端
assets/demo/           オリジナルのデモWAV
assets/sprites/        仮キャラクターPNGと.ysp
tools/png2sprite.py    PNGスプライトシート変換
tools/make_demo_assets.py
tools/make_font_data.py
docs/research.md       調査結果と制約
docs/rockbox-integration.md
docs/sprite-format.md
docs/memory.md         メモリ使用量とジャケット画像方針
docs/materia-ui-reference.md  materia-ui描画仕様とライセンス調査
tests/test_core.c
```

## 実機へ進む前の安全条件

実機が届いても、復旧方法が確立されるまで書き込みは行いません。

1. ボタン配置、端子位置、About表示などで本当にYP3か確認する
2. 純正ファームウェア全体をバックアップする
3. ROMダウンロードモードと復旧手順を確認する
4. まずRockboxテーマ／フォントだけでどこまで行けるか検証する
5. キャラクター常駐表示などテーマで不可能な部分だけ、RockboxコアUIへ最小限組み込む

詳しくは [docs/research.md](docs/research.md) と [docs/rockbox-integration.md](docs/rockbox-integration.md) を参照してください。

## ライセンス

この試作品のコードは GPL-2.0-or-later です。Rockboxへ組み込む前提に合わせています。

Materia UIはデザイン参考のみで、Reactコンポーネントや素材はコピーしていません。FINAL FANTASY VIIはSquare Enixの商標です。本プロジェクトは非公式の個人用試作品です。

フォント等の第三者素材については [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) を参照してください。
