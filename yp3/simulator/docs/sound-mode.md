# SOUND MODE

再生画面でDown長押しすると開く。音楽を止めずにモードと強度（0-100%）を変更でき、設定は保存される。

- NORMAL / 8-BIT / 16-BIT / PS1 / AM RADIO / FM RADIO / CASSETTE / REGALIA
- `src/dsp.c` は固定小数点相当の整数演算のみで、デコード後PCMへ直接適用する
- 状態は約1KiB（カセット用256フレーム遅延含む）、追加の大容量バッファなし
- モード切替時は256フレームのクロスフェード、出力はソフトクリップで音割れを抑制
- 実機ではRockbox DSPチェーンのPCM段へ組み込み、有線／Bluetooth／スピーカー共通で適用する想定。実機負荷は未確認

シミュレーター確認:

```sh
./build/yp3ff7-sim --dsp-benchmark
./build/yp3ff7-sim --render-effect assets/demo/01_hoshikuzu.wav regalia.wav regalia 70
```
