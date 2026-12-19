# BGMore seamless loop

BGMoreのループ検出は、実機再生中ではなくPCで事前解析する。

```powershell
py tools\bgmore_analyze.py "D:\Music"
```

各曲の隣に `song.mp3.bgmore` が作られ、`loop_start_ms` と `loop_end_ms` が保存される。シミュレーター／実機はCONFIGのREPEATで `BGMORE` を選ぶと、終了位置で開始位置へ戻る。sidecarが無い曲では通常の1曲リピートになる。

## 処理性能

- 解析: スペクトル特徴量とラグ探索が重く、512KiB SRAMのYP3で再生しながら行うのは現実的でない
- 再生: 位置比較とシークだけなので、実機負荷はほぼ無視できる
- 保存: 曲ごとに数十バイトのsidecar。microSD側に置ける

将来、充電中・停止中に実機で低速解析する余地はあるが、まずはPC事前解析が安全。

BGMore algorithm reference: https://github.com/shipshapen/BGMore (MIT)

## YP3 Companion

`YP3 Companion.bat` を起動すると、PCの音楽フォルダと有線接続したYP3/SDカードを選んで、BGMore解析とコピーをまとめて実行できる。フォルダ構成は維持され、解析済みsidecarと同一ファイルはスキップされる。

Rust版Companionにはyt-dlp連携もある。URLを貼って「ダウンロード→解析→転送」を押すと、m4a優先で音声をダウンロードし（ffmpeg不要）、`Downloads` フォルダでBGMore解析してsidecarごとYP3へコピーする。yt-dlpが無ければ初回に公式リリースをSHA-256検証付きで自動取得する。プレイリスト全部の取得も選択できる。
