# materia-ui 描画仕様の調査メモ

2026-12-08に、GitHubの `bruceblay/materia-ui` 公開ソースアーカイブを取得し、CSSパッケージの `tokens.css`、`base.css`、`components.css`、React側のWindow／Gauge／Progress、フォントとスプライトのライセンスを確認しました。

## ライセンスと採用範囲

- リポジトリ本体とCSS／ReactパッケージはMIT License、Copyright (c) 2026 Bruce Blayです。
- 本プロジェクトは完全な個人利用・非商用・非公開で、ソースコードやビルド済みファームウェアの第三者配布は予定していません。
- 同梱フォント `Reactor7` はCC BY-NC-SA 3.0です。個人の非商用利用として、ASCIIグリフを小型ビットマップへ変換して直接使用しています。ライセンス文は `assets/licenses/Reactor7-LICENSE.txt` に保持しています。
- 手カーソル素材は、私的使用の範囲で35×22から18×11 RGB565へ縮小して使用しています。
- React、CSS、JavaScriptランタイムは含めず、C言語の描画エンジンで再現しています。
- FINAL FANTASY VIIはSquare Enixの商標です。本プロジェクトは非公式の個人用試作です。

## 抽出した仕様と128×160への換算

| 要素 | materia-uiの仕様 | 本実装 |
|---|---|---|
| ウィンドウ背景 | 4隅 `#0000b0`、`#000080`、`#000050`、`#000020` の放射グラデーション＋135度線形グラデーション | 同じ4色を双線形補間。左上が最も明るく右下が最も暗い |
| ウィンドウ枠 | 2pxの明色境界、内側にmid／inner／shadow、外側にslope／outer、半径6px | 半径2px相当で角を落とし、slope→light→mid→inner／shadowを1pxずつ重ねる |
| 余白 | 通常 `8px 14px`、compact `5px 10px` | 128px幅へ縮小し、本文は枠から約6px、カーソル列を別に確保 |
| フォント | Reactor7 32px、行高0.92、影 `2px 2px 0 #000` | Reactor7 ASCIIを可変幅ビットマップ化。日本語は美咲8×8、影1px |
| 文字色 | ink `#f0f0f4`、label `#38c8e8`、muted `#72748c`、yellow `#f0e442` | ink／label／yellowを採用。mutedは小型LCDの可読性のため少し明るく調整 |
| 選択状態 | 文字色は通常と同じink。手カーソル表示＋白6%の行背景 | 同じく白文字のまま、カーソルと薄い青の行背景で示す |
| 手カーソル | 35×22スプライトを44×28表示、影付き、0.8秒で3px横揺れ | 既存素材を18×11 RGB565へ縮小、黒影付き |
| ATBゲージ | 灰色円筒トラック、明色枠、緑の縦グラデーション。満タン時は淡黄色 | 高さ7pxへ縮小し、トラック3段＋fill3段で円筒感を再現 |

## 長文表示

- 文字影の1px分をクリッピング領域内に予約し、枠へ触れないようにしました。
- 再生画面のメタデータ列を62pxから67pxへ広げました。
- 収まらない曲名・アーティスト名・アルバム名は、開始位置で約1.3秒停止してから1px単位でスクロールし、16pxの間隔を空けて繰り返します。
- 文字幅はReactor7の可変幅、日本語8pxで計算します。描画はピクセル単位でクリッピングします。


materia-uiの操作音MP3（cursor / confirm / cancel / error / modal-open / save / toast / toggle-on / toggle-off）を `assets/sounds/` に保持し、シミュレーターのボタン操作音として使用します。
