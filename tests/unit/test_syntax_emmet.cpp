#include "miu_test_harness.h"
#include "MiuSyntax.h"
#include "MiuEmmet.h"
#include <cmath>
#include <set>

int main() {
    struct Case { const char* extension; const char* language; };
    const Case cases[] = {
#include "syntax_cases.inc"
    };
    std::set<std::string> languages;
    for (const auto& test : cases) {
        SyntaxDef syntax;
        loadSyntaxDefForExtension(test.extension, false, syntax);
        CHECK(syntax.active && syntax.lang == test.language, std::string(test.extension) + " language mapping");
        languages.insert(syntax.lang);
        const std::string sample = "int value = 42; \"東京😀\" /* comment */ # heading\n";
        for (bool dark : {false, true}) {
            std::vector<SyntaxColor> colors;
            scanSyntaxHighlighting(sample, syntax, 0, colors, dark);
            CHECK(colors.size() == sample.size(), std::string(test.extension) + " color byte coverage");
            for (const auto& color : colors) {
                CHECK(std::isfinite(color.r) && std::isfinite(color.g) && std::isfinite(color.b) &&
                      color.r >= 0 && color.r <= 1 && color.g >= 0 && color.g <= 1 &&
                      color.b >= 0 && color.b <= 1 && color.a >= 0 && color.a <= 1,
                      std::string(test.extension) + " finite normalized colors");
            }
        }
        if (!syntax.commentBlockStart.empty() && syntax.commentBlockStart != syntax.commentBlockEnd) {
            int state = scanBlockCommentState(syntax.commentBlockStart + " comment", syntax);
            CHECK(state != 0, std::string(test.extension) + " multiline comment opens");
            CHECK(scanBlockCommentState("continued " + syntax.commentBlockEnd, syntax, state) == 0,
                  std::string(test.extension) + " multiline comment closes");
        }
    }
    CHECK(languages.size() == 65, "all 65 language categories have explicit fixtures");
    SyntaxDef cpp;
    loadSyntaxDefForExtension("cpp", false, cpp);
    std::vector<SyntaxColor> colors;
    scanSyntaxHighlighting("int x; // hi", cpp, 0, colors);
    CHECK((colors[0] == SyntaxColor{0, 0, 1, 1}), "C++ keyword is blue");
    CHECK((colors[10] == SyntaxColor{0, .5f, 0, 1}), "C++ comment is green");
    for (const auto& mode : {std::string("html"), std::string("jsx"), std::string("xml")}) {
        auto result = Emmet::expandAbbreviation("ul>li.item$*2>a", "    ", "\n", "", mode, true);
        CHECK(result.success && result.text.find("item1") != std::string::npos &&
              result.text.find("item2") != std::string::npos, mode + " nested repeated expansion");
        CHECK(!result.tabstops.empty(), mode + " provides tabstops");
        for (const auto& stop : result.tabstops) {
            CHECK(stop.startOffset <= stop.endOffset && stop.endOffset <= result.text.size(),
                  mode + " tabstop stays inside expansion");
        }
    }
    auto italic = Emmet::expandAbbreviation("i", "    ", "\n", "", "html", true);
    CHECK(italic.text == "<i></i>" && italic.cursorOffset == 3, "exact expansion and initial caret");
    auto css = Emmet::expandAbbreviation("m10", "    ", "\n", "", "css", true);
    CHECK(css.success && css.text.find("margin: 10px;") != std::string::npos, "CSS units expand correctly");
    return miu_test::finish();
}
