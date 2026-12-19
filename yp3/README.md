# YP3 materia player — private source archive

**Private / non-commercial / unpublished personal project. Do not redistribute.**

YP3（無印、Rockbox移植）向けFFVIIメニュー風カスタムプレイヤーのソース保管用アーカイブ。
生成物（Rust `target/`、toolchain、cache、buildディレクトリ、カードイメージ、配布tar/zip）は含めない。

## 構成

- `simulator/` — `yp3-ff7-player` のgit追跡ファイル（112件中device-packageバイナリを除く）＋未追跡docs 3件。シミュレーター（C）、Companion（Rust、ソースのみ）、テーマ、ドキュメント。
- `materia-yp3-src/` — 実機向けmateriaソース一式（opt1/bt1時点）。
- `loop1/` — loop1版ソース（materia-yp3-srcと5ファイル差分: yp3_input.h / yp3ff7.h / app.c / input.c / test_core.c）。
- `rockbox-patches/` — Rockbox本体へのMuse変更分のみのパッチ。
  - ベース: `822b9f5e`（YP3 Rockbox port）→ `ee750cf2`（マスコットオーバーレイ）→ `f7a7cfbc`（materia UIデフォルト）。
  - `f7a7cfbc` はsparse-checkout由来の削除18,237件を含むため、全体を入れず追加・変更5ファイル
    （ff7_cursor_data.h / ff7_mascot_data.h / skin_display.c / settings.c / settings_list.c）の差分パッチのみを保存する。
    理由: Rockbox本体は上流で取得可能で、削除差分を保存すると復元時に本体を壊すため。
- `device-package/` — 配布パッケージ（tar.xz / src zip）のsha256マニフェストのみ。バイナリ自体は生成物として除外。

## ライセンス注意

- materia-ui（Bruce Blay、MIT License）由来: ウィンドウ色・ベベル・インク/ゲージ色・手カーソルビットマップ等の描画仕様と、操作音MP3（cursor / confirm / cancel / error / modal-open / save / toast / toggle-on / toggle-off）。ライセンス文は `simulator/assets/licenses/materia-ui-MIT.txt` に保持。再配布時はMITの表示条件に従うこと。
- Reactor7（Caveras、CC BY-NC-SA 3.0）を変換ASCIIビットマップとして使用。ライセンス文は `simulator/assets/licenses/Reactor7-LICENSE.txt`。非商用・継承条件あり。
- 美咲フォント、Liberation Mono / Noto Sans CJK（SIL OFL 1.1）の扱いは `simulator/THIRD_PARTY_NOTICES.md` 参照。
- RockboxはGPL-2.0-or-later。本プロジェクトのコードもそれに合わせる。
- FINAL FANTASY VIIはSquare Enixの商標。本アーカイブは非公式の個人制作物であり、Square Enixとは無関係。キャラクター由来のスプライト等を含むため、**公開・商用利用・再配布はしない**こと。

## 復元メモ

- 実機パッケージは `materia-yp3-src` / `loop1` の `build-materia.sh` から再生成する想定。生成物の同一性は `device-package/MANIFEST.sha256` で照合できる。
- Rockbox側は上流YP3ポート `822b9f5e` に `rockbox-patches/muse-changes-822b9f5e-to-f7a7cfbc.patch` を適用する。
