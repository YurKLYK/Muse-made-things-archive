# Prism Front

Prism Launcher のインスタンス一覧を、参考画像のような
「グループ別グリッド + 右側詳細パネル」で表示する Tauri 製フロントエンド。

Prism 本体はフォークしない。データは読み取り専用で読み、
起動・編集・追加・アカウントなど状態を変える操作は Prism 本体に委譲する。
認証・Java 管理・Mod 導入は全部 Prism の仕事のまま。

## 起動方法（Windows）

前提: Rust (stable, MSVC) と Microsoft C++ Build Tools、WebView2（Windows 11 は標準搭載）。
Prism Launcher が通常インストール（`%LOCALAPPDATA%\Programs\PrismLauncher`）で、
データが `%APPDATA%\PrismLauncher` にある場合は設定不要。

```powershell
cd prism-front
cargo run --release -p prism-front-app
```

初回は Tauri の依存クレートのコンパイルで数分かかる。
2回目以降は `run.bat` ダブルクリックでもよい（ビルド済み exe があればそれを起動する）。

単体 exe が欲しい場合:

```powershell
cargo build --release -p prism-front-app
.\target\release\prism-front.exe
```

## ポータブル版など、場所が違う場合

環境変数で上書きできる。パスは自分の環境のものに置き換えて使う。

```powershell
$env:PRISM_DATA_DIR = "D:\Games\PrismLauncher"        # prismlauncher.cfg や instances\ があるフォルダ
$env:PRISM_BIN      = "D:\Games\PrismLauncher\prismlauncher.exe"
cargo run --release -p prism-front-app
```

データフォルダの既定の探索先:
Windows `%APPDATA%\PrismLauncher` / macOS `~/Library/Application Support/PrismLauncher` /
Linux `~/.local/share/PrismLauncher`（Flatpak のデータフォルダも探す）。
`prismlauncher.cfg` の `InstanceDir` / `IconsDir` 上書きにも追随する。

## できること

- 実インスタンスをグループ別に表示（`instgroups.json` の順序・非表示グループも反映）
- カスタムアイコン画像の表示（組み込みアイコンは CSS 描画プレースホルダ）
- Minecraft / ローダーのバージョン、最終プレイ日時、セッション時間、累計プレイ時間
- 再生ボタン / ダブルクリックで起動（`prismlauncher -d <データフォルダ> --launch <ID>`）
- 起動中表示。ゲーム終了を検知してプレイ時間を再読み込み
- Edit → Prism のインスタンス設定画面（`--show`）、Folder → インスタンスフォルダを開く
- ＋ / 設定 / アカウント → Prism 本体を開く
- ウィンドウにフォーカスが戻ったときに自動再読み込み
- アカウント名表示（`accounts.json` からは名前だけを抽出。トークンや UUID は
  デシリアライズ自体せず、フロントにも渡らない）

## まだできないこと

- Export / Duplicate / Create shortcut / Delete は未実装（Prism 本体でどうぞ）
- `AdditionalInstanceDirs`（追加のインスタンスフォルダ）は未対応
- Flatpak 版 Prism のバイナリ自動検出は未対応（`PRISM_BIN` にラッパーを指定すれば可）
- 起動中判定は `--launch` 子プロセスの生存で見ているため、Prism 側の設定
  （起動後にランチャーを閉じる等）によっては早めに「終了」扱いになることがある

## 構成

```
prism-front/
├── ui/index.html            フロント（単一ファイル。ブラウザで開くとサンプル表示）
├── crates/prism-core/       Prism データの読み取り専用パーサ（ユニットテスト付き）
└── src-tauri/               Tauri アプリ本体。コマンドは get_state / launch_instance /
                             running_instances / show_instance / open_prism /
                             open_instance_folder / open_data_folder
```

フロントはファイルシステムにもプロセスにも直接触れない。
すべて Rust 側コマンド経由で、インスタンスIDはパストラバーサル検証を通る。

## テスト

```powershell
cargo test -p prism-core
```

フィクスチャの Prism データフォルダを作って、グループ・プレイ時間・アイコン・
アカウント名の読み取りと、トークンが状態 JSON に混入しないことを検証する。
