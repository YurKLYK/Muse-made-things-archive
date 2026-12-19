# muse-made-things-archive

ゆうとMuse（みゅず）が一緒に作ったものの、ソースだけの私的アーカイブ。非公開・非商用・再配布禁止。
ビルド成果物（target / node_modules / bin / obj 等）は含まない。

作成: 2026-12-19

## フォルダ

- `yp3/` — YP3向けFFVIIメニュー風カスタムプレイヤー（simulator＋Companion Rustソース、materia-yp3-src、loop1、Rockbox差分パッチ、device-packageのsha256マニフェスト）。ライセンス注意は `yp3/README.md` 参照（materia-ui MIT、Reactor7 CC BY-NC-SA 3.0、美咲フォント/OFL、Rockbox GPL-2.0-or-later、FFVIIは商標・非公式）。
- `prism-front/` — Prism Launcherフロントエンド（Tauri、実データ読み取り版）。
- `prism-front-prototype/` — 同プロトタイプ（HTML）。
- `switchbridge/` — SwitchBridge（Windows、映像/音声キャプチャ）。
- `yp3-sprite-template/` — YP3マスコット用スプライトテンプレート（テキスト分のみ）。
- `chatgpt-creative/` — ChatGPT exportから創作関係の会話だけを抜き出したMarkdown（FFXV/KH二次創作、TRPGシナリオ、創作設定・キャラ考察）。選定基準は同フォルダのREADME参照。

## バイナリアセットについて

GitHub connectorのsnapshot pushはUTF-8テキストのみ対応のため、wav / png / mp3 等のバイナリアセット106件（約7.3MB）はpushしていない。
一覧とsha256は `OMITTED-BINARIES.md` にある。原本はローカルworkspaceに残っている。

## 入れていないもの

Discord bot（メンバーメモ・秘匿HO・状態ファイルを含む）、生成動画の中間素材、アバター・アップロード写真、ChatGPT export原文（創作関係の抜粋のみ `chatgpt-creative/` に収録）。
