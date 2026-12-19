# Materia-UI YP3 ソース

ベースコミットは [jaydens-tasty-slop/rockbox 822b9f5e999122bc25738fc9746bb7a17bb48fa6](https://github.com/jaydens-tasty-slop/rockbox/commit/822b9f5e999122bc25738fc9746bb7a17bb48fa6) です。ファームウェアは `apps/materia` の描画と入力を起動時から使います。

## ビルド

ベースコミットをチェックアウトし、`integration.patch` を `git apply` で適用します。ZIP の `apps/materia` を同じチェックアウトに配置します。GNU Arm Embedded Toolchain 10.3-2021.10 と Python 3、Perl、GNU make を用意し、Rockslop の `8715cfc` にある `packaging/mkpkg.py` を環境変数 `MKPKG`、検証済みの純正YP3ファームウェアを `BASE` で指定します。その後、チェックアウト直下で `sh /path/to/build-materia.sh` を実行します。

PC 上のエミュレータは `cmake -S apps/materia -B build-sim` と `cmake --build build-sim --config Release` でビルドできます。起動時の作業ディレクトリは `apps/materia` です。

`test-native-pixels.sh` は共有ソースのディレクトリを最初の2引数に指定し、通常と実機用バイト順の RGB565 描画を比較します。3番目の引数は出力ディレクトリです。旧版はアニメーション速度が異なるため、そのタイミングの画面は比較対象にしません。

`apps/materia/device/generate_assets.py` は添付の Noctis スプライトと美咲ゴシックから実機用のテーブルを生成します。スプライトや文字を再制作する工程はありません。

実機用ノクトは元の16フレームから、透過部分を除いたRGB565画素列へビルド時に変換します。実機の描画中はパレット変換・拡大縮小を行いません。元画像とエミュレータ用 `.ysp` は維持します。

## 性能診断ビルド

`PERF=1 sh /path/to/build-materia.sh` で計測機能を含めます。通常ビルドでは `PERF` を省略します。ビルドフラグを切り替える際は別のビルドディレクトリを使います。ログには背景グラデーション、窓、影付き文字、ノクトの描画時間も個別に記録します。これらは重なり合う描画時間なので、単純に加算して全体時間と比較しません。

SD カードの `/.rockbox/materia-perf.cfg` に `record=1` を指定すると、次回起動後の再生を計測します。UI の切り分けには `mode=off`（再生中の描画停止）、`mode=static`（アニメーション停止）、`mode=full`（比較用の全画面更新）、標準の `mode=damage` を使います。`hz=1` から `hz=25` と `animation=0` も指定できます。通常は2回/秒、PCM残量が低い場合は最大1回/秒、ノクトは1秒に1画素を標準設定とします。設定を変えたら再起動してください。結果はUSB接続時または電源終了時に `/.rockbox/materia-perf.txt` に保存されます。ログ保存中は再生を停止します。

計測は低負荷ですが、`MATERIA_PERF` を有効にした場合だけ追加されます。`wall_us` は約71分で折り返す32ビット時計の差なので、比較測定は1回60分以内にしてください。`pcm_min_committed_bytes` はリング内の確定済みチャンクの最小値で、瞬間的なハードウェアDMA残量そのものではありません。`suspected_underruns` はPCM供給経路で空になった回数です。各モードを同一曲・同一音量で比較し、音の途切れも記録してください。
