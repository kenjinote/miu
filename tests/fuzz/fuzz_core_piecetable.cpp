#include "fuzz_common.h"
#include "MiuCore.h"
#include "EditorCore.h"
#include "compact_enc_det/compact_enc_det.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace {

[[noreturn]] void failInvariant(const char* msg) {
    std::fprintf(stderr, "[fuzz_core_piecetable] INVARIANT FAILURE: %s\n", msg);
    std::abort();
}

// Independent scalar reference validator for UTF-8 + ISO-2022 escape rejection (matching MiuCore::IsValidUtf8).
bool scalarIsValidUtf8Oracle(const char* buf, size_t len) noexcept {
    if (!buf || len == 0) return true;
    size_t i = 0;
    while (i < len) {
        unsigned char c = static_cast<unsigned char>(buf[i]);
        if (c == 0x00) return false;
        if (c == 0x1B && i + 2 < len) {
            unsigned char b1 = static_cast<unsigned char>(buf[i + 1]);
            unsigned char b2 = static_cast<unsigned char>(buf[i + 2]);
            if (b1 == '$' && (b2 == '@' || b2 == 'B' || b2 == '(')) return false;
            if (b1 == '(' && (b2 == 'B' || b2 == 'J' || b2 == 'I')) return false;
        }
        if (c <= 0x7F) {
            i += 1;
        } else if (c >= 0xC2 && c <= 0xDF) {
            if (i + 1 >= len) return false;
            if ((static_cast<unsigned char>(buf[i + 1]) & 0xC0u) != 0x80u) return false;
            i += 2;
        } else if (c >= 0xE0 && c <= 0xEF) {
            if (i + 2 >= len) return false;
            unsigned char b1 = static_cast<unsigned char>(buf[i + 1]);
            unsigned char b2 = static_cast<unsigned char>(buf[i + 2]);
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u) return false;
            if (c == 0xE0 && b1 < 0xA0) return false;
            if (c == 0xED && b1 >= 0xA0) return false;
            i += 3;
        } else if (c >= 0xF0 && c <= 0xF4) {
            if (i + 3 >= len) return false;
            unsigned char b1 = static_cast<unsigned char>(buf[i + 1]);
            unsigned char b2 = static_cast<unsigned char>(buf[i + 2]);
            unsigned char b3 = static_cast<unsigned char>(buf[i + 3]);
            if ((b1 & 0xC0u) != 0x80u || (b2 & 0xC0u) != 0x80u || (b3 & 0xC0u) != 0x80u) return false;
            if (c == 0xF0 && b1 < 0x90) return false;
            if (c == 0xF4 && b1 >= 0x90) return false;
            i += 4;
        } else {
            return false;
        }
    }
    return true;
}

std::vector<size_t> scalarReferenceLineStarts(std::string_view s) {
    std::vector<size_t> out{0};
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r') {
            if (i + 1 < s.size() && s[i + 1] == '\n') ++i;
            out.push_back(i + 1);
        } else if (s[i] == '\n') {
            out.push_back(i + 1);
        }
    }
    return out;
}

const std::string& isolatedSupportDir() {
    static const std::string dir = [] {
        std::error_code ec;
        auto p = std::filesystem::temp_directory_path(ec) / "miu_fuzz_app_support";
        std::filesystem::create_directories(p, ec);
        auto u8 = p.u8string();
        return std::string(reinterpret_cast<const char*>(u8.data()), u8.size());
    }();
    return dir;
}

size_t snapValidBoundary(const std::string& doc, size_t pos) {
    if (pos >= doc.size()) return doc.size();
    while (pos > 0 && (static_cast<unsigned char>(doc[pos]) & 0xC0u) == 0x80u) {
        --pos;
    }
    if (pos > 0 && pos < doc.size() && doc[pos - 1] == '\r' && doc[pos] == '\n') {
        --pos;
    }
    return pos;
}

bool isStrictUtf8NoNul(std::string_view s) {
    for (size_t i = 0; i < s.size(); ) {
        unsigned char b0 = static_cast<unsigned char>(s[i]);
        if (b0 == 0x00) return false;
        size_t step = MiuCore::utf8CharLenAt(s, i);
        if (step == 0 || (step == 1 && b0 >= 0x80u)) return false;
        i += step;
    }
    return true;
}

void verifyEditorState(Editor& ed, const char* opCtx = "init") {
    std::vector<size_t> expectedLines;
    size_t expectedMaxBytes = 0;
    int expectedMaxIdx = -1;
    MiuCore::scanPieceTableLineStartsSIMD(ed.pt, expectedLines, expectedMaxBytes, expectedMaxIdx);
    if (ed.lineStarts != expectedLines) {
        std::fprintf(stderr, "[ctx=%s] lineStarts mismatch\n", opCtx);
        failInvariant("Editor::lineStarts diverged from scanPieceTableLineStartsSIMD");
    }
    if (ed.cursors.empty()) {
        failInvariant("Editor::cursors became empty");
    }
    const size_t docLen = ed.pt.length();
    const std::string doc = ed.pt.getRange(0, docLen);
    if (!isStrictUtf8NoNul(doc)) {
        failInvariant("Editor document violated UTF-8 invariant");
    }
    for (const auto& c : ed.cursors) {
        if (c.head > docLen || c.anchor > docLen) {
            failInvariant("Cursor out of document bounds");
        }
        if (!MiuCore::isUtf8CharBoundary(doc, c.head) || !MiuCore::isUtf8CharBoundary(doc, c.anchor)) {
            failInvariant("Cursor landed inside multibyte UTF-8 sequence");
        }
        if ((c.head > 0 && c.head < docLen && doc[c.head - 1] == '\r' && doc[c.head] == '\n') ||
            (c.anchor > 0 && c.anchor < docLen && doc[c.anchor - 1] == '\r' && doc[c.anchor] == '\n')) {
            std::fprintf(stderr, "[ctx=%s] CRLF split: head=%zu anchor=%zu docLen=%zu\n",
                         opCtx, c.head, c.anchor, docLen);
            failInvariant("Cursor split CRLF pair");
        }
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size > 32768) return 0;

    // 1. Raw byte-stream encoding & sanitization checks (UTF-8 SIMD/scalar parity, UTF-16 odd lengths, CED)
    const char* rawPtr = reinterpret_cast<const char*>(data);
    const bool simdValid = MiuCore::IsValidUtf8(rawPtr, size);
    const bool scalarValid = scalarIsValidUtf8Oracle(rawPtr, size);
    if (simdValid != scalarValid) {
        failInvariant("MiuCore::IsValidUtf8 SIMD/scalar mismatch");
    }

    const std::string sanitized = MiuCore::SanitizeUtf8(rawPtr, size);
    // SanitizeUtf8 preserves ESC (0x1B) as valid ASCII, so strip 0x1B only when checking ISO-2022 heuristic.
    for (size_t i = 0; i < sanitized.size(); ) {
        size_t step = MiuCore::utf8CharLenAt(sanitized, i);
        unsigned char b0 = static_cast<unsigned char>(sanitized[i]);
        if (b0 == 0x00 || (step == 1 && b0 >= 0x80u)) {
            failInvariant("SanitizeUtf8 produced invalid UTF-8 byte sequence");
        }
        i += step;
    }
    if (MiuCore::SanitizeUtf8(sanitized) != sanitized) {
        failInvariant("SanitizeUtf8 is not idempotent");
    }

    (void)MiuCore::DetectBomlessUtf16(data, size);
    for (bool be : {false, true}) {
        std::string u8FromU16 = MiuCore::Utf16ToUtf8(rawPtr, size, be);
        for (size_t i = 0; i < u8FromU16.size(); ) {
            size_t step = MiuCore::utf8CharLenAt(u8FromU16, i);
            unsigned char b0 = static_cast<unsigned char>(u8FromU16[i]);
            if (b0 == 0x00 || (step == 1 && b0 >= 0x80u)) {
                failInvariant("Utf16ToUtf8 produced invalid UTF-8");
            }
            i += step;
        }
        if (sanitized.size() <= 2048) {
            std::string u16Bytes = MiuCore::Utf8ToUtf16Bytes(sanitized, be, true);
            if (MiuCore::Utf16ToUtf8(u16Bytes.data(), u16Bytes.size(), be) != sanitized) {
                failInvariant("Utf8ToUtf16Bytes -> Utf16ToUtf8 round-trip mismatch");
            }
        }
    }

    const std::string detectedNl = MiuCore::DetectLineEnding(rawPtr, size);
    const std::string normLf = MiuCore::NormalizeLineEndings(sanitized, "\n");
    if (normLf.find('\r') != std::string::npos) {
        failInvariant("NormalizeLineEndings to LF left stray CR");
    }
    (void)MiuCore::NormalizeLineEndings(sanitized, detectedNl);

    // Compact Encoding Detection (CED) on raw fuzzed bytes + window selector
    {
        size_t sampleLen = 0;
        const char* samplePtr = MiuCore::SelectCedSampleWindow(rawPtr, size, sampleLen);
        int consumed = 0;
        bool reliable = false;
        (void)CompactEncDet::DetectEncoding(
            samplePtr, static_cast<int>(sampleLen),
            nullptr, nullptr, nullptr,
            UNKNOWN_ENCODING, UNKNOWN_LANGUAGE,
            (size & 1u) ? CompactEncDet::WEB_CORPUS : CompactEncDet::QUERY_CORPUS,
            (size & 2u) != 0u,
            &consumed, &reliable);
    }

    // 2. Differential PieceTable + SIMD LineStarts + Substring Search fuzzing
    FuzzedDataProvider fdp(data, size);
    {
        MiuCore::PieceTable pt;
        const std::string initRaw = fdp.ConsumeRandomLengthString(256);
        const std::string initClean = MiuCore::SanitizeUtf8(initRaw);
        std::string model = initClean;
        pt.initFromFile(initClean.data(), initClean.size());

        const int ptOps = fdp.ConsumeIntegralInRange<int>(1, 32);
        for (int i = 0; i < ptOps && fdp.remaining_bytes() > 0; ++i) {
            const uint8_t act = fdp.ConsumeIntegralInRange<uint8_t>(0, 4);
            if (act <= 1) {
                const size_t pos = fdp.ConsumeIntegralInRange<size_t>(0, model.size());
                const std::string chunk = MiuCore::SanitizeUtf8(fdp.ConsumeRandomLengthString(64));
                pt.insert(pos, chunk);
                model.insert(pos, chunk);
            } else if (act == 2 && !model.empty()) {
                const size_t pos = fdp.ConsumeIntegralInRange<size_t>(0, model.size() - 1);
                const size_t len = fdp.ConsumeIntegralInRange<size_t>(1, std::min<size_t>(64, model.size() - pos));
                pt.erase(pos, len);
                model.erase(pos, len);
            } else if (act == 3 && !model.empty()) {
                const size_t pos = fdp.ConsumeIntegralInRange<size_t>(0, model.size() - 1);
                const size_t len = fdp.ConsumeIntegralInRange<size_t>(0, model.size() - pos);
                if (pt.getRange(pos, len) != model.substr(pos, len)) {
                    failInvariant("PieceTable::getRange mismatch");
                }
                if (pt.charAt(pos) != model[pos]) {
                    failInvariant("PieceTable::charAt mismatch");
                }
            } else {
                const std::string needle = MiuCore::SanitizeUtf8(fdp.ConsumeRandomLengthString(16));
                if (!needle.empty()) {
                    const bool fwd = fdp.ConsumeBool();
                    const bool mc = fdp.ConsumeBool();
                    const bool ww = fdp.ConsumeBool();
                    const size_t start = fdp.ConsumeIntegralInRange<size_t>(0, model.size());
                    const size_t hit = MiuCore::findSubstringFast(model, start, needle, fwd, mc, ww);
                    if (hit != std::string::npos && hit + needle.size() > model.size()) {
                        failInvariant("findSubstringFast out-of-range match");
                    }
                    if (mc && !ww && start == 0) {
                        const size_t expected = fwd ? model.find(needle) : model.rfind(needle);
                        if (hit != expected) {
                            failInvariant("findSubstringFast disagreed with std::string find/rfind");
                        }
                    }
                }
            }

            if (pt.length() != model.size()) {
                failInvariant("PieceTable::length mismatch");
            }
            std::vector<size_t> simdLines;
            MiuCore::scanPieceTableLineStartsSIMD(pt, simdLines);
            if (simdLines != scalarReferenceLineStarts(model)) {
                failInvariant("scanPieceTableLineStartsSIMD diverged from reference line starts");
            }
        }
        if (pt.getRange(0, pt.length()) != model) {
            failInvariant("Final PieceTable full content mismatch");
        }
    }

    // 3. Multi-cursor EditorCore operations + full Undo/Redo round-trip verification
    if (fdp.remaining_bytes() > 0) {
        Editor ed;
        ed.customAppSupportDir = isolatedSupportDir();
        ed.initGraphics();
        ed.loadSyntaxForExtension("cpp");
        ed.newlineStr = fdp.ConsumeBool() ? "\r\n" : "\n";

        const std::string baseText = MiuCore::SanitizeUtf8(fdp.ConsumeRandomLengthString(256));
        ed.pt.initEmpty();
        if (!baseText.empty()) {
            ed.pt.insert(0, baseText);
        }
        ed.undo.clear();
        ed.rebuildLineStarts();
        ed.cursors = { { 0, 0, 0.0f, 0.0f, false, false } };
        verifyEditorState(ed);

        const int edSteps = fdp.ConsumeIntegralInRange<int>(1, 20);
        for (int step = 0; step < edSteps && fdp.remaining_bytes() > 0; ++step) {
            const uint8_t op = fdp.ConsumeIntegralInRange<uint8_t>(0, 12);
            const std::string curDoc = ed.pt.getRange(0, ed.pt.length());

            switch (op) {
                case 0:
                case 1: {
                    std::string ins = MiuCore::SanitizeUtf8(fdp.ConsumeRandomLengthString(24));
                    ed.isOverwriteMode = fdp.ConsumeBool();
                    ed.insertAtCursors(ins);
                    break;
                }
                case 2: {
                    // Selection + empty/replacement insert (cut/delete path)
                    size_t a = snapValidBoundary(curDoc, fdp.ConsumeIntegralInRange<size_t>(0, curDoc.size()));
                    size_t b = snapValidBoundary(curDoc, fdp.ConsumeIntegralInRange<size_t>(0, curDoc.size()));
                    ed.cursors = { { b, a, 0.0f, 0.0f, false, false } };
                    ed.insertAtCursors("");
                    break;
                }
                case 3:
                    ed.backspaceAtCursors();
                    break;
                case 4:
                    ed.deleteForwardAtCursors();
                    break;
                case 5:
                    ed.deleteLine();
                    break;
                case 6:
                    if (ed.cursors.size() < 6) ed.addCursor(fdp.ConsumeBool());
                    break;
                case 7:
                    ed.indentLines(true);
                    break;
                case 8:
                    ed.unindentLines();
                    break;
                case 9:
                    if (ed.pt.length() < 4096) ed.duplicateLines(fdp.ConsumeBool());
                    break;
                case 10:
                    ed.moveLines(fdp.ConsumeBool());
                    break;
                case 11:
                    ed.toggleComment();
                    break;
                case 12:
                    ed.convertSelectedText(fdp.ConsumeBool());
                    break;
            }
            static const char* const kOpNames[] = {
                "insert0", "insert1", "select_erase", "backspace", "delete_fwd",
                "delete_line", "add_cursor", "indent", "unindent",
                "dup_line", "move_line", "toggle_comment", "convert_case"
            };
            verifyEditorState(ed, kOpNames[op]);
        }

        const std::string postEditDoc = ed.pt.getRange(0, ed.pt.length());
        size_t undoGuard = 0;
        while (!ed.undo.undoStack.empty()) {
            ed.performUndo();
            verifyEditorState(ed, "undo");
            if (++undoGuard > 128) failInvariant("Undo stack loop exceeded bound");
        }
        if (ed.pt.getRange(0, ed.pt.length()) != baseText) {
            failInvariant("Full Undo unwind did not restore exact initial document");
        }

        size_t redoGuard = 0;
        while (!ed.undo.redoStack.empty()) {
            ed.performRedo();
            verifyEditorState(ed, "redo");
            if (++redoGuard > 128) failInvariant("Redo stack loop exceeded bound");
        }
        if (ed.pt.getRange(0, ed.pt.length()) != postEditDoc) {
            failInvariant("Full Redo replay did not restore exact post-edit document");
        }
    }

    return 0;
}
