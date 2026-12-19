# Rockbox統合計画

## 方針

音楽プレイヤーとして正常に機能することを最優先し、既存YP3 Rockbox移植の再生、ファイル管理、デコード、Bluetooth、設定保存を再利用します。

```text
Rockbox core
  ├─ playback / codecs / filesystem / database / Bluetooth
  ├─ theme engine (WPS/SBS, fonts, icons, progress bars)
  └─ small native FFVII UI layer
       ├─ menu / now-playing layout
       ├─ album art / ATB-style progress bar
       └─ wandering sprite overlay
```

React、WebView、ブラウザエンジンは実機で使いません。Materia UIはデザイン参考のみです。

## Phase A: テーマのみ

まず書き込みリスクの小さい範囲で検証します。

1. 128×160向けWPS/SBSテーマを作る
2. backdrop画像は使わず、単色＋枠＋アイコンで構成する
3. 美咲フォントBDFをRockbox `convbdf` で `.fnt` 化する
4. 日本語曲名、アーティスト名、再生位置、音量、バッテリーを確認する
5. テーマ適用後もデータベースが開けるか、再生が途切れないか確認する

この段階ではメインメニュー完全置き換えとキャラクター常駐表示は目指しません。

## Phase B: UISimulatorでコアUI試作

YP3 Rockbox移植のUISimulatorを使います。

```sh
mkdir build-yp3-sim
cd build-yp3-sim
../tools/configure
# target: 6801 または yp3
# build type: Simulator
make
./rockboxui
```

本試作品の `src/app.c` は、そのままRockboxへコピーするためのものではありません。画面構成、状態遷移、ゲージ、キャラクター更新の仕様を、Rockboxの `apps/gui`、WPS、skin engine、button actionへ写像するための参照実装です。

移植時の分離:

- 描画: Rockbox LCD APIへ置き換え、既存フレームバッファを使う
- 入力: `ACTION_STD_*`、`ACTION_WPS_*` へ対応付ける
- 再生状態: Rockbox playback API／WPS tagから取得する
- 設定: Rockbox global settingsへ追加する
- スプライト: microSDから1フレームだけ読む
- フォント: Rockbox `.fnt` グリフキャッシュを使う

## Phase C: ネイティブUI組み込み

プラグイン方式は採用しません。YP3ではcodecとpluginが約128KiBのarenaを共有し、プラグイン起動で再生が止まるためです。

組み込み候補:

- WPS描画後の小さなoverlay hook
- メインメニュー描画の差し替え
- 待機画面／スクリーンセーバー相当の画面
- 設定項目: character on/off、animation level、sprite path、idle timeout

制約:

- 追加フレームバッファ禁止
- 再生中の大きなmalloc禁止
- 1回の描画で全画面を何度も塗り直さない
- キャラクター更新は最大8fps程度から開始
- SD読み込みはフレーム単位、失敗時はキャラクターだけ無効化
- 音飛びが出たらアニメーション頻度を下げるか自動停止する

## Phase D: 実機検証

実機到着後、次を順番に行います。

1. 個体確認
   - ボタン5個、記号が成形、リセット穴が右
   - スピーカーが背面上面
   - USBが下右、イヤホンとSDが左
   - About表示が `yp3_*` 系
2. 純正ファームウェア全体のバックアップ
3. ROMダウンロードモード確認
4. 復旧手順の確認
5. Rockbox通常ビルドで再生・Bluetooth・SDを確認
6. テーマのみ適用
7. ネイティブUIを小さく有効化
8. MP3/FLAC/Opus等で音飛び、操作遅延、メモリ、バッテリーを測定

復旧方法が確立されるまでは実機へ書き込みません。

## 受け入れテスト

- Rockbox起動、MP3再生、Bluetooth接続
- 日本語曲名（ひらがな・カタカナ・漢字混じり）が文字化けしない
- テーマ適用後もデータベースが開ける
- 再生しながらメニューを開いても落ちない／音が途切れない
- キャラクター表示ONでも再生位置ゲージと操作が遅れない
- スプライト素材が無い／壊れている場合でも音楽再生は継続する
- 純正ファームへ戻せる
