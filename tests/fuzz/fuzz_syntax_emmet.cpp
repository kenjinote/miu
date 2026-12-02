#include "fuzz_common.h"
#include "MiuSyntax.h"
#include "MiuEmmet.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace {

[[noreturn]] void failSyntaxEmmet(const char* msg) {
    std::fprintf(stderr, "[fuzz_syntax_emmet] INVARIANT FAILURE: %s\n", msg);
    std::abort();
}

const std::vector<SyntaxDef>& allLanguageSyntaxDefs() {
    static const std::vector<SyntaxDef> defs = [] {
        static const char* const kCanonicalExts[] = {
            "txt", "c", "cpp", "cs", "java", "kt", "swift", "m", "go", "rs",
            "zig", "d", "nim", "v", "odin", "py", "rb", "php", "pl", "lua",
            "r", "jl", "tcl", "js", "ts", "jsx", "tsx", "html", "css", "scss",
            "vue", "svelte", "graphql", "wasm", "wat", "proto", "prisma", "sol",
            "sh", "ps1", "bat", "cmd", "awk", "vim", "nix", "cmake", "makefile",
            "dockerfile", "json", "yaml", "toml", "ini", "xml", "csv", "sql",
            "md", "mermaid", "tex", "diff", "log", "asm", "lisp", "hs", "ml",
            "fs", "ex", "erl", "clj", "groovy", "dart", "scala", "pas", "ada",
            "f90", "cob", "pro", "vhd", "sv", "hlsl", "glsl", "wgsl", "metal",
            "tf", "rego"
        };
        std::vector<SyntaxDef> out;
        out.reserve(std::size(kCanonicalExts));
        for (const char* ext : kCanonicalExts) {
            SyntaxDef def;
            loadSyntaxDefForExtension(ext, false, def);
            out.push_back(std::move(def));
        }
        return out;
    }();
    return defs;
}

void verifyColors(const std::string& line, const std::vector<SyntaxColor>& colors) {
    if (colors.size() != line.size()) {
        failSyntaxEmmet("scanSyntaxHighlighting output size != line byte size");
    }
    for (const auto& c : colors) {
        if (!std::isfinite(c.r) || !std::isfinite(c.g) || !std::isfinite(c.b) || !std::isfinite(c.a) ||
            c.r < 0.0f || c.r > 1.0f || c.g < 0.0f || c.g > 1.0f ||
            c.b < 0.0f || c.b > 1.0f || c.a < 0.0f || c.a > 1.0f) {
            failSyntaxEmmet("SyntaxColor channel out of normalized [0, 1] finite bounds");
        }
    }
}

void verifyEmmetResult(const Emmet::ExpandResult& res, size_t lineSize) {
    // Verify Emmet output-size guard prevents OOM expansion bombs.
    if (res.expanded.size() > 1024 * 1024 || res.text.size() > 1024 * 1024) {
        failSyntaxEmmet("Emmet expansion exceeded 1 MiB output safety bound");
    }
    if (!res.matched) return;

    if (res.abbrStartCol > lineSize || res.abbrLen > lineSize - res.abbrStartCol) {
        failSyntaxEmmet("Emmet abbreviation range exceeded input line bounds");
    }
    for (const auto& ts : res.tabstops) {
        if (ts.startOffset > ts.endOffset || ts.endOffset > res.expanded.size()) {
            failSyntaxEmmet("Emmet tabstop offset out of expanded text bounds");
        }
    }
    if (res.success && res.cursorOffset > res.text.size()) {
        failSyntaxEmmet("Emmet cursorOffset exceeded expanded text size");
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size == 0 || size > 32768) return 0;

    FuzzedDataProvider fdp(data, size);

    // 1. Fuzz arbitrary extension lookup
    {
        const std::string fuzzExt = fdp.ConsumeRandomLengthString(48);
        SyntaxDef dynamicDef;
        loadSyntaxDefForExtension(fuzzExt, fdp.ConsumeBool(), dynamicDef);
    }

    // 2. Fuzz multi-line block comment scanner + syntax highlighter across all 65 language modes
    const auto& defs = allLanguageSyntaxDefs();
    const size_t langIdx = fdp.ConsumeIntegralInRange<size_t>(0, defs.size() - 1);
    const SyntaxDef& primarySyntax = defs[langIdx];
    const bool isDark = fdp.ConsumeBool();
    int blockState = fdp.ConsumeIntegralInRange<int>(0, 3);

    const std::string payload = fdp.ConsumeBytesAsString(std::min<size_t>(fdp.remaining_bytes(), 8192));
    std::vector<SyntaxColor> colors;

    size_t pos = 0;
    int lineCount = 0;
    while (pos <= payload.size() && lineCount < 64) {
        size_t eol = payload.find('\n', pos);
        std::string line = (eol == std::string::npos)
            ? payload.substr(pos)
            : payload.substr(pos, eol - pos + 1);

        scanSyntaxHighlighting(line, primarySyntax, blockState, colors, isDark);
        verifyColors(line, colors);
        blockState = scanBlockCommentState(line, primarySyntax, blockState);

        if (eol == std::string::npos) break;
        pos = eol + 1;
        ++lineCount;
    }

    // Also sweep a second language mode (e.g. Markdown/Mermaid/Lisp/Rust/Batch/COBOL) on the first chunk
    if (!payload.empty()) {
        const std::string sampleChunk = payload.substr(0, std::min<size_t>(payload.size(), 1024));
        const size_t altIdx = (langIdx * 17 + 13) % defs.size();
        scanSyntaxHighlighting(sampleChunk, defs[altIdx], 0, colors, !isDark);
        verifyColors(sampleChunk, colors);
    }

    // 3. Fuzz Emmet abbreviation parser & expander (HTML, JSX, XML, CSS, CssInline, Auto, CodeStrict)
    {
        static const Emmet::Mode kModes[] = {
            Emmet::Mode::Auto,
            Emmet::Mode::Html,
            Emmet::Mode::Jsx,
            Emmet::Mode::Xml,
            Emmet::Mode::Css,
            Emmet::Mode::CssInline,
            Emmet::Mode::CodeStrict
        };
        static const char* const kModeNames[] = { "html", "jsx", "xml", "css", "xsl" };

        const std::string abbrInput = payload.substr(0, std::min<size_t>(payload.size(), 1024));
        const Emmet::Mode mode = fdp.PickValueInArray(kModes);
        const bool inCssBlock = fdp.ConsumeBool();
        const std::string nl = fdp.ConsumeBool() ? "\r\n" : "\n";
        const size_t cursorCol = abbrInput.empty()
            ? 0
            : fdp.ConsumeIntegralInRange<size_t>(0, abbrInput.size());

        const Emmet::ExpandResult r1 = Emmet::expandOnLine(
            abbrInput, cursorCol, mode, inCssBlock, nl);
        verifyEmmetResult(r1, abbrInput.size());

        const char* modeStr = fdp.PickValueInArray(kModeNames);
        const Emmet::ExpandResult r2 = Emmet::expandAbbreviation(
            abbrInput.substr(0, std::min<size_t>(abbrInput.size(), 512)),
            "    ", nl, "  ", modeStr, true);
        verifyEmmetResult(r2, 2 + std::min<size_t>(abbrInput.size(), 512));
    }

    return 0;
}
