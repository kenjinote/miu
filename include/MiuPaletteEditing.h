#pragma once
#include "MiuCore.h"
#include "MiuCommandPalette.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <random>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace MiuCore {

template<class C, class = void> struct PaletteHasVirtualCursor : std::false_type {};
template<class C> struct PaletteHasVirtualCursor<C, std::void_t<decltype(std::declval<C>().isVirtual)>> : std::true_type {};

namespace PaletteEditDetail {

inline size_t clampUtf8Boundary(std::string_view s, size_t pos) noexcept {
    if (pos >= s.size()) return s.size();
    while (pos > 0 && (static_cast<unsigned char>(s[pos]) & 0xC0) == 0x80) --pos;
    return pos;
}

template<class Cursor>
inline void adjustCursorsForRangeReplace(std::vector<Cursor>& cursors, size_t start, size_t end, std::string_view replacement, bool keepSelectionOnReplaced = false) {
    auto adjust = [&](size_t p) -> size_t {
        if (p <= start) return p;
        if (p >= end) return p - (end - start) + replacement.size();
        size_t offset = std::min(p - start, replacement.size());
        return start + clampUtf8Boundary(replacement, offset);
    };
    for (auto& c : cursors) {
        if (keepSelectionOnReplaced && c.hasSelection() && c.start() == start && c.end() == end) {
            if (c.head >= c.anchor) {
                c.anchor = start;
                c.head = start + replacement.size();
            } else {
                c.head = start;
                c.anchor = start + replacement.size();
            }
        } else {
            c.head = adjust(c.head);
            c.anchor = adjust(c.anchor);
        }
        if constexpr (PaletteHasVirtualCursor<Cursor>::value) c.isVirtual = false;
    }
}

struct SplitLine {
    std::string body;
    std::string eol;
};

struct SplitBlock {
    std::vector<SplitLine> lines;
    std::string primaryEol;
    std::string trailingEol;
    bool hadTrailingEol = false;
};

inline SplitBlock splitLinesPreservingEol(std::string_view input, std::string_view fallbackEol) {
    SplitBlock blk;
    blk.primaryEol = fallbackEol.empty() ? "\n" : std::string(fallbackEol);
    bool foundEol = false;
    size_t start = 0;
    while (start < input.size()) {
        size_t end = start;
        while (end < input.size() && input[end] != '\r' && input[end] != '\n') ++end;
        size_t next = end;
        if (next < input.size()) {
            if (input[next] == '\r' && next + 1 < input.size() && input[next + 1] == '\n') next += 2;
            else ++next;
        }
        std::string_view eolSv = input.substr(end, next - end);
        if (!eolSv.empty() && !foundEol) {
            blk.primaryEol.assign(eolSv);
            foundEol = true;
        }
        blk.lines.push_back({std::string(input.substr(start, end - start)), std::string(eolSv)});
        start = next;
    }
    if (!blk.lines.empty() && !blk.lines.back().eol.empty()) {
        blk.hadTrailingEol = true;
        blk.trailingEol = blk.lines.back().eol;
    }
    return blk;
}

inline std::string joinSplitBlock(const SplitBlock& blk) {
    if (blk.lines.empty()) return "";
    size_t total = 0;
    for (const auto& l : blk.lines) total += l.body.size() + 2;
    std::string out;
    out.reserve(total);
    for (size_t i = 0; i < blk.lines.size(); ++i) {
        out.append(blk.lines[i].body);
        if (i + 1 < blk.lines.size()) {
            out.append(blk.lines[i].eol.empty() ? blk.primaryEol : blk.lines[i].eol);
        } else if (blk.hadTrailingEol) {
            out.append(blk.lines[i].eol.empty() ? blk.trailingEol : blk.lines[i].eol);
        }
    }
    return out;
}

inline bool isBlankLineBody(std::string_view s) noexcept {
    for (char c : s) {
        if (c != ' ' && c != '\t') return false;
    }
    return true;
}

inline unsigned char asciiLower(unsigned char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c + ('a' - 'A')) : c;
}

inline unsigned char asciiUpper(unsigned char c) noexcept {
    return (c >= 'a' && c <= 'z') ? static_cast<unsigned char>(c - ('a' - 'A')) : c;
}

inline bool isAsciiDigit(unsigned char c) noexcept { return c >= '0' && c <= '9'; }
inline bool isAsciiAlpha(unsigned char c) noexcept { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
inline bool isAsciiAlnum(unsigned char c) noexcept { return isAsciiDigit(c) || isAsciiAlpha(c); }
inline bool isAsciiUpper(unsigned char c) noexcept { return c >= 'A' && c <= 'Z'; }
inline bool isAsciiLower(unsigned char c) noexcept { return c >= 'a' && c <= 'z'; }

// Strict-total-order natural string comparator (arbitrary-length numeric chunks + case-folded text + exact tie-break).
inline int naturalCompare(std::string_view a, std::string_view b) noexcept {
    size_t ia = 0, ib = 0;
    while (ia < a.size() && ib < b.size()) {
        unsigned char ca = static_cast<unsigned char>(a[ia]);
        unsigned char cb = static_cast<unsigned char>(b[ib]);
        bool da = isAsciiDigit(ca);
        bool db = isAsciiDigit(cb);
        if (da && db) {
            size_t ea = ia, eb = ib;
            while (ea < a.size() && isAsciiDigit(static_cast<unsigned char>(a[ea]))) ++ea;
            while (eb < b.size() && isAsciiDigit(static_cast<unsigned char>(b[eb]))) ++eb;
            size_t za = ia, zb = ib;
            while (za < ea && a[za] == '0') ++za;
            while (zb < eb && b[zb] == '0') ++zb;
            size_t lenA = ea - za;
            size_t lenB = eb - zb;
            if (lenA != lenB) return lenA < lenB ? -1 : 1;
            if (lenA > 0) {
                int cmp = std::memcmp(a.data() + za, b.data() + zb, lenA);
                if (cmp != 0) return cmp < 0 ? -1 : 1;
            }
            ia = ea;
            ib = eb;
        } else if (da != db) {
            // Canonical digit-run token sits at '0' (0x30); non-digit byte has asciiLower != 0x30..0x39.
            unsigned char ka = da ? static_cast<unsigned char>('0') : asciiLower(ca);
            unsigned char kb = db ? static_cast<unsigned char>('0') : asciiLower(cb);
            return ka < kb ? -1 : 1;
        } else {
            unsigned char fa = asciiLower(ca);
            unsigned char fb = asciiLower(cb);
            if (fa != fb) return fa < fb ? -1 : 1;
            ++ia;
            ++ib;
        }
    }
    if (ia < a.size() || ib < b.size()) {
        return (ia == a.size()) ? -1 : 1;
    }
    if (a == b) return 0;
    return a < b ? -1 : 1;
}

inline std::vector<std::string> splitIdentifierWords(std::string_view line) {
    std::vector<std::string> words;
    std::string cur;
    auto flush = [&]() {
        if (!cur.empty()) {
            words.push_back(std::move(cur));
            cur.clear();
        }
    };
    for (size_t i = 0; i < line.size();) {
        unsigned char c = static_cast<unsigned char>(line[i]);
        if (c < 0x80) {
            if (!isAsciiAlnum(c)) {
                flush();
                ++i;
                continue;
            }
            if (!cur.empty()) {
                unsigned char prev = static_cast<unsigned char>(line[i - 1]);
                if (prev < 0x80 && isAsciiAlnum(prev)) {
                    bool lowerToUpper = (isAsciiLower(prev) || isAsciiDigit(prev)) && isAsciiUpper(c);
                    bool acronymToWord = isAsciiUpper(prev) && isAsciiUpper(c) &&
                                         (i + 1 < line.size()) && isAsciiLower(static_cast<unsigned char>(line[i + 1]));
                    if (lowerToUpper || acronymToWord) flush();
                }
            }
            cur.push_back(static_cast<char>(asciiLower(c)));
            ++i;
        } else {
            // Preserve valid UTF-8 multibyte sequence inside token
            size_t seq = 1;
            if ((c & 0xE0) == 0xC0 && i + 1 < line.size()) seq = 2;
            else if ((c & 0xF0) == 0xE0 && i + 2 < line.size()) seq = 3;
            else if ((c & 0xF8) == 0xF0 && i + 3 < line.size()) seq = 4;
            // Treat U+3000 ideographic space as word separator
            if (seq == 3 && c == 0xE3 && static_cast<unsigned char>(line[i + 1]) == 0x80 &&
                static_cast<unsigned char>(line[i + 2]) == 0x80) {
                flush();
            } else {
                cur.append(line.data() + i, seq);
            }
            i += seq;
        }
    }
    flush();
    return words;
}

inline void appendUtf8Codepoint(std::string& out, uint32_t cp) {
    if (cp < 0x80u) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800u) {
        out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp < 0x10000u) {
        out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    } else if (cp <= 0x10FFFFu) {
        out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
        out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
    }
}

inline bool decodeNextUtf8(std::string_view s, size_t& i, uint32_t& outCp) noexcept {
    if (i >= s.size()) return false;
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
        outCp = c;
        ++i;
        return true;
    }
    if (c >= 0xC2 && c <= 0xDF && i + 1 < s.size()) {
        unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
        if ((b1 & 0xC0) == 0x80) {
            outCp = ((uint32_t)(c & 0x1F) << 6) | (uint32_t)(b1 & 0x3F);
            i += 2;
            return true;
        }
    } else if (c >= 0xE0 && c <= 0xEF && i + 2 < s.size()) {
        unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
        unsigned char b2 = static_cast<unsigned char>(s[i + 2]);
        if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80 && !(c == 0xE0 && b1 < 0xA0) && !(c == 0xED && b1 >= 0xA0)) {
            outCp = ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(b1 & 0x3F) << 6) | (uint32_t)(b2 & 0x3F);
            i += 3;
            return true;
        }
    } else if (c >= 0xF0 && c <= 0xF4 && i + 3 < s.size()) {
        unsigned char b1 = static_cast<unsigned char>(s[i + 1]);
        unsigned char b2 = static_cast<unsigned char>(s[i + 2]);
        unsigned char b3 = static_cast<unsigned char>(s[i + 3]);
        if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80 && (b3 & 0xC0) == 0x80 &&
            !(c == 0xF0 && b1 < 0x90) && !(c == 0xF4 && b1 >= 0x90)) {
            outCp = ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(b1 & 0x3F) << 12) |
                    ((uint32_t)(b2 & 0x3F) << 6) | (uint32_t)(b3 & 0x3F);
            i += 4;
            return true;
        }
    }
    outCp = c;
    ++i;
    return false;
}

inline int hexDigitVal(unsigned char c) noexcept {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

// Iterative RFC 8259 JSON validator + formatter / minifier (zero recursion; fuzz-safe).
inline bool processJsonRfc8259(std::string_view input, bool pretty, std::string_view eol, std::string& out) {
    out.clear();
    const size_t n = input.size();
    auto isJsonWs = [](char c) noexcept { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };

    bool hadTrailingNewline = false;
    std::string trailingNl;
    if (!input.empty() && (input.back() == '\n' || input.back() == '\r')) {
        hadTrailingNewline = true;
        if (input.size() >= 2 && input[input.size() - 2] == '\r' && input.back() == '\n') trailingNl = "\r\n";
        else trailingNl.assign(1, input.back());
    }

    size_t i = 0;
    auto skipWs = [&]() noexcept {
        while (i < n && isJsonWs(input[i])) ++i;
    };
    skipWs();
    if (i >= n) return false;

    enum class FrameKind : uint8_t { Object, Array };
    enum class Expect : uint8_t { Value, KeyOrEnd, Colon, AfterValue };
    struct Frame {
        FrameKind kind;
        bool hasElements;
    };

    std::vector<Frame> stack;
    stack.reserve(32);
    out.reserve(input.size() + (pretty ? input.size() / 4 + 32 : 0));

    auto emitIndent = [&](size_t depth) {
        if (!pretty) return;
        out.append(eol);
        out.append(depth * 2, ' ');
    };

    auto scanStringToken = [&](size_t& startOut, size_t& lenOut) noexcept -> bool {
        if (i >= n || input[i] != '"') return false;
        size_t s = i++;
        while (i < n) {
            unsigned char c = static_cast<unsigned char>(input[i]);
            if (c == '"') {
                ++i;
                startOut = s;
                lenOut = i - s;
                return true;
            }
            if (c < 0x20) return false; // Unescaped control char forbidden by RFC 8259
            if (c == '\\') {
                ++i;
                if (i >= n) return false;
                char esc = input[i++];
                if (esc == '"' || esc == '\\' || esc == '/' || esc == 'b' ||
                    esc == 'f' || esc == 'n' || esc == 'r' || esc == 't') {
                    continue;
                }
                if (esc == 'u') {
                    if (i + 4 > n) return false;
                    for (int k = 0; k < 4; ++k) {
                        if (hexDigitVal(static_cast<unsigned char>(input[i + k])) < 0) return false;
                    }
                    i += 4;
                    continue;
                }
                return false;
            }
            ++i;
        }
        return false;
    };

    auto scanNumberToken = [&](size_t& startOut, size_t& lenOut) noexcept -> bool {
        size_t s = i;
        if (i < n && input[i] == '-') ++i;
        if (i >= n) return false;
        if (input[i] == '0') {
            ++i;
        } else if (input[i] >= '1' && input[i] <= '9') {
            while (i < n && isAsciiDigit(static_cast<unsigned char>(input[i]))) ++i;
        } else {
            return false;
        }
        if (i < n && input[i] == '.') {
            ++i;
            if (i >= n || !isAsciiDigit(static_cast<unsigned char>(input[i]))) return false;
            while (i < n && isAsciiDigit(static_cast<unsigned char>(input[i]))) ++i;
        }
        if (i < n && (input[i] == 'e' || input[i] == 'E')) {
            ++i;
            if (i < n && (input[i] == '+' || input[i] == '-')) ++i;
            if (i >= n || !isAsciiDigit(static_cast<unsigned char>(input[i]))) return false;
            while (i < n && isAsciiDigit(static_cast<unsigned char>(input[i]))) ++i;
        }
        startOut = s;
        lenOut = i - s;
        return true;
    };

    Expect state = Expect::Value;
    static constexpr size_t kMaxJsonDepth = 2048;

    while (true) {
        skipWs();
        if (state == Expect::KeyOrEnd) {
            if (i >= n) return false;
            if (input[i] == '}' && !stack.empty() && stack.back().kind == FrameKind::Object && !stack.back().hasElements) {
                ++i;
                out.push_back('}');
                stack.pop_back();
                state = Expect::AfterValue;
                if (stack.empty()) break;
                continue;
            }
            size_t ts = 0, tl = 0;
            if (!scanStringToken(ts, tl)) return false;
            if (!stack.back().hasElements) {
                stack.back().hasElements = true;
            }
            emitIndent(stack.size());
            out.append(input.data() + ts, tl);
            state = Expect::Colon;
            continue;
        }

        if (state == Expect::Colon) {
            if (i >= n || input[i] != ':') return false;
            ++i;
            out.push_back(':');
            if (pretty) out.push_back(' ');
            state = Expect::Value;
            continue;
        }

        if (state == Expect::AfterValue) {
            if (stack.empty()) break;
            if (i >= n) return false;
            Frame& top = stack.back();
            char closeCh = (top.kind == FrameKind::Object) ? '}' : ']';
            if (input[i] == ',') {
                ++i;
                out.push_back(',');
                if (top.kind == FrameKind::Object) {
                    state = Expect::KeyOrEnd;
                    // Trailing comma check: KeyOrEnd rejects '}' when hasElements == true!
                } else {
                    skipWs();
                    if (i >= n || input[i] == ']') return false; // Reject trailing comma in array
                    emitIndent(stack.size());
                    state = Expect::Value;
                }
                continue;
            }
            if (input[i] == closeCh) {
                ++i;
                bool hadElems = top.hasElements;
                stack.pop_back();
                if (hadElems) emitIndent(stack.size());
                out.push_back(closeCh);
                if (stack.empty()) break;
                state = Expect::AfterValue;
                continue;
            }
            return false;
        }

        // Expect::Value
        if (i >= n) return false;
        if (!stack.empty() && stack.back().kind == FrameKind::Array && !stack.back().hasElements) {
            if (input[i] == ']') {
                ++i;
                out.push_back(']');
                stack.pop_back();
                if (stack.empty()) break;
                state = Expect::AfterValue;
                continue;
            }
            stack.back().hasElements = true;
            emitIndent(stack.size());
        }

        char ch = input[i];
        if (ch == '{') {
            if (stack.size() >= kMaxJsonDepth) return false;
            ++i;
            out.push_back('{');
            stack.push_back({FrameKind::Object, false});
            state = Expect::KeyOrEnd;
        } else if (ch == '[') {
            if (stack.size() >= kMaxJsonDepth) return false;
            ++i;
            out.push_back('[');
            stack.push_back({FrameKind::Array, false});
            state = Expect::Value;
        } else if (ch == '"') {
            size_t ts = 0, tl = 0;
            if (!scanStringToken(ts, tl)) return false;
            out.append(input.data() + ts, tl);
            if (stack.empty()) break;
            state = Expect::AfterValue;
        } else if (ch == '-' || (ch >= '0' && ch <= '9')) {
            size_t ts = 0, tl = 0;
            if (!scanNumberToken(ts, tl)) return false;
            out.append(input.data() + ts, tl);
            if (stack.empty()) break;
            state = Expect::AfterValue;
        } else if (n - i >= 4 && input.substr(i, 4) == "true") {
            i += 4;
            out.append("true");
            if (stack.empty()) break;
            state = Expect::AfterValue;
        } else if (n - i >= 5 && input.substr(i, 5) == "false") {
            i += 5;
            out.append("false");
            if (stack.empty()) break;
            state = Expect::AfterValue;
        } else if (n - i >= 4 && input.substr(i, 4) == "null") {
            i += 4;
            out.append("null");
            if (stack.empty()) break;
            state = Expect::AfterValue;
        } else {
            return false;
        }
    }

    if (!stack.empty()) return false;
    skipWs();
    if (i != n) return false;
    if (hadTrailingNewline) {
        out.append(pretty ? eol : std::string_view(trailingNl));
    }
    return true;
}

inline size_t mapOffsetAcrossEolNormalization(std::string_view oldText, size_t oldPos, std::string_view targetEol) noexcept {
    const size_t lim = std::min(oldPos, oldText.size());
    size_t mapped = 0;
    for (size_t i = 0; i < lim; ++i) {
        if (oldText[i] == '\r') {
            if (i + 1 < oldText.size() && oldText[i + 1] == '\n') {
                if (i + 1 >= lim) {
                    // Cursor sat between \r and \n: snap to start of normalized EOL
                    break;
                }
                ++i;
            }
            mapped += targetEol.size();
        } else if (oldText[i] == '\n') {
            mapped += targetEol.size();
        } else {
            ++mapped;
        }
    }
    return mapped;
}

} // namespace PaletteEditDetail

// ============================================================================
// 1. Existing JoinLines / TrimWhitespace Applier (preserved verbatim API)
// ============================================================================
template<class Cursor>
bool applyPaletteLineTransform(PieceTable& pt, std::vector<Cursor>& cursors,
                               UndoManagerT<Cursor>& undo, const std::vector<size_t>& lines,
                               bool join) {
    if (cursors.empty() || lines.empty()) return false;
    EditBatchT<Cursor> batch;
    batch.beforeCursors = cursors;
    std::vector<std::pair<size_t, size_t>> ranges;
    bool selected = std::any_of(cursors.begin(), cursors.end(), [](const Cursor& c) { return c.hasSelection(); });
    if (!join && !selected) ranges.push_back({0, pt.length()});
    else for (const auto& c : cursors) {
        if (selected && !c.hasSelection()) continue;
        size_t first = static_cast<size_t>(std::upper_bound(lines.begin(), lines.end(), c.start()) - lines.begin() - 1);
        size_t lastPos = c.hasSelection() ? c.end() - 1 : c.head;
        size_t last = static_cast<size_t>(std::upper_bound(lines.begin(), lines.end(), lastPos) - lines.begin() - 1);
        if (join && !c.hasSelection() && last + 1 < lines.size()) ++last;
        ranges.push_back({lines[first], last + 1 < lines.size() ? lines[last + 1] : pt.length()});
    }
    std::sort(ranges.begin(), ranges.end());
    std::vector<std::pair<size_t, size_t>> merged;
    for (auto r : ranges) {
        if (!merged.empty() && r.first < merged.back().second) merged.back().second = std::max(r.second, merged.back().second);
        else merged.push_back(r);
    }
    for (auto it = merged.rbegin(); it != merged.rend(); ++it) {
        auto [start, end] = *it;
        auto old = pt.getRange(start, end - start);
        auto replacement = transformPaletteLines(old, join);
        if (replacement == old) continue;
        batch.ops.push_back({EditOp::Erase, start, old});
        pt.erase(start, end - start);
        batch.ops.push_back({EditOp::Insert, start, replacement});
        pt.insert(start, replacement);
        PaletteEditDetail::adjustCursorsForRangeReplace(cursors, start, end, replacement, false);
    }
    if (batch.ops.empty()) return false;
    batch.afterCursors = cursors;
    undo.push(batch);
    return true;
}

// ============================================================================
// 2. Line-Range Organization, Sorting, Indentation & Markdown Block Transforms
// ============================================================================
enum class PaletteLineOp {
    SortAsc,
    SortDesc,
    SortNatural,
    Unique,
    DeleteEmpty,
    CollapseBlank,
    Reverse,
    InsertLineNumbers,
    TabsToSpaces,
    SpacesToTabs,
    QuoteToggle,
    WrapCodeFence
};

inline std::string transformPaletteLineBlock(std::string_view input, PaletteLineOp op, std::string_view fallbackEol = "\n") {
    using namespace PaletteEditDetail;
    const std::string defEol = fallbackEol.empty() ? "\n" : std::string(fallbackEol);

    if (op == PaletteLineOp::WrapCodeFence) {
        if (input.empty()) {
            return "```" + defEol + defEol + "```";
        }
        SplitBlock blk = splitLinesPreservingEol(input, defEol);
        std::string out;
        out.reserve(input.size() + 12);
        out.append("```");
        out.append(blk.primaryEol);
        if (blk.hadTrailingEol) {
            out.append(input.substr(0, input.size() - blk.trailingEol.size()));
            out.append(blk.primaryEol);
            out.append("```");
            out.append(blk.trailingEol);
        } else {
            out.append(input);
            out.append(blk.primaryEol);
            out.append("```");
        }
        return out;
    }

    if (input.empty()) {
        if (op == PaletteLineOp::QuoteToggle) return "> ";
        if (op == PaletteLineOp::InsertLineNumbers) return "1. ";
        return "";
    }

    SplitBlock blk = splitLinesPreservingEol(input, defEol);
    if (blk.lines.empty()) return std::string(input);

    switch (op) {
        case PaletteLineOp::SortAsc:
            std::stable_sort(blk.lines.begin(), blk.lines.end(),
                             [](const SplitLine& a, const SplitLine& b) { return a.body < b.body; });
            break;
        case PaletteLineOp::SortDesc:
            std::stable_sort(blk.lines.begin(), blk.lines.end(),
                             [](const SplitLine& a, const SplitLine& b) { return b.body < a.body; });
            break;
        case PaletteLineOp::SortNatural:
            std::stable_sort(blk.lines.begin(), blk.lines.end(),
                             [](const SplitLine& a, const SplitLine& b) { return naturalCompare(a.body, b.body) < 0; });
            break;
        case PaletteLineOp::Unique: {
            std::unordered_set<std::string> seen;
            seen.reserve(blk.lines.size() * 2);
            std::vector<SplitLine> kept;
            kept.reserve(blk.lines.size());
            for (auto& l : blk.lines) {
                if (seen.insert(l.body).second) kept.push_back(std::move(l));
            }
            blk.lines = std::move(kept);
            break;
        }
        case PaletteLineOp::DeleteEmpty: {
            std::vector<SplitLine> kept;
            kept.reserve(blk.lines.size());
            for (auto& l : blk.lines) {
                if (!isBlankLineBody(l.body)) kept.push_back(std::move(l));
            }
            blk.lines = std::move(kept);
            break;
        }
        case PaletteLineOp::CollapseBlank: {
            std::vector<SplitLine> kept;
            kept.reserve(blk.lines.size());
            bool prevBlank = false;
            for (auto& l : blk.lines) {
                bool blank = isBlankLineBody(l.body);
                if (blank && prevBlank) continue;
                prevBlank = blank;
                kept.push_back(std::move(l));
            }
            blk.lines = std::move(kept);
            break;
        }
        case PaletteLineOp::Reverse:
            std::reverse(blk.lines.begin(), blk.lines.end());
            break;
        case PaletteLineOp::InsertLineNumbers: {
            for (size_t i = 0; i < blk.lines.size(); ++i) {
                blk.lines[i].body = std::to_string(i + 1) + ". " + blk.lines[i].body;
            }
            break;
        }
        case PaletteLineOp::TabsToSpaces: {
            for (auto& l : blk.lines) {
                size_t wsEnd = 0;
                bool hasTab = false;
                while (wsEnd < l.body.size() && (l.body[wsEnd] == ' ' || l.body[wsEnd] == '\t')) {
                    if (l.body[wsEnd] == '\t') hasTab = true;
                    ++wsEnd;
                }
                if (!hasTab) continue;
                std::string expanded;
                size_t col = 0;
                for (size_t k = 0; k < wsEnd; ++k) {
                    if (l.body[k] == '\t') {
                        size_t add = 4 - (col % 4);
                        expanded.append(add, ' ');
                        col += add;
                    } else {
                        expanded.push_back(' ');
                        ++col;
                    }
                }
                expanded.append(l.body.substr(wsEnd));
                l.body = std::move(expanded);
            }
            break;
        }
        case PaletteLineOp::SpacesToTabs: {
            for (auto& l : blk.lines) {
                size_t wsEnd = 0;
                size_t col = 0;
                while (wsEnd < l.body.size() && (l.body[wsEnd] == ' ' || l.body[wsEnd] == '\t')) {
                    if (l.body[wsEnd] == '\t') col += 4 - (col % 4);
                    else ++col;
                    ++wsEnd;
                }
                if (wsEnd == 0 || col < 4) continue;
                std::string compact(col / 4, '\t');
                compact.append(col % 4, ' ');
                compact.append(l.body.substr(wsEnd));
                l.body = std::move(compact);
            }
            break;
        }
        case PaletteLineOp::QuoteToggle: {
            bool allQuoted = true;
            for (const auto& l : blk.lines) {
                size_t p = 0;
                while (p < l.body.size() && (l.body[p] == ' ' || l.body[p] == '\t')) ++p;
                if (p >= l.body.size() || l.body[p] != '>') {
                    allQuoted = false;
                    break;
                }
            }
            if (allQuoted) {
                for (auto& l : blk.lines) {
                    size_t p = 0;
                    while (p < l.body.size() && (l.body[p] == ' ' || l.body[p] == '\t')) ++p;
                    if (p < l.body.size() && l.body[p] == '>') {
                        size_t rm = (p + 1 < l.body.size() && l.body[p + 1] == ' ') ? 2 : 1;
                        l.body.erase(p, rm);
                    }
                }
            } else {
                for (auto& l : blk.lines) {
                    if (l.body.empty()) l.body = ">";
                    else l.body = "> " + l.body;
                }
            }
            break;
        }
        case PaletteLineOp::WrapCodeFence:
            break;
    }

    return joinSplitBlock(blk);
}

template<class Cursor>
bool applyPaletteLineBlockOp(PieceTable& pt, std::vector<Cursor>& cursors,
                             UndoManagerT<Cursor>& undo, const std::vector<size_t>& lines,
                             PaletteLineOp op, std::string_view fallbackEol = "\n") {
    if (cursors.empty() || lines.empty()) return false;
    EditBatchT<Cursor> batch;
    batch.beforeCursors = cursors;

    const bool selected = std::any_of(cursors.begin(), cursors.end(), [](const Cursor& c) { return c.hasSelection(); });
    const bool wholeDocWhenUnselected = (op != PaletteLineOp::QuoteToggle && op != PaletteLineOp::WrapCodeFence);

    std::vector<std::pair<size_t, size_t>> ranges;
    if (!selected && wholeDocWhenUnselected) {
        ranges.push_back({0, pt.length()});
    } else {
        for (const auto& c : cursors) {
            if (selected && !c.hasSelection()) continue;
            size_t first = static_cast<size_t>(std::upper_bound(lines.begin(), lines.end(), c.start()) - lines.begin() - 1);
            size_t lastPos = c.hasSelection() ? (c.end() > 0 ? c.end() - 1 : 0) : c.head;
            size_t last = static_cast<size_t>(std::upper_bound(lines.begin(), lines.end(), lastPos) - lines.begin() - 1);
            ranges.push_back({lines[first], last + 1 < lines.size() ? lines[last + 1] : pt.length()});
        }
    }

    std::sort(ranges.begin(), ranges.end());
    std::vector<std::pair<size_t, size_t>> merged;
    for (auto r : ranges) {
        if (!merged.empty() && r.first < merged.back().second) {
            merged.back().second = std::max(r.second, merged.back().second);
        } else if (!merged.empty() && r.first == merged.back().first && r.second == merged.back().second) {
            continue;
        } else {
            merged.push_back(r);
        }
    }

    for (auto it = merged.rbegin(); it != merged.rend(); ++it) {
        auto [start, end] = *it;
        std::string old = pt.getRange(start, end - start);
        std::string replacement = transformPaletteLineBlock(old, op, fallbackEol);
        if (replacement == old) continue;
        if (!old.empty()) {
            batch.ops.push_back({EditOp::Erase, start, old});
            pt.erase(start, end - start);
        }
        if (!replacement.empty()) {
            batch.ops.push_back({EditOp::Insert, start, replacement});
            pt.insert(start, replacement);
        }
        if (start == 0 && end == 0 && !replacement.empty()) {
            size_t targetPos = replacement.size();
            if (op == PaletteLineOp::WrapCodeFence) {
                size_t nl = replacement.find_first_of("\r\n");
                if (nl != std::string::npos) {
                    targetPos = nl + ((replacement[nl] == '\r' && nl + 1 < replacement.size() && replacement[nl + 1] == '\n') ? 2 : 1);
                }
            }
            for (auto& c : cursors) {
                c.head = c.anchor = targetPos;
                if constexpr (PaletteHasVirtualCursor<Cursor>::value) c.isVirtual = false;
            }
        } else {
            PaletteEditDetail::adjustCursorsForRangeReplace(cursors, start, end, replacement, false);
        }
    }

    if (batch.ops.empty()) return false;
    batch.afterCursors = cursors;
    undo.push(batch);
    return true;
}

// ============================================================================
// 3. Case, Width, JSON, Base64, URL & HTML Text Transforms
// ============================================================================
enum class PaletteTextOp {
    TitleCase,
    SnakeCase,
    CamelCase,
    KebabCase,
    FullwidthToHalfwidth,
    HalfwidthToFullwidth,
    JsonFormat,
    JsonMinify,
    Base64Encode,
    Base64Decode,
    UrlEncode,
    UrlDecode,
    HtmlEscape,
    HtmlUnescape
};

struct PaletteTransformResult {
    bool ok = true;
    bool changed = false;
    std::string text;
    const char* errorEn = "";
    const char* errorJa = "";
};

inline PaletteTransformResult transformPaletteText(std::string_view input, PaletteTextOp op, std::string_view eol = "\n") {
    using namespace PaletteEditDetail;
    PaletteTransformResult res;

    switch (op) {
        case PaletteTextOp::TitleCase: {
            res.text.reserve(input.size());
            bool atWordStart = true;
            for (size_t i = 0; i < input.size();) {
                unsigned char c = static_cast<unsigned char>(input[i]);
                if (c < 0x80) {
                    if (isAsciiAlpha(c)) {
                        res.text.push_back(static_cast<char>(atWordStart ? asciiUpper(c) : asciiLower(c)));
                        atWordStart = false;
                    } else if (isAsciiDigit(c) || c == '\'') {
                        res.text.push_back(static_cast<char>(c));
                        atWordStart = false;
                    } else {
                        res.text.push_back(static_cast<char>(c));
                        atWordStart = true;
                    }
                    ++i;
                } else {
                    size_t prev = i;
                    uint32_t cp = 0;
                    decodeNextUtf8(input, i, cp);
                    res.text.append(input.data() + prev, i - prev);
                    atWordStart = (cp == 0x3000);
                }
            }
            break;
        }
        case PaletteTextOp::SnakeCase:
        case PaletteTextOp::CamelCase:
        case PaletteTextOp::KebabCase: {
            SplitBlock blk = splitLinesPreservingEol(input, eol);
            if (blk.lines.empty()) {
                res.text.assign(input);
                break;
            }
            for (auto& ln : blk.lines) {
                auto words = splitIdentifierWords(ln.body);
                if (words.empty()) continue;
                std::string built;
                built.reserve(ln.body.size() + words.size());
                for (size_t w = 0; w < words.size(); ++w) {
                    if (op == PaletteTextOp::SnakeCase) {
                        if (w > 0) built.push_back('_');
                        built.append(words[w]);
                    } else if (op == PaletteTextOp::KebabCase) {
                        if (w > 0) built.push_back('-');
                        built.append(words[w]);
                    } else {
                        std::string tok = words[w];
                        if (w > 0 && !tok.empty() && static_cast<unsigned char>(tok[0]) < 0x80) {
                            tok[0] = static_cast<char>(asciiUpper(static_cast<unsigned char>(tok[0])));
                        }
                        built.append(tok);
                    }
                }
                ln.body = std::move(built);
            }
            res.text = joinSplitBlock(blk);
            break;
        }
        case PaletteTextOp::FullwidthToHalfwidth: {
            res.text.reserve(input.size());
            for (size_t i = 0; i < input.size();) {
                size_t prev = i;
                uint32_t cp = 0;
                if (!decodeNextUtf8(input, i, cp)) {
                    res.text.append(input.data() + prev, i - prev);
                    continue;
                }
                if (cp >= 0xFF01u && cp <= 0xFF5Eu) {
                    res.text.push_back(static_cast<char>(cp - 0xFEE0u));
                } else if (cp == 0x3000u) {
                    res.text.push_back(' ');
                } else {
                    res.text.append(input.data() + prev, i - prev);
                }
            }
            break;
        }
        case PaletteTextOp::HalfwidthToFullwidth: {
            res.text.reserve(input.size() * 2);
            for (size_t i = 0; i < input.size();) {
                unsigned char c = static_cast<unsigned char>(input[i]);
                if (c >= 0x21 && c <= 0x7E) {
                    appendUtf8Codepoint(res.text, static_cast<uint32_t>(c) + 0xFEE0u);
                    ++i;
                } else if (c == ' ') {
                    appendUtf8Codepoint(res.text, 0x3000u);
                    ++i;
                } else {
                    size_t prev = i;
                    uint32_t cp = 0;
                    decodeNextUtf8(input, i, cp);
                    res.text.append(input.data() + prev, i - prev);
                }
            }
            break;
        }
        case PaletteTextOp::JsonFormat:
        case PaletteTextOp::JsonMinify: {
            const std::string_view useEol = eol.empty() ? std::string_view("\n") : eol;
            if (!processJsonRfc8259(input, op == PaletteTextOp::JsonFormat, useEol, res.text)) {
                res.ok = false;
                res.errorEn = "Invalid JSON";
                res.errorJa = "\344\270\215\346\255\243\343\201\252 JSON \343\201\247\343\201\231";
                return res;
            }
            break;
        }
        case PaletteTextOp::Base64Encode: {
            static constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
            res.text.reserve(((input.size() + 2) / 3) * 4);
            size_t i = 0;
            while (i + 3 <= input.size()) {
                uint32_t v = (static_cast<uint32_t>(static_cast<unsigned char>(input[i])) << 16) |
                             (static_cast<uint32_t>(static_cast<unsigned char>(input[i + 1])) << 8) |
                             static_cast<uint32_t>(static_cast<unsigned char>(input[i + 2]));
                res.text.push_back(kB64[(v >> 18) & 0x3F]);
                res.text.push_back(kB64[(v >> 12) & 0x3F]);
                res.text.push_back(kB64[(v >> 6) & 0x3F]);
                res.text.push_back(kB64[v & 0x3F]);
                i += 3;
            }
            size_t rem = input.size() - i;
            if (rem == 1) {
                uint32_t v = static_cast<uint32_t>(static_cast<unsigned char>(input[i])) << 16;
                res.text.push_back(kB64[(v >> 18) & 0x3F]);
                res.text.push_back(kB64[(v >> 12) & 0x3F]);
                res.text.push_back('=');
                res.text.push_back('=');
            } else if (rem == 2) {
                uint32_t v = (static_cast<uint32_t>(static_cast<unsigned char>(input[i])) << 16) |
                             (static_cast<uint32_t>(static_cast<unsigned char>(input[i + 1])) << 8);
                res.text.push_back(kB64[(v >> 18) & 0x3F]);
                res.text.push_back(kB64[(v >> 12) & 0x3F]);
                res.text.push_back(kB64[(v >> 6) & 0x3F]);
                res.text.push_back('=');
            }
            break;
        }
        case PaletteTextOp::Base64Decode: {
            auto b64Val = [](unsigned char c) noexcept -> int {
                if (c >= 'A' && c <= 'Z') return c - 'A';
                if (c >= 'a' && c <= 'z') return 26 + (c - 'a');
                if (c >= '0' && c <= '9') return 52 + (c - '0');
                if (c == '+' || c == '-') return 62;
                if (c == '/' || c == '_') return 63;
                return -1;
            };
            std::string raw;
            raw.reserve((input.size() * 3) / 4);
            uint32_t buf = 0;
            int bits = 0;
            bool sawPad = false;
            size_t cleanCount = 0;
            for (unsigned char c : input) {
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n') continue;
                if (c == '=') {
                    sawPad = true;
                    ++cleanCount;
                    continue;
                }
                if (sawPad) {
                    res.ok = false;
                    res.errorEn = "Invalid Base64";
                    res.errorJa = "\344\270\215\346\255\243\343\201\252 Base64 \343\201\247\343\201\231";
                    return res;
                }
                int v = b64Val(c);
                if (v < 0) {
                    res.ok = false;
                    res.errorEn = "Invalid Base64";
                    res.errorJa = "\344\270\215\346\255\243\343\201\252 Base64 \343\201\247\343\201\231";
                    return res;
                }
                ++cleanCount;
                buf = (buf << 6) | static_cast<uint32_t>(v);
                bits += 6;
                if (bits >= 8) {
                    bits -= 8;
                    raw.push_back(static_cast<char>((buf >> bits) & 0xFFu));
                }
            }
            if ((cleanCount % 4) == 1 || (!raw.empty() && !IsValidUtf8(raw.data(), raw.size()))) {
                res.ok = false;
                res.errorEn = "Invalid Base64 / UTF-8";
                res.errorJa = "Base64 \343\202\222 UTF-8 \343\201\250\343\201\227\343\201\246\345\276\251\345\217\267\343\201\247\343\201\215\343\201\276\343\201\233\343\202\223";
                return res;
            }
            res.text = std::move(raw);
            break;
        }
        case PaletteTextOp::UrlEncode: {
            static constexpr char kHex[] = "0123456789ABCDEF";
            res.text.reserve(input.size() * 3);
            for (unsigned char c : input) {
                if (isAsciiAlnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
                    res.text.push_back(static_cast<char>(c));
                } else {
                    res.text.push_back('%');
                    res.text.push_back(kHex[(c >> 4) & 0x0F]);
                    res.text.push_back(kHex[c & 0x0F]);
                }
            }
            break;
        }
        case PaletteTextOp::UrlDecode: {
            std::string raw;
            raw.reserve(input.size());
            for (size_t i = 0; i < input.size(); ++i) {
                char c = input[i];
                if (c == '+') {
                    raw.push_back(' ');
                } else if (c == '%') {
                    if (i + 2 >= input.size()) {
                        res.ok = false;
                        res.errorEn = "Invalid URL encoding";
                        res.errorJa = "\344\270\215\346\255\243\343\201\252 URL \343\202\250\343\203\263\343\202\263\343\203\274\343\203\211\343\201\247\343\201\231";
                        return res;
                    }
                    int hi = hexDigitVal(static_cast<unsigned char>(input[i + 1]));
                    int lo = hexDigitVal(static_cast<unsigned char>(input[i + 2]));
                    if (hi < 0 || lo < 0) {
                        res.ok = false;
                        res.errorEn = "Invalid URL encoding";
                        res.errorJa = "\344\270\215\346\255\243\343\201\252 URL \343\202\250\343\203\263\343\202\263\343\203\274\343\203\211\343\201\247\343\201\231";
                        return res;
                    }
                    raw.push_back(static_cast<char>((hi << 4) | lo));
                    i += 2;
                } else {
                    raw.push_back(c);
                }
            }
            if (!raw.empty() && !IsValidUtf8(raw.data(), raw.size())) {
                res.ok = false;
                res.errorEn = "Invalid UTF-8 in URL";
                res.errorJa = "URL \343\203\207\343\202\263\343\203\274\343\203\211\347\265\220\346\236\234\343\201\214\346\234\211\345\212\271\343\201\252 UTF-8 \343\201\247\343\201\257\343\201\202\343\202\212\343\201\276\343\201\233\343\202\223";
                return res;
            }
            res.text = std::move(raw);
            break;
        }
        case PaletteTextOp::HtmlEscape: {
            res.text.reserve(input.size() + 16);
            for (char c : input) {
                switch (c) {
                    case '&': res.text.append("&amp;"); break;
                    case '<': res.text.append("&lt;"); break;
                    case '>': res.text.append("&gt;"); break;
                    case '"': res.text.append("&quot;"); break;
                    case '\'': res.text.append("&#39;"); break;
                    default: res.text.push_back(c); break;
                }
            }
            break;
        }
        case PaletteTextOp::HtmlUnescape: {
            res.text.reserve(input.size());
            for (size_t i = 0; i < input.size();) {
                if (input[i] != '&') {
                    res.text.push_back(input[i++]);
                    continue;
                }
                size_t semi = input.find(';', i + 1);
                if (semi == std::string_view::npos || semi - i > 12) {
                    res.text.push_back(input[i++]);
                    continue;
                }
                std::string_view ent = input.substr(i + 1, semi - (i + 1));
                bool decoded = true;
                if (ent == "amp") res.text.push_back('&');
                else if (ent == "lt") res.text.push_back('<');
                else if (ent == "gt") res.text.push_back('>');
                else if (ent == "quot") res.text.push_back('"');
                else if (ent == "apos") res.text.push_back('\'');
                else if (ent == "nbsp") appendUtf8Codepoint(res.text, 0x00A0u);
                else if (!ent.empty() && ent[0] == '#') {
                    uint32_t cp = 0;
                    bool validNum = false;
                    if (ent.size() > 2 && (ent[1] == 'x' || ent[1] == 'X')) {
                        validNum = true;
                        for (size_t k = 2; k < ent.size(); ++k) {
                            int hv = hexDigitVal(static_cast<unsigned char>(ent[k]));
                            if (hv < 0 || cp > 0x10FFFFu) { validNum = false; break; }
                            cp = (cp << 4) | static_cast<uint32_t>(hv);
                        }
                    } else if (ent.size() > 1) {
                        validNum = true;
                        for (size_t k = 1; k < ent.size(); ++k) {
                            unsigned char d = static_cast<unsigned char>(ent[k]);
                            if (!isAsciiDigit(d) || cp > 0x10FFFFu) { validNum = false; break; }
                            cp = cp * 10u + static_cast<uint32_t>(d - '0');
                        }
                    }
                    if (validNum && cp > 0 && cp <= 0x10FFFFu && !(cp >= 0xD800u && cp <= 0xDFFFu)) {
                        appendUtf8Codepoint(res.text, cp);
                    } else {
                        decoded = false;
                    }
                } else {
                    decoded = false;
                }
                if (decoded) i = semi + 1;
                else res.text.push_back(input[i++]);
            }
            break;
        }
    }

    res.changed = (res.text != input);
    return res;
}

template<class Cursor>
bool applyPaletteTextOp(PieceTable& pt, std::vector<Cursor>& cursors,
                        UndoManagerT<Cursor>& undo, PaletteTextOp op,
                        bool wholeDocFallback, std::string_view eol = "\n",
                        PaletteTransformResult* outStatus = nullptr) {
    PaletteTransformResult localStatus;
    if (!outStatus) outStatus = &localStatus;
    *outStatus = PaletteTransformResult{};

    if (cursors.empty()) return false;
    const bool anySelected = std::any_of(cursors.begin(), cursors.end(), [](const Cursor& c) { return c.hasSelection(); });

    if (!anySelected) {
        if (!wholeDocFallback) return false;
        std::string old = pt.getRange(0, pt.length());
        PaletteTransformResult tr = transformPaletteText(old, op, eol);
        if (!tr.ok) {
            *outStatus = std::move(tr);
            return false;
        }
        outStatus->ok = true;
        outStatus->changed = tr.changed;
        if (!tr.changed) return false;

        EditBatchT<Cursor> batch;
        batch.beforeCursors = cursors;
        if (!old.empty()) {
            batch.ops.push_back({EditOp::Erase, 0, old});
            pt.erase(0, old.size());
        }
        if (!tr.text.empty()) {
            batch.ops.push_back({EditOp::Insert, 0, tr.text});
            pt.insert(0, tr.text);
        }
        PaletteEditDetail::adjustCursorsForRangeReplace(cursors, 0, old.size(), tr.text, false);
        batch.afterCursors = cursors;
        undo.push(batch);
        return true;
    }

    // Merge overlapping selections and validate ALL ranges before mutating PieceTable
    std::vector<std::pair<size_t, size_t>> ranges;
    for (const auto& c : cursors) {
        if (c.hasSelection()) ranges.push_back({c.start(), c.end()});
    }
    std::sort(ranges.begin(), ranges.end());
    std::vector<std::pair<size_t, size_t>> merged;
    for (auto r : ranges) {
        if (!merged.empty() && r.first < merged.back().second) {
            merged.back().second = std::max(merged.back().second, r.second);
        } else {
            merged.push_back(r);
        }
    }

    struct PendingReplace {
        size_t start;
        size_t end;
        std::string oldText;
        std::string newText;
    };
    std::vector<PendingReplace> pending;
    pending.reserve(merged.size());
    for (auto [start, end] : merged) {
        std::string old = pt.getRange(start, end - start);
        PaletteTransformResult tr = transformPaletteText(old, op, eol);
        if (!tr.ok) {
            *outStatus = std::move(tr);
            return false;
        }
        if (tr.changed) {
            pending.push_back({start, end, std::move(old), std::move(tr.text)});
        }
    }

    outStatus->ok = true;
    outStatus->changed = !pending.empty();
    if (pending.empty()) return false;

    EditBatchT<Cursor> batch;
    batch.beforeCursors = cursors;
    for (auto it = pending.rbegin(); it != pending.rend(); ++it) {
        if (!it->oldText.empty()) {
            batch.ops.push_back({EditOp::Erase, it->start, it->oldText});
            pt.erase(it->start, it->end - it->start);
        }
        if (!it->newText.empty()) {
            batch.ops.push_back({EditOp::Insert, it->start, it->newText});
            pt.insert(it->start, it->newText);
        }
        PaletteEditDetail::adjustCursorsForRangeReplace(cursors, it->start, it->end, it->newText, true);
    }
    batch.afterCursors = cursors;
    undo.push(batch);
    return true;
}

// ============================================================================
// 4. Whole-Document Line-Ending Normalization & Multi-Cursor Generator Insertion
// ============================================================================
template<class Cursor>
bool applyPaletteLineEnding(PieceTable& pt, std::vector<Cursor>& cursors,
                            UndoManagerT<Cursor>& undo, std::string& ioNewlineStr,
                            std::string_view targetEol) {
    ioNewlineStr.assign(targetEol);
    if (pt.length() == 0) return false;
    std::string old = pt.getRange(0, pt.length());
    std::string normalized = NormalizeLineEndings(old, targetEol);
    if (normalized == old) return false;

    EditBatchT<Cursor> batch;
    batch.beforeCursors = cursors;
    batch.ops.push_back({EditOp::Erase, 0, old});
    pt.erase(0, old.size());
    batch.ops.push_back({EditOp::Insert, 0, normalized});
    pt.insert(0, normalized);

    for (auto& c : cursors) {
        c.head = PaletteEditDetail::mapOffsetAcrossEolNormalization(old, c.head, targetEol);
        c.anchor = PaletteEditDetail::mapOffsetAcrossEolNormalization(old, c.anchor, targetEol);
        if constexpr (PaletteHasVirtualCursor<Cursor>::value) c.isVirtual = false;
    }
    batch.afterCursors = cursors;
    undo.push(batch);
    return true;
}

template<class Cursor, class GenFunc>
bool applyPaletteGeneratedInsert(PieceTable& pt, std::vector<Cursor>& cursors,
                                 UndoManagerT<Cursor>& undo, GenFunc&& generator) {
    if (cursors.empty()) return false;
    EditBatchT<Cursor> batch;
    batch.beforeCursors = cursors;

    std::vector<size_t> order(cursors.size());
    for (size_t i = 0; i < cursors.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return cursors[a].start() > cursors[b].start();
    });

    for (size_t idx : order) {
        size_t s = cursors[idx].start();
        size_t e = cursors[idx].end();
        std::string generated = generator();
        if (e > s) {
            std::string old = pt.getRange(s, e - s);
            batch.ops.push_back({EditOp::Erase, s, old});
            pt.erase(s, e - s);
        }
        if (!generated.empty()) {
            batch.ops.push_back({EditOp::Insert, s, generated});
            pt.insert(s, generated);
        }
        const ptrdiff_t delta = static_cast<ptrdiff_t>(generated.size()) - static_cast<ptrdiff_t>(e - s);
        cursors[idx].head = cursors[idx].anchor = s + generated.size();
        if constexpr (PaletteHasVirtualCursor<Cursor>::value) cursors[idx].isVirtual = false;

        for (size_t other = 0; other < cursors.size(); ++other) {
            if (other == idx) continue;
            if (cursors[other].head >= e) cursors[other].head = static_cast<size_t>(static_cast<ptrdiff_t>(cursors[other].head) + delta);
            else if (cursors[other].head > s) cursors[other].head = s + generated.size();
            if (cursors[other].anchor >= e) cursors[other].anchor = static_cast<size_t>(static_cast<ptrdiff_t>(cursors[other].anchor) + delta);
            else if (cursors[other].anchor > s) cursors[other].anchor = s + generated.size();
        }
    }
    if (batch.ops.empty()) return false;
    batch.afterCursors = cursors;
    undo.push(batch);
    return true;
}

// ============================================================================
// 5. Timestamps, UUID v4, Document Statistics, @Symbols & Preview SVG/HTML
// ============================================================================
inline std::string formatLocalTimestamp(bool iso8601) {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const std::time_t tt = system_clock::to_time_t(now);
    std::tm localTm{};
    std::tm utcTm{};
#if defined(_WIN32)
    localtime_s(&localTm, &tt);
    gmtime_s(&utcTm, &tt);
#else
    localtime_r(&tt, &localTm);
    gmtime_r(&tt, &utcTm);
#endif
    char buf[64];
    if (!iso8601) {
        std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d %02d:%02d:%02d",
                      localTm.tm_year + 1900, localTm.tm_mon + 1, localTm.tm_mday,
                      localTm.tm_hour, localTm.tm_min, localTm.tm_sec);
        return std::string(buf);
    }
    // Compute local - UTC offset in minutes across date boundaries
    auto daysSinceEpochApprox = [](const std::tm& t) -> long {
        long y = t.tm_year + 1900;
        return y * 365L + (y / 4L) - (y / 100L) + (y / 400L) + t.tm_yday;
    };
    long dayDiff = daysSinceEpochApprox(localTm) - daysSinceEpochApprox(utcTm);
    long minDiff = dayDiff * 1440L + (localTm.tm_hour - utcTm.tm_hour) * 60L + (localTm.tm_min - utcTm.tm_min);
    if (minDiff == 0) {
        std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02dZ",
                      localTm.tm_year + 1900, localTm.tm_mon + 1, localTm.tm_mday,
                      localTm.tm_hour, localTm.tm_min, localTm.tm_sec);
    } else {
        char sign = minDiff >= 0 ? '+' : '-';
        long absMin = minDiff >= 0 ? minDiff : -minDiff;
        std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d%c%02ld:%02ld",
                      localTm.tm_year + 1900, localTm.tm_mon + 1, localTm.tm_mday,
                      localTm.tm_hour, localTm.tm_min, localTm.tm_sec,
                      sign, absMin / 60L, absMin % 60L);
    }
    return std::string(buf);
}

inline std::string generateUuidV4() {
    thread_local std::mt19937_64 rng([]() {
        std::random_device rd;
        std::seed_seq seq{rd(), rd(), rd(), rd()};
        return std::mt19937_64(seq);
    }());
    uint64_t hi = rng();
    uint64_t lo = rng();
    std::array<uint8_t, 16> b{};
    for (int i = 0; i < 8; ++i) {
        b[i] = static_cast<uint8_t>((hi >> (i * 8)) & 0xFFu);
        b[8 + i] = static_cast<uint8_t>((lo >> (i * 8)) & 0xFFu);
    }
    b[6] = static_cast<uint8_t>((b[6] & 0x0Fu) | 0x40u); // Version 4
    b[8] = static_cast<uint8_t>((b[8] & 0x3Fu) | 0x80u); // RFC 4122 variant

    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(36);
    for (size_t i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) out.push_back('-');
        out.push_back(kHex[(b[i] >> 4) & 0x0Fu]);
        out.push_back(kHex[b[i] & 0x0Fu]);
    }
    return out;
}

struct PaletteDocumentStats {
    size_t chars = 0;
    size_t words = 0;
    size_t lines = 1;
    size_t bytes = 0;
    bool hasSelection = false;
    size_t selChars = 0;
    size_t selWords = 0;
    size_t selBytes = 0;

    std::string format(bool japanese) const {
        if (hasSelection) {
            if (japanese) {
                return "\351\201\270\346\212\236: " + std::to_string(selChars) + "\346\226\207\345\255\227 \302\267 " +
                       std::to_string(selWords) + "\350\252\236 | \345\205\250\344\275\223: " +
                       std::to_string(chars) + "\346\226\207\345\255\227 \302\267 " +
                       std::to_string(words) + "\350\252\236 \302\267 " +
                       std::to_string(lines) + "\350\241\214";
            }
            return "Sel: " + std::to_string(selChars) + " chars \302\267 " +
                   std::to_string(selWords) + " words | All: " +
                   std::to_string(chars) + " chars \302\267 " +
                   std::to_string(words) + " words \302\267 " +
                   std::to_string(lines) + " lines";
        }
        if (japanese) {
            return std::to_string(chars) + "\346\226\207\345\255\227 \302\267 " +
                   std::to_string(words) + "\350\252\236 \302\267 " +
                   std::to_string(lines) + "\350\241\214 \302\267 " +
                   std::to_string(bytes) + " B";
        }
        return std::to_string(chars) + " chars \302\267 " +
               std::to_string(words) + " words \302\267 " +
               std::to_string(lines) + " lines \302\267 " +
               std::to_string(bytes) + " B";
    }
};

namespace PaletteStatsDetail {
inline void accumulateSpanStats(const char* ptr, size_t len, size_t& ioChars, size_t& ioWords, bool& ioInWord) noexcept {
    for (size_t i = 0; i < len;) {
        unsigned char c = static_cast<unsigned char>(ptr[i]);
        if (c < 0x80) {
            ++ioChars;
            bool ws = (c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f');
            if (ws) ioInWord = false;
            else if (!ioInWord) { ++ioWords; ioInWord = true; }
            ++i;
        } else {
            size_t seq = 1;
            if ((c & 0xE0) == 0xC0 && i + 1 < len) seq = 2;
            else if ((c & 0xF0) == 0xE0 && i + 2 < len) seq = 3;
            else if ((c & 0xF8) == 0xF0 && i + 3 < len) seq = 4;
            ++ioChars;
            bool ws = (seq == 3 && c == 0xE3 && static_cast<unsigned char>(ptr[i + 1]) == 0x80 &&
                       static_cast<unsigned char>(ptr[i + 2]) == 0x80) ||
                      (seq == 2 && c == 0xC2 && static_cast<unsigned char>(ptr[i + 1]) == 0xA0);
            if (ws) ioInWord = false;
            else if (!ioInWord) { ++ioWords; ioInWord = true; }
            i += seq;
        }
    }
}
} // namespace PaletteStatsDetail

template<class Cursor>
PaletteDocumentStats computeDocumentStats(const PieceTable& pt, const std::vector<Cursor>& cursors, size_t lineCount) {
    PaletteDocumentStats st;
    st.bytes = pt.length();
    st.lines = std::max<size_t>(1, lineCount);

    static constexpr size_t kMaxFullScanBytes = 64u * 1024u * 1024u;
    size_t scanned = 0;
    bool inWord = false;
    for (const auto& p : pt.pieces) {
        if (scanned >= kMaxFullScanBytes) break;
        const char* ptr = p.isOriginal ? (pt.origPtr + p.start) : (pt.addBuf.data() + p.start);
        size_t take = std::min(p.len, kMaxFullScanBytes - scanned);
        PaletteStatsDetail::accumulateSpanStats(ptr, take, st.chars, st.words, inWord);
        scanned += take;
    }

    for (const auto& c : cursors) {
        if (!c.hasSelection()) continue;
        st.hasSelection = true;
        size_t s = c.start();
        size_t len = std::min<size_t>(c.end() - s, kMaxFullScanBytes);
        st.selBytes += (c.end() - s);
        std::string sel = pt.getRange(s, len);
        bool selInWord = false;
        PaletteStatsDetail::accumulateSpanStats(sel.data(), sel.size(), st.selChars, st.selWords, selInWord);
    }
    return st;
}

// Linear-time, bounded heading & symbol extractor for @ Command Palette mode.
inline std::vector<PaletteSymbol> extractPaletteSymbols(const PieceTable& pt,
                                                        std::string_view ext,
                                                        size_t maxScanBytes = 1048576,
                                                        size_t maxSymbols = 256) {
    using namespace PaletteEditDetail;
    std::vector<PaletteSymbol> out;
    if (pt.length() == 0 || maxSymbols == 0) return out;

    std::string normExt;
    for (unsigned char c : ext) {
        if (normExt.empty() && c == '.') continue;
        normExt.push_back(static_cast<char>(asciiLower(c)));
    }
    const bool isMarkdown = (normExt == "md" || normExt == "markdown" || normExt == "mdx" ||
                             normExt == "mkd" || normExt == "mdown" || normExt == "rmd" || normExt == "qmd");
    const bool allowMarkdownHeadings = isMarkdown || normExt.empty() || normExt == "txt";

    const size_t scanLen = std::min(pt.length(), maxScanBytes);
    const std::string buf = pt.getRange(0, scanLen);

    auto isIdentStart = [](unsigned char c) noexcept { return isAsciiAlpha(c) || c == '_' || c == '$' || c >= 0x80; };
    auto isIdentCont = [](unsigned char c) noexcept { return isAsciiAlnum(c) || c == '_' || c == '$' || c == ':' || c >= 0x80; };

    auto isModifierWord = [](std::string_view w) noexcept {
        return w == "export" || w == "default" || w == "pub" || w == "public" || w == "private" ||
               w == "protected" || w == "internal" || w == "static" || w == "inline" || w == "constexpr" ||
               w == "consteval" || w == "virtual" || w == "override" || w == "final" || w == "abstract" ||
               w == "async" || w == "unsafe" || w == "extern" || w == "open" || w == "local" ||
               w == "global" || w == "declare" || w == "partial" || w == "sealed";
    };
    auto isControlKeyword = [](std::string_view w) noexcept {
        return w == "if" || w == "for" || w == "while" || w == "switch" || w == "catch" ||
               w == "return" || w == "sizeof" || w == "alignof" || w == "decltype" ||
               w == "else" || w == "do" || w == "case" || w == "new" || w == "delete" || w == "throw";
    };

    bool inFence = false;
    char fenceChar = 0;
    size_t fenceLen = 0;
    bool inBlockComment = false;
    int lineNum = 1;

    for (size_t pos = 0; pos < buf.size() && out.size() < maxSymbols;) {
        size_t eol = pos;
        while (eol < buf.size() && buf[eol] != '\n' && buf[eol] != '\r') ++eol;
        std::string_view rawLine(buf.data() + pos, eol - pos);

        size_t next = eol;
        if (next < buf.size()) {
            if (buf[next] == '\r' && next + 1 < buf.size() && buf[next + 1] == '\n') next += 2;
            else ++next;
        }
        const int curLine = lineNum++;
        pos = next;

        // 1. Markdown fenced code block tracking & ATX headings
        if (allowMarkdownHeadings) {
            size_t p = 0;
            int indentCols = 0;
            while (p < rawLine.size() && (rawLine[p] == ' ' || rawLine[p] == '\t')) {
                indentCols += (rawLine[p] == '\t') ? (4 - (indentCols % 4)) : 1;
                ++p;
            }
            if (indentCols <= 3 && p < rawLine.size() && (rawLine[p] == '`' || rawLine[p] == '~')) {
                char fc = rawLine[p];
                size_t fl = 0;
                while (p + fl < rawLine.size() && rawLine[p + fl] == fc) ++fl;
                if (fl >= 3) {
                    if (!inFence) {
                        inFence = true;
                        fenceChar = fc;
                        fenceLen = fl;
                        continue;
                    } else if (fc == fenceChar && fl >= fenceLen) {
                        inFence = false;
                        fenceChar = 0;
                        fenceLen = 0;
                        continue;
                    }
                }
            }
            if (inFence && isMarkdown) continue;

            if (!inFence && indentCols <= 3 && p < rawLine.size() && rawLine[p] == '#') {
                size_t hashes = 0;
                while (p + hashes < rawLine.size() && rawLine[p + hashes] == '#') ++hashes;
                if (hashes >= 1 && hashes <= 6 && p + hashes < rawLine.size() &&
                    (rawLine[p + hashes] == ' ' || rawLine[p + hashes] == '\t')) {
                    size_t ts = p + hashes;
                    while (ts < rawLine.size() && (rawLine[ts] == ' ' || rawLine[ts] == '\t')) ++ts;
                    size_t te = rawLine.size();
                    while (te > ts && (rawLine[te - 1] == ' ' || rawLine[te - 1] == '\t')) --te;
                    // Strip optional trailing ATX closing ###
                    size_t closeEnd = te;
                    while (closeEnd > ts && rawLine[closeEnd - 1] == '#') --closeEnd;
                    if (closeEnd < te && closeEnd > ts && (rawLine[closeEnd - 1] == ' ' || rawLine[closeEnd - 1] == '\t')) {
                        te = closeEnd;
                        while (te > ts && (rawLine[te - 1] == ' ' || rawLine[te - 1] == '\t')) --te;
                    }
                    if (te > ts) {
                        out.push_back({std::string(rawLine.substr(ts, te - ts)), "H" + std::to_string(hashes), curLine});
                        continue;
                    }
                }
            }
            if (isMarkdown) continue;
        }

        // 2. Code symbol scanning (skipping comments and deeply indented inner statements)
        size_t p = 0;
        int indentCols = 0;
        while (p < rawLine.size() && (rawLine[p] == ' ' || rawLine[p] == '\t')) {
            indentCols += (rawLine[p] == '\t') ? (4 - (indentCols % 4)) : 1;
            ++p;
        }
        if (p >= rawLine.size()) continue;

        // Multi-line /* ... */ block comment state
        if (inBlockComment) {
            size_t closePos = rawLine.find("*/", p);
            if (closePos == std::string_view::npos) continue;
            inBlockComment = false;
            p = closePos + 2;
            while (p < rawLine.size() && (rawLine[p] == ' ' || rawLine[p] == '\t')) ++p;
            if (p >= rawLine.size()) continue;
        }
        if (p + 1 < rawLine.size() && rawLine[p] == '/' && rawLine[p + 1] == '*') {
            size_t closePos = rawLine.find("*/", p + 2);
            if (closePos == std::string_view::npos) {
                inBlockComment = true;
                continue;
            }
            p = closePos + 2;
            while (p < rawLine.size() && (rawLine[p] == ' ' || rawLine[p] == '\t')) ++p;
            if (p >= rawLine.size()) continue;
        }
        if ((p + 1 < rawLine.size() && rawLine[p] == '/' && rawLine[p + 1] == '/') ||
            rawLine[p] == '#' ||
            (p + 1 < rawLine.size() && rawLine[p] == '-' && rawLine[p + 1] == '-')) {
            continue;
        }
        if (indentCols > 12) continue;

        // Strip trailing // line comment
        std::string_view line = rawLine.substr(p);
        size_t slashComment = line.find("//");
        if (slashComment != std::string_view::npos) line = line.substr(0, slashComment);
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.remove_suffix(1);
        if (line.empty()) continue;

        // Skip leading attributes/decorators like #[...] or @decorator
        if (line.front() == '@' || line.front() == '[') continue;

        // Parse leading identifier tokens
        size_t cur = 0;
        auto nextWord = [&]() noexcept -> std::string_view {
            while (cur < line.size() && (line[cur] == ' ' || line[cur] == '\t' || line[cur] == '*')) ++cur;
            // Skip Rust pub(crate) / C++ template<...>
            if (cur < line.size() && line[cur] == '(') {
                int d = 1; ++cur;
                while (cur < line.size() && d > 0) {
                    if (line[cur] == '(') ++d;
                    else if (line[cur] == ')') --d;
                    ++cur;
                }
                while (cur < line.size() && (line[cur] == ' ' || line[cur] == '\t')) ++cur;
            }
            if (cur >= line.size() || !isIdentStart(static_cast<unsigned char>(line[cur]))) return {};
            size_t s = cur++;
            while (cur < line.size() && isIdentCont(static_cast<unsigned char>(line[cur]))) ++cur;
            return line.substr(s, cur - s);
        };

        std::string_view kw = nextWord();
        if (kw == "template" && cur < line.size()) {
            while (cur < line.size() && (line[cur] == ' ' || line[cur] == '\t')) ++cur;
            if (cur < line.size() && line[cur] == '<') {
                int d = 1; ++cur;
                while (cur < line.size() && d > 0) {
                    if (line[cur] == '<') ++d;
                    else if (line[cur] == '>') --d;
                    ++cur;
                }
                kw = nextWord();
            }
        }
        while (!kw.empty() && isModifierWord(kw)) {
            kw = nextWord();
        }
        if (kw.empty() || isControlKeyword(kw)) continue;

        auto matchDeclKeyword = [](std::string_view w) noexcept -> const char* {
            if (w == "class") return "class";
            if (w == "struct") return "struct";
            if (w == "enum") return "enum";
            if (w == "interface" || w == "protocol") return "interface";
            if (w == "trait") return "trait";
            if (w == "namespace" || w == "module" || w == "mod" || w == "package") return "module";
            if (w == "impl" || w == "extension") return "impl";
            if (w == "type") return "type";
            if (w == "fn" || w == "func" || w == "function" || w == "def" || w == "sub" || w == "proc") return "fn";
            return nullptr;
        };

        if (const char* kind = matchDeclKeyword(kw)) {
            // Handle Go receiver: func (r *Receiver) MethodName(...)
            while (cur < line.size() && (line[cur] == ' ' || line[cur] == '\t')) ++cur;
            if (kw == "func" && cur < line.size() && line[cur] == '(') {
                int d = 1; ++cur;
                while (cur < line.size() && d > 0) {
                    if (line[cur] == '(') ++d;
                    else if (line[cur] == ')') --d;
                    ++cur;
                }
            }
            // Handle Rust impl<T> Type
            if (kw == "impl" && cur < line.size() && line[cur] == '<') {
                int d = 1; ++cur;
                while (cur < line.size() && d > 0) {
                    if (line[cur] == '<') ++d;
                    else if (line[cur] == '>') --d;
                    ++cur;
                }
            }
            std::string_view name = nextWord();
            if (kw == "enum" && (name == "class" || name == "struct")) name = nextWord();
            if (!name.empty() && !isControlKeyword(name)) {
                // Reject forward declarations ending in ';' (e.g. "class Foo;")
                if (line.back() == ';' && kw != "type" && kw != "module" && kw != "mod" && kw != "package") continue;
                out.push_back({std::string(name), kind, curLine});
                continue;
            }
        }

        // C / C++ / Java / C# / Dart function or method definition ending with '{'
        if (line.back() == '{' && line.find('=') == std::string_view::npos) {
            size_t paren = line.find('(');
            if (paren != std::string_view::npos && paren > 0) {
                size_t ne = paren;
                while (ne > 0 && (line[ne - 1] == ' ' || line[ne - 1] == '\t')) --ne;
                size_t ns = ne;
                while (ns > 0 && (isIdentCont(static_cast<unsigned char>(line[ns - 1])) || line[ns - 1] == '~')) --ns;
                if (ne > ns) {
                    std::string_view fnName = line.substr(ns, ne - ns);
                    // Must either be preceded by a return type or be a C++ constructor/destructor (ClassName::ClassName or top-level)
                    size_t before = ns;
                    while (before > 0 && (line[before - 1] == ' ' || line[before - 1] == '\t' ||
                                          line[before - 1] == '*' || line[before - 1] == '&')) {
                        --before;
                    }
                    if (!isControlKeyword(fnName) && (before > 0 || fnName.find("::") != std::string_view::npos)) {
                        out.push_back({std::string(fnName), "fn", curLine});
                    }
                }
            }
        }
    }

    return out;
}

namespace PaletteSvgDetail {
inline size_t findCaseInsensitive(std::string_view hay, std::string_view needle, size_t from = 0) noexcept {
    if (needle.empty() || hay.size() < needle.size()) return std::string_view::npos;
    for (size_t i = from; i + needle.size() <= hay.size(); ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (PaletteEditDetail::asciiLower(static_cast<unsigned char>(hay[i + j])) !=
                PaletteEditDetail::asciiLower(static_cast<unsigned char>(needle[j]))) {
                match = false;
                break;
            }
        }
        if (match) return i;
    }
    return std::string_view::npos;
}

inline std::string extractBalancedSvgAt(std::string_view html, size_t openPos) {
    if (openPos == std::string_view::npos || openPos + 4 > html.size()) return "";
    int depth = 0;
    size_t pos = openPos;
    while (pos < html.size()) {
        size_t nextOpen = findCaseInsensitive(html, "<svg", pos);
        size_t nextClose = findCaseInsensitive(html, "</svg>", pos);
        if (nextClose == std::string_view::npos) return "";
        if (nextOpen != std::string_view::npos && nextOpen < nextClose) {
            char after = (nextOpen + 4 < html.size()) ? html[nextOpen + 4] : '>';
            if (after == ' ' || after == '\t' || after == '\r' || after == '\n' || after == '>' || after == '/') {
                ++depth;
            }
            pos = nextOpen + 4;
        } else {
            --depth;
            pos = nextClose + 6;
            if (depth <= 0) {
                return std::string(html.substr(openPos, pos - openPos));
            }
        }
    }
    return "";
}
} // namespace PaletteSvgDetail

// Extracts rendered Mermaid diagram SVG first (skipping inline KaTeX radical SVGs), else first standalone/inline <svg>.
inline std::string extractPreviewSvg(std::string_view renderedHtml, std::string_view rawBuffer = {}) {
    using namespace PaletteSvgDetail;
    // 1. Prefer Pele / Mermaid diagram SVG (<svg class="pele" ... or inside .pele-diagram)
    size_t peleSvg = findCaseInsensitive(renderedHtml, "<svg class=\"pele\"");
    if (peleSvg != std::string_view::npos) {
        std::string s = extractBalancedSvgAt(renderedHtml, peleSvg);
        if (!s.empty()) return s;
    }
    size_t peleDiv = findCaseInsensitive(renderedHtml, "pele-diagram");
    if (peleDiv != std::string_view::npos) {
        size_t svgInPele = findCaseInsensitive(renderedHtml, "<svg", peleDiv);
        if (svgInPele != std::string_view::npos) {
            std::string s = extractBalancedSvgAt(renderedHtml, svgInPele);
            if (!s.empty()) return s;
        }
    }
    // 2. General <svg> in raw buffer (e.g. editing an .svg or .html file directly)
    for (std::string_view src : {rawBuffer, renderedHtml}) {
        size_t pos = 0;
        while ((pos = findCaseInsensitive(src, "<svg", pos)) != std::string_view::npos) {
            char after = (pos + 4 < src.size()) ? src[pos + 4] : '>';
            if (after == ' ' || after == '\t' || after == '\r' || after == '\n' || after == '>') {
                std::string s = extractBalancedSvgAt(src, pos);
                if (!s.empty()) return s;
            }
            pos += 4;
        }
    }
    return "";
}

// Produces a clean standalone .html document from MiuPreview::renderPreview().fullHtml for browser viewing.
inline std::string makeStandaloneExportHtml(std::string_view previewFullHtml) {
    std::string html(previewFullHtml);
    // 1. Remove embedded WebView Content-Security-Policy meta tag so external/relative images work in browsers
    size_t cspPos = PaletteSvgDetail::findCaseInsensitive(html, "<meta http-equiv=\"Content-Security-Policy\"");
    if (cspPos != std::string_view::npos) {
        size_t cspEnd = html.find('>', cspPos);
        if (cspEnd != std::string::npos) html.erase(cspPos, cspEnd - cspPos + 1);
    }
    // 2. Remove internal WebView scrollbar/IPC <script nonce=...> block at end of body
    size_t scriptPos = PaletteSvgDetail::findCaseInsensitive(html, "<script nonce=\"");
    if (scriptPos != std::string_view::npos) {
        size_t scriptEnd = PaletteSvgDetail::findCaseInsensitive(html, "</script>", scriptPos);
        if (scriptEnd != std::string_view::npos) html.erase(scriptPos, scriptEnd - scriptPos + 9);
    }
    // 3. Restore standard browser scrollbars before </head>
    static constexpr std::string_view kRestoreScroll =
        "<style>html,body{scrollbar-width:auto!important;overflow:auto!important}"
        "html::-webkit-scrollbar,body::-webkit-scrollbar{display:initial!important;width:auto!important;height:auto!important}</style>";
    size_t headEnd = PaletteSvgDetail::findCaseInsensitive(html, "</head>");
    if (headEnd != std::string_view::npos) {
        html.insert(headEnd, kRestoreScroll);
    }
    return html;
}

} // namespace MiuCore
