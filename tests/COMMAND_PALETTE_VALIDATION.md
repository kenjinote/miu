# #57 コマンドパレット検証記録

検証日: 2026-12-03（日本時間）。アプリ実装の対象コミット: `f66e2e4`。

## 実装

Windows、macOS、iOS/iPadOS、Androidに24コマンドのパレットを追加した。
英日エイリアス、ファジー検索と一致文字の強調、ショートカット表示、最大10件のMRU、
行番号ジャンプ、行結合、行末空白削除に対応する。検索は文書バッファを参照しない。
`@` は将来のシンボル検索用に予約しており、シンボル検索そのものは含まない。

## 確認済み

| 対象 | 結果・証拠 |
| --- | --- |
| 共通処理・ネイティブビルド | [CI 47061299951](https://github.com/kenjinote/miu/actions/runs/47061299951) の12ジョブ成功。MSVC/GCC/Clang/AppleClang、scalar/AVX2/NEON、Windows/macOS/iOSビルド、ARM64クロスコンパイルを含む。対象は `9ec1510`。以降のアプリ変更はAndroid Javaのみ。 |
| Windows共通テスト | CTest全8スイート成功。パレットは21,541アサーション成功。1万件の異常入力、Unicode一致位置、複数選択、Undo/Redoを含む。 |
| 大容量文書と検索 | 1GiB超の実ファイルをmmapした状態で14,000回検索。ローカルWindowsの平均は4.88626µs/クエリ。これは共通検索処理の平均値であり、各OSの描画時間や最大遅延ではない。 |
| メモリ検証 | Linux/WSLでパレットテストをASan/UBSan付きで実行し成功。 |
| Windows実操作 | Release実行ファイルで開閉、英日検索、一致文字、MRU、行移動、行結合・空白削除、Undo/Redo、領域外クリック、編集欄への復帰を確認。日本語IMEの未確定入力中のEnter/Escでパレットが誤終了しないことを確認。 |
| Android端末試験 | [CI 47111994170](https://github.com/kenjinote/miu/actions/runs/47111994170) の端末ジョブ成功。API 35エミュレーターで5テスト、失敗・スキップ0件。実EditText/InputConnection/JNIを使用。 |
| Androidリリース検証 | 同CIでAPK/AABビルド、単体テスト、Release Lint、LAUNCHER・バージョン・16KB ELFアライメントのプリフライトがすべて成功。 |
| Android画面 | 同CIの `palette-device-results` に空クエリ、`ttw`、日本語エイリアス検索のPNGを保存。入力欄のフォーカス、検索文字・一致強調・右端ショートカット、ソフトウェアキーボードとパネルの非重複を確認。 |

Androidの自動試験は変換中状態をInputConnectionで生成する。各ベンダーの日本語IME候補窓を
実際に操作する試験とは区別する。テスト内容と再実行手順は [README.md](README.md) を参照。

## 未確認の受入条件・実装上の差異

- macOS/iPadOSの実画面での日本語IME、タッチ、フォーカス復帰、画面回転は未確認。
- 各OSでの「1フレーム以内」の開閉と、検索から描画までの最大遅延は未計測。
- AndroidはNativeActivityのVulkanサーフェス上に通常のViewを重ねられないため、既存ツールバーと同じActivityに付属する `PopupWindow` を使用する。新規Activity/Dialog/WebViewは作らないが、イシューにある「別ウィンドウ生成を一切伴わない」を文字どおり満たす構成ではない。
- Windowsの検索入力欄は、DirectComposition上で文字とIMEを表示するためlayered child EDITを使用する。候補一覧は既存のDirect2D描画に統合する。

以上の未確認項目とAndroidの構成差異があるため、この記録は全受入条件の完了を宣言するものではない。
