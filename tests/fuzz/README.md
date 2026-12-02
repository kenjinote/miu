# `miu` Fuzzing & Sanitizer Regression Suite (`libFuzzer` + `ASan` + `UBSan`)

`tests/fuzz/` は、`miu` の C++20 自前実装エンジン群に対して **メモリ破壊（ASan）・未定義動作（UBSan）・スタックオーバーフロー・無限ループ／ReDoS・OOM・XSS（未エスケープ `<script>` や `on*=` 属性混入）** が発生しないことを継続的に検証する自動ファジング基盤です。

## ファジング対象ハーネス（4 系統）

| ターゲット名 | 対象モジュール | 主な検証不変条件・オラクル |
| :--- | :--- | :--- |
| `fuzz_core_piecetable` | `include/MiuCore.h`, `compact_enc_det`, `EditorCore.cpp` | UTF-8 SIMD/スカラー判定一致、`SanitizeUtf8` べき等性、奇数長/サロゲート混在 `Utf16ToUtf8` 往復、`CompactEncDet`、`PieceTable` と `std::string` 参照モデルの完全一致、マルチカーソル編集＋全履歴 Undo/Redo 往復一致 |
| `fuzz_regex_safety` | `include/MiuCore.h` (`isSafeUserRegex`, `preprocessRegexEx`, `formatRegexReplacement`) | 任意パターン・置換テンプレートの安全解析、`isSafeUserRegex` 通過パターンの `std::regex` 実行時間が 1 入力あたり `100ms` を超えないこと（ReDoS 防御） |
| `fuzz_syntax_emmet` | `include/MiuSyntax.h`, `include/MiuEmmet.h` | 全 65 言語カテゴリの複数行ブロックコメント・シンタックス色範囲（バイト長一致・正規化 `[0, 1]` 有限値）、Emmet 展開の出力上限（1 MiB OOM 防御）および Tabstop 境界整合性 |
| `fuzz_preview_pele_math` | `include/MiuPreview.h`, `include/Pele.h`, `include/pele/math_engine.h`, `include/pele/diagrams/*.h` | 全 33 種 Mermaid 図表・深層ネスト LaTeX 数式・Markdown レンダラの有限寸法保証、および HTML5 セキュリティオラクル（生 `<script>` / 危険タグ / `on*=` イベント属性 / `javascript:` URI / SVG 座標 `NaN`/`Inf` の完全排除） |

あわせて既存の `include/compact_enc_det/compact_enc_det_fuzz_test.cc` も `ced_upstream_fuzz_test` として `ASan + UBSan` 下でビルド・実行され、`ctest` から一括検証されます。

## 1. `Clang libFuzzer + ASan + UBSan` でのビルドとファジング実行（Linux / WSL2）

```bash
cmake -S tests/fuzz -B build_fuzz \
  -DCMAKE_CXX_COMPILER=clang++ \
  -DMIU_ENABLE_LIBFUZZER=ON \
  -DMIU_ENABLE_SANITIZERS=ON
cmake --build build_fuzz --parallel

# 全回帰コーパスを高速一括実行（PR ゲート相当）
ctest --test-dir build_fuzz --output-on-failure

# 新規探索ファジングの実行例（各ハーネス 10 万イテレーション）
./build_fuzz/fuzz_core_piecetable -runs=100000 -timeout=2 -rss_limit_mb=512 tests/fuzz/corpus/core_piecetable
./build_fuzz/fuzz_regex_safety -runs=100000 -timeout=2 -rss_limit_mb=512 tests/fuzz/corpus/regex_safety
./build_fuzz/fuzz_syntax_emmet -runs=100000 -timeout=2 -rss_limit_mb=512 tests/fuzz/corpus/syntax_emmet
./build_fuzz/fuzz_preview_pele_math -runs=100000 -timeout=2 -rss_limit_mb=512 tests/fuzz/corpus/preview_pele_math
```

## 2. クラッシュ再現ファイルの 1 コマンドデバッグ

CI アーティファクトまたはローカル探索で `crash-*` / `timeout-*` / `oom-*` ファイルが出力された場合、引数にそのファイルパスを 1 つ渡すだけで即座に再現できます：

```bash
UBSAN_OPTIONS=print_stacktrace=1 ASAN_OPTIONS=halt_on_error=1:symbolize=1 \
  ./build_fuzz/fuzz_preview_pele_math ./crash-xxxxxxxxxxxxxxxx
```

## 3. スタンドアロン回帰ランナー（`libFuzzer` 非対応環境向け）

`-DMIU_ENABLE_LIBFUZZER=OFF` を指定すると、`fuzz_corpus_runner.cpp` の `main()` をリンクしてディレクトリ内の全コーパスファイルを走査実行します（GCC / AppleClang / MSVC でもビルド・実行可能）：

```bash
cmake -S tests/fuzz -B build_fuzz_standalone -DMIU_ENABLE_LIBFUZZER=OFF
cmake --build build_fuzz_standalone --parallel
ctest --test-dir build_fuzz_standalone --output-on-failure
```

