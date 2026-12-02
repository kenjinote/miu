#include "miu_test_harness.h"
#include "MiuCore.h"
#include <random>

static std::vector<size_t> referenceLines(const std::string& s) {
    std::vector<size_t> result{0};
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r') {
            if (i + 1 < s.size() && s[i + 1] == '\n') ++i;
            result.push_back(i + 1);
        } else if (s[i] == '\n') result.push_back(i + 1);
    }
    return result;
}

int main() {
    std::mt19937 rng(163);
    MiuCore::PieceTable table;
    table.initEmpty();
    std::string reference;
    const std::string chunks[] = {"a", "東京", "😀", "\r", "\n", "\r\n", "needle", std::string(67, 'x')};
    for (int step = 0; step < 2000; ++step) {
        size_t pos = rng() % (reference.size() + 1);
        if (rng() % 3 != 0) {
            const auto& chunk = chunks[rng() % 8];
            table.insert(pos, chunk);
            reference.insert(pos, chunk);
        } else {
            size_t count = std::min<size_t>(rng() % 80, reference.size() - pos);
            table.erase(pos, count);
            reference.erase(pos, count);
        }
        CHECK(table.length() == reference.size(), "PieceTable length matches reference after edit");
        CHECK(table.getRange(0, table.length()) == reference, "PieceTable bytes match independent string model");
        std::vector<size_t> actual;
        MiuCore::scanPieceTableLineStartsSIMD(table, actual);
        CHECK(actual == referenceLines(reference), "SIMD/scalar line scan agrees with reference across piece boundaries");
    }
    // Alignment, SIMD block edges, embedded NUL and tail lengths.
    for (size_t offset = 0; offset < 65; ++offset) {
        for (size_t length = 0; length < 132; ++length) {
            std::string storage(offset, '!');
            storage += std::string(length, 'x') + "東京needle";
            std::string_view view(storage.data() + offset, storage.size() - offset);
            for (std::string_view query : {"needle", "東京", "absent", "xx"}) {
                CHECK(MiuCore::findSubstringFast(view, 0, query, true, true, false) == view.find(query),
                      "forward SIMD search agrees with string_view::find");
                CHECK(MiuCore::findSubstringFast(view, 0, query, false, true, false) == view.rfind(query),
                      "backward SIMD search agrees with string_view::rfind");
            }
            CHECK(MiuCore::IsValidUtf8(view.data(), view.size()), "valid CJK after every SIMD boundary");
            storage.back() = '\0';
            CHECK(!MiuCore::IsValidUtf8(storage.data() + offset, storage.size() - offset),
                  "embedded NUL rejected even in SIMD tail");
        }
    }
    for (const std::string bad : {std::string("\xc0\xaf"), std::string("\xed\xa0\x80"),
                                  std::string("\xf4\x90\x80\x80"), std::string("\xe3\x81")}) {
        CHECK(!MiuCore::IsValidUtf8(bad.data(), bad.size()), "invalid UTF-8 rejected");
        auto repaired = MiuCore::SanitizeUtf8(bad);
        CHECK(MiuCore::IsValidUtf8(repaired.data(), repaired.size()), "sanitized UTF-8 is valid");
    }
    CHECK(MiuCore::NormalizeLineEndings("a\rb\r\nc\n", "\n") == "a\nb\nc\n", "mixed newlines normalize once");
    for (bool big : {false, true}) {
        const std::string text = "A東京😀𠮷\r\n";
        auto bytes = MiuCore::Utf8ToUtf16Bytes(text, big, false);
        CHECK(MiuCore::Utf16ToUtf8(bytes.data(), bytes.size(), big) == text, "UTF-16 surrogate round trip");
    }
    return miu_test::finish();
}
