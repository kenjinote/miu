#include "miu_test_harness.h"
#include "editor_test_support.h"
#include <fstream>
#include <iterator>

int main() {
    struct Case { const char* name; const char* hex; const char* expected; MiuEncoding type; };
    const Case cases[] = {
#include "encoding_cases.inc"
    };
    for (const auto& test : cases) {
        std::string bytes;
        for (size_t i = 0; i < std::strlen(test.hex); i += 2)
            bytes.push_back(static_cast<char>(std::stoul(std::string(test.hex + i, 2), nullptr, 16)));
        auto path = miu_test::tempRoot() / (std::string(test.name) + ".txt");
        { std::ofstream out(path, std::ios::binary); out.write(bytes.data(), bytes.size()); }
        TestEditor editor;
        editor.initGraphics();
        CHECK(editor.openFileFromPath(miu_test::utf8Path(path)), std::string(test.name) + " opens");
        CHECK(editor.currentEncoding == test.type, std::string(test.name) + " detects encoding family");
        CHECK(editor.pt.getRange(0, editor.pt.length()) == test.expected,
              std::string(test.name) + " decodes exact Unicode text (code page " + std::to_string(editor.currentCodePage) + ")");
        editor.insertAtCursors("A");
        editor.performUndo();
        auto saved = miu_test::tempRoot() / (std::string(test.name) + "-saved.txt");
        CHECK(editor.saveFile(UTF8ToW(miu_test::utf8Path(saved))), std::string(test.name) + " saves losslessly");
        CHECK(editor.openFileFromPath(miu_test::utf8Path(saved)), std::string(test.name) + " reopens");
        CHECK(editor.pt.getRange(0, editor.pt.length()) == test.expected, std::string(test.name) + " round trip preserves Unicode");
        std::ifstream in(saved, std::ios::binary);
        std::string savedBytes((std::istreambuf_iterator<char>(in)), {});
        CHECK(savedBytes == bytes, std::string(test.name) + " preserves encoded bytes and BOM");
        in.close();
        if (std::string(test.name) == "iso2022jp" || std::string(test.name) == "sjis") {
            editor.insertAtCursors("😀");
            CHECK(!editor.saveFile(UTF8ToW(miu_test::utf8Path(saved))),
                  std::string(test.name) + " rejects unrepresentable characters");
            std::ifstream unchanged(saved, std::ios::binary);
            std::string after((std::istreambuf_iterator<char>(unchanged)), {});
            CHECK(after == bytes, std::string(test.name) + " failed lossy save leaves original intact");
        }
    }
    const std::string text = "東京😀𠮷";
    CHECK(WToUTF8(UTF8ToW(text)) == text, "native wchar_t conversion preserves supplementary characters");
    return miu_test::finish();
}
