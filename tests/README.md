# 共通 C++ 回帰テスト

CMake 3.22 以降、C++20 コンパイラ、Python 3 が必要です。テストフレームワークの
ダウンロードは不要です。文字コード判定ライブラリ CED は、アプリと同じ
`include/` 内のソースからビルドします。Linux は iconv、macOS は CoreText /
CoreFoundation / CoreGraphics、Windows は MSVC と Windows SDK を使用します。

```sh
cmake -S tests -B build_tests -DCMAKE_BUILD_TYPE=Release
cmake --build build_tests --config Release --parallel 2
ctest --test-dir build_tests -C Release --output-on-failure
```

Windows では Developer PowerShell で実行してください。通常の PowerShell からは
`./tests/enter_msvc.ps1` で C++ ツールを設定し、構成時に `-G Ninja` を指定できます。
Visual Studio ジェネレーターでは `--config Release` と `-C Release` が必要です。
単一構成ジェネレーターでは省略できます。
日本語版MSVCでもNinjaがヘッダ変更を正しく検出できるよう、構成時に
実際の `/showIncludes` 接頭辞を取得します。英語リソースの追加インストールは不要です。

## 検証範囲

| CTest 名 | 検証内容 |
| --- | --- |
| `editor_core` | 既存 EditorCore 回帰スイート。編集、Undo/Redo、検索置換、改行、矩形選択、プレビュー、ランダム編集など |
| `core` | 固定シード2,000操作の PieceTable と独立した文字列モデルの照合、CR/LF/CRLFの行位置、SIMD境界の前方・後方検索、UTF変換 |
| `command_palette` | 英日検索・略語・一致位置、MRU、有効コマンド、行番号と異常入力1万件、複数カーソル編集のUndo/Redo、1GiB超の実ファイルmmapを保持した検索速度と文書非変更 |
| `syntax_emmet` | 65カテゴリ（既定の構文を含む）・366拡張子の固定マッピング、色範囲、複数行コメント、HTML/JSX/XML/CSSの展開とタブストップ |
| `encodings` | UTF-8、BOM付きUTF-8、UTF-16LE/BE、Shift_JIS、EUC-JP、ISO-2022-JP、GB18030（4バイト文字を含む）の判定・読込・保存・再読込とバイト一致、欠損を伴う保存の拒否 |
| `rendering` | 33種類のPele図表、8種類の数式、Markdown統合、未対応・過大入力の拒否 |
| `rendered_xml` | 33個のSVGと8個のMathMLをPython標準XMLパーサーで解析し、座標属性のNaN/inf混入を検出 |
| `source_encoding` | Windows用 `Source.cpp` のUTF-16LE BOMとデコード可能性を検証 |

CTest fixtureにより、`ctest -R rendered_xml` でも生成側の `rendering` が先に実行されます。
`rendered/` はビルド先に生成され、CIのテスト結果とともにartifactに保存されます。
図表の入力は `fixtures/diagrams/` にあり、変更時にC++の再コンパイルは不要です。
EditorCoreのファイル操作は実行ごとに作成する専用一時ディレクトリ内で行います。
テスト終了時に削除し、利用者の実際の設定・履歴を使用しません。

## SIMD 経路の照合

同じ固定入力と独立した期待結果を通常・scalar・AVX2構成で使用します。

```sh
cmake -S tests -B build_tests_scalar -DCMAKE_BUILD_TYPE=Release -DMIU_TEST_SCALAR=ON
cmake --build build_tests_scalar --config Release --parallel 2
ctest --test-dir build_tests_scalar -C Release --output-on-failure
```

AVX2対応のx86ホストでは `-DMIU_TEST_AVX2=ON` を指定します。
ARM64の通常構成はNEONを使用します。`MIU_TEST_SCALAR` は共通ヘッダのSIMD経路を
無効化する検証用オプションで、アプリの通常ビルドには影響しません。
ARM64クロスコンパイルはコンパイル検証のみです。x64ホスト上でARM64バイナリの
実行成功を主張するものではありません。

## CI

コマンドパレットは Windows / Android の `Ctrl+Shift+P`、macOS / iPadOS の
`Cmd+Shift+P` で開きます。モバイルにはキーボードツールバーの起動ボタンもあります。
上下キーで選択し、Enterまたはクリック/タップで実行、Escまたは領域外クリックで閉じます。
`:240` または `240` は指定行へ移動します。`@` は将来のシンボル検索用に予約され、
現時点ではシンボル検索を実行しません。MRUはウィンドウ/Activityの存続中に保持します。

自動テストは共通モデルと編集結果を検証します。実OSのIME候補窓、変換確定/取消の
イベント順、タッチ、画面回転、フォーカス復帰は、各OSの実画面で別途確認する対象です。
新規コマンド名は英語・日本語を収録し、既存機能名には利用可能なOS別翻訳を使用します。
Androidのパレット文言は既存の全対応言語に収録しています。

Android CIではAPI 35のエミュレーターで `CommandPaletteTest` も実行します。
実画面の確認結果、CIの証拠、未確認項目は [コマンドパレット検証記録](COMMAND_PALETTE_VALIDATION.md) に記載しています。
実際のEditText/InputConnectionとJNIを通して、変換中のEnter/Esc、検索による文書の
不変性、ショートカットの分離、行移動、行結合、空白除去、Undo/Redo、MRU、繰り返し開閉を
検証します。これはIMEの変換中状態を自動生成する試験であり、各ベンダーのIME候補窓を
人が操作する試験とは別です。端末接続時には `Android/` で以下を実行できます。

```sh
./gradlew connectedDebugAndroidTest
```

`.github/workflows/cross-platform-ci.yml` はPR、main/masterへのpush、手動実行に対応し、
以下を検証します。

- MSVC x64の通常/scalar/AVX2、AppleClang ARM64の通常/scalar、GCCの通常/scalar/AVX2、Clang
- MSVC ARM64の共通テスト一式のクロスコンパイル
- Windows実アプリ (`miu.vcxproj`) のReleaseビルドと `Source.cpp` の文字コード
- macOS/iOS実アプリの署名なしビルドと翻訳リソースの `plutil -lint`

既存 `android-ci.yml` のAPK/AAB・単体テスト・Release lint・AABプリフライト検証も維持し、
共通テストと新CIの変更時にも実行します。Appleの配信ワークフローは既存の手動実行を維持し、
新しい検証ワークフローはシークレットやストア配信権限を必要としません。
Windowsはアプリ本体を直接ビルドします。特定バージョンのUAP SDKを要求する
ストア用パッケージ (`package.wapproj`) の生成は、この検証には含みません。

巨大なヘッダを使用するため、初回コンパイルはテスト実行自体より時間がかかります。
テスト用ターゲットは `/W4` または `-Wall -Wextra` とサイズ/軽量最適化でビルドします。
アプリ本体のRelease最適化設定は変更しません。GUI、IME候補窓、端末上の操作感や
性能予算は、この共通ユニットテストの検証範囲には含みません。


## 自動ファジング回帰スイート (`libFuzzer` + `ASan` + `UBSan`)

`tests/fuzz/` には `Clang libFuzzer` + `AddressSanitizer` + `UndefinedBehaviorSanitizer` を用いた 4 系統のファジングハーネス（`fuzz_core_piecetable`, `fuzz_regex_safety`, `fuzz_syntax_emmet`, `fuzz_preview_pele_math`）と初期シードコーパス（`tests/fuzz/corpus/`）、およびスタンドアロン回帰ランナー（`fuzz_corpus_runner.cpp`）が配置されています。ビルド・実行手順やクラッシュ再現方法の詳細は `tests/fuzz/README.md` を参照してください。CI では `.github/workflows/fuzz-sanitizers.yml` によって自動実行されます。
