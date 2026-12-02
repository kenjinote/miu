#include "miu_test_harness.h"
#include "MiuPreview.h"
#include <filesystem>
#include <fstream>
#include <cmath>
#include <set>

int main() {
    const char* cases[] = {
        "flowchart",
        "swimlane",
        "usecase",
        "agentflow",
        "block",
        "c4",
        "state",
        "class",
        "er",
        "sequence",
        "venn",
        "xychart",
        "wardley",
        "railroad",
        "gantt",
        "architecture",
        "requirement",
        "radar",
        "treemap",
        "cynefin",
        "treeView",
        "eventmodeling",
        "sankey",
        "gitGraph",
        "quadrantChart",
        "info",
        "pie",
        "packet",
        "mindmap",
        "kanban",
        "ishikawa",
        "timeline",
        "journey",
    };
    std::filesystem::create_directories("rendered");
    std::set<std::string> types;
    for (const char* type : cases) {
        types.insert(type);
        std::ifstream fixture(std::string(MIU_FIXTURE_DIR) + "/diagrams/" + type + ".mmd");
        CHECK(bool(fixture), std::string(type) + " fixture exists");
        const std::string source((std::istreambuf_iterator<char>(fixture)), {});
        {
            Pele::RenderOptions options;
            auto result = Pele::render(source, options);
            CHECK(result.ok, std::string(type) + ": " + result.error);
            CHECK(result.type == type, std::string(type) + " correct parser dispatch");
            CHECK(std::isfinite(result.width) && result.width > 0 &&
                  std::isfinite(result.height) && result.height > 0,
                  std::string(type) + " positive finite dimensions");
            std::ofstream out(std::string("rendered/") + type + ".svg");
            out << result.svg;
        }
    }
    CHECK(types.size() == 33, "33 distinct diagram renderers covered");
    const char* math[] = {
        R"(E=mc^2)", R"(\frac{-b\pm\sqrt{b^2-4ac}}{2a})",
        R"(\sum_{i=1}^{n}i)", R"(\int_0^1 x^2\,dx)",
        R"(\begin{pmatrix}a&b\\c&d\end{pmatrix})",
        R"(\left(\frac{1}{x}\right))", R"(\alpha+\beta\leq\gamma)",
        R"(\text{A & B < C})"
    };
    for (size_t i = 0; i < std::size(math); ++i) {
        auto box = Pele::detail::typesetLatexMath(math[i], 16, true);
        CHECK(std::isfinite(box.width) && box.width > 0 && std::isfinite(box.height) && box.height > 0,
              "math dimensions finite and positive");
        CHECK(box.html.find("<math") != std::string::npos, "math produces MathML");
        std::ofstream("rendered/math-" + std::to_string(i) + ".xml") << box.html;
    }
    auto fraction = Pele::latexToMathML(R"(\frac{a}{b})");
    CHECK(fraction.find("<mfrac>") != std::string::npos, "fraction has structural MathML");
    auto preview = MiuPreview::renderPreview("# Title\n\n- [ ] Task\n\n$E=mc^2$\n\n```mermaid\nflowchart TD\n A-->B\n```", "md", false);
    CHECK(preview.bodyHtml.find("<svg") != std::string::npos && preview.bodyHtml.find("<math") != std::string::npos,
          "Markdown integrates native diagram and math rendering");
    CHECK(!Pele::render("not a diagram").ok, "unknown diagram fails cleanly");
    CHECK(!Pele::render(std::string(50001, 'a')).ok, "oversized diagram is rejected");
    return miu_test::finish();
}
