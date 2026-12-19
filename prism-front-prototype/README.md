# Prism Front Prototype

Prism Launcher のインスタンス一覧を、参考画像のような
「グループ別グリッド + 右側詳細パネル」で表示するフロントエンドの見た目試作。

## 開き方

`index.html` をブラウザで開くだけ。ビルド不要・単一ファイル。

## 試作でできること

- インスタンスをクリックすると右側パネル（アイコン / 名前 / バージョン / プレイ時間）が切り替わる
- グループ見出しクリックで折りたたみ
- 再生ボタン、またはインスタンスのダブルクリックで「起動中」状態のモック表示
  （実際には起動しない。トーストに実行予定のコマンドが出る）
- ← → キーで選択移動
- Edit / Folder / Export などのボタンはトースト表示のみ（未接続）
- アイコンはすべて CSS 描画のプレースホルダ（本実装では Prism のアイコン画像を使う）

## 本実装への接続メモ

- データ取得: Prism のデータフォルダ配下 `instances/` を走査し、
  各インスタンスの `instance.cfg`（名前・アイコン・プレイ時間など）と
  `mmc-pack.json`（Minecraft / ローダーのバージョン）、
  グループ情報 `instgroups.json`、アイコン画像フォルダを読む
- 起動: `prismlauncher --launch <インスタンスID>`（ID はインスタンスフォルダ名）
- 編集画面: `prismlauncher --show <インスタンスID>` で Prism 側の設定画面を開く
- 器の候補: Tauri (Rust) でこの HTML/CSS/JS をそのまま載せるのが最短
- 認証・Java 管理・Mod 導入は Prism 側に任せるので、このフロントは
  Prism 本体をフォークせず、GPL の影響も受けない独立プログラムとして作れる見込み

CLI の仕様: https://prismlauncher.org/wiki/getting-started/command-line-interface/
