#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>

// UI-independent, bounded command search. Never reads the document.
namespace MiuCore {
enum class CommandId : int {
    None = 0, NewFile = 1, Open = 2, Save = 3, SaveAs = 4, Undo = 5, Redo = 6,
    Cut = 7, Copy = 8, Paste = 9, SelectAll = 10, Find = 11, Replace = 12,
    GoToLine = 13, WordWrap = 14, Preview = 15, Comment = 16, Uppercase = 17,
    Lowercase = 18, JoinLines = 19, TrimWhitespace = 20, ZoomIn = 21,
    ZoomOut = 22, ZoomReset = 23, Help = 24 // Stable JNI IDs; append new IDs.
};
enum CommandRequirement : unsigned { Always = 0, NeedsUndo = 1, NeedsRedo = 2, NeedsSelection = 4 };
struct CommandDescriptor {
    CommandId id;
    const char* label; // Apple localization key and English fallback.
    const char* japanese;
    const char* androidKey;
    const char* aliases;
    const char* windowsShortcut;
    const char* appleShortcut;
    unsigned requirements;
};
inline constexpr std::array<CommandDescriptor, 24> commandCatalog{{
    {CommandId::NewFile,"New","\346\226\260\350\246\217\343\203\225\343\202\241\343\202\244\343\203\253","toolbar_new","new file document \346\226\260\350\246\217","Ctrl+N","\342\214\230N",Always},
    {CommandId::Open,"Open...","\351\226\213\343\201\217\342\200\246","toolbar_open","open file \351\226\213\343\201\217","Ctrl+O","\342\214\230O",Always},
    {CommandId::Save,"Save","\344\277\235\345\255\230","toolbar_save","save file \344\277\235\345\255\230","Ctrl+S","\342\214\230S",Always},
    {CommandId::SaveAs,"Save As...","\345\220\215\345\211\215\343\202\222\344\273\230\343\201\221\343\201\246\344\277\235\345\255\230\342\200\246","toolbar_save_as","save as export \345\210\245\345\220\215 \344\277\235\345\255\230","Ctrl+Shift+S","\342\207\247\342\214\230S",Always},
    {CommandId::Undo,"Undo","\345\205\203\343\201\253\346\210\273\343\201\231","toolbar_undo","undo \345\205\203\343\201\253\346\210\273\343\201\231","Ctrl+Z","\342\214\230Z",NeedsUndo},
    {CommandId::Redo,"Redo","\343\202\204\343\202\212\347\233\264\343\201\227","toolbar_redo","redo \343\202\204\343\202\212\347\233\264\343\201\227","Ctrl+Y","\342\207\247\342\214\230Z",NeedsRedo},
    {CommandId::Cut,"Cut","\345\210\207\343\202\212\345\217\226\343\202\212","toolbar_cut","cut clipboard \345\210\207\343\202\212\345\217\226\343\202\212","Ctrl+X","\342\214\230X",Always},
    {CommandId::Copy,"Copy","\343\202\263\343\203\224\343\203\274","toolbar_copy","copy clipboard \343\202\263\343\203\224\343\203\274","Ctrl+C","\342\214\230C",Always},
    {CommandId::Paste,"Paste","\350\262\274\343\202\212\344\273\230\343\201\221","toolbar_paste","paste clipboard \350\262\274\343\202\212\344\273\230\343\201\221","Ctrl+V","\342\214\230V",Always},
    {CommandId::SelectAll,"Select All","\343\201\231\343\201\271\343\201\246\351\201\270\346\212\236","toolbar_select_all","select all \345\205\250\351\201\270\346\212\236","Ctrl+A","\342\214\230A",Always},
    {CommandId::Find,"Find...","\346\244\234\347\264\242\342\200\246","toolbar_find","find search \346\244\234\347\264\242","Ctrl+F","\342\214\230F",Always},
    {CommandId::Replace,"Replace...","\347\275\256\346\217\233\342\200\246","toolbar_replace","replace \346\244\234\347\264\242 \347\275\256\346\217\233","Ctrl+H","\342\214\245\342\214\230F",Always},
    {CommandId::GoToLine,"Go to Line...","\346\214\207\345\256\232\350\241\214\343\201\270\347\247\273\345\213\225\342\200\246","toolbar_goto","goto line jump \350\241\214 \347\247\273\345\213\225","Ctrl+G","\342\214\230G",Always},
    {CommandId::WordWrap,"Word Wrap","\346\212\230\343\202\212\350\277\224\343\201\227","menu_word_wrap","toggle word wrap \346\212\230\343\202\212\350\277\224\343\201\227","Alt+Z","\342\214\245Z",Always},
    {CommandId::Preview,"Live Preview","\343\203\251\343\202\244\343\203\226\343\203\227\343\203\254\343\203\223\343\203\245\343\203\274","menu_live_preview","toggle live preview markdown \343\203\227\343\203\254\343\203\223\343\203\245\343\203\274","Alt+P","\342\214\245P",Always},
    {CommandId::Comment,"Toggle Comment","\343\202\263\343\203\241\343\203\263\343\203\210\345\210\207\346\233\277","menu_toggle_comment","toggle comment \343\202\263\343\203\241\343\203\263\343\203\210","Ctrl+/","\342\214\230/",Always},
    {CommandId::Uppercase,"Uppercase","\345\244\247\346\226\207\345\255\227\343\201\253\345\244\211\346\217\233","palette_uppercase","uppercase upper case \345\244\247\346\226\207\345\255\227","Ctrl+U","\342\214\230U",NeedsSelection},
    {CommandId::Lowercase,"Lowercase","\345\260\217\346\226\207\345\255\227\343\201\253\345\244\211\346\217\233","palette_lowercase","lowercase lower case \345\260\217\346\226\207\345\255\227","Ctrl+Shift+U","\342\207\247\342\214\230U",NeedsSelection},
    {CommandId::JoinLines,"Join Lines","\350\241\214\343\202\222\347\265\220\345\220\210","palette_join_lines","join lines jl \350\241\214\347\265\220\345\220\210","","",Always},
    {CommandId::TrimWhitespace,"Trim Trailing Whitespace","\350\241\214\346\234\253\343\201\256\347\251\272\347\231\275\343\202\222\345\211\212\351\231\244","palette_trim_whitespace","trim trailing whitespace strip trailing white space ttw stws \350\241\214\346\234\253 \347\251\272\347\231\275 \345\211\212\351\231\244","","",Always},
    {CommandId::ZoomIn,"Zoom In","\346\213\241\345\244\247","palette_zoom_in","zoom in font \346\213\241\345\244\247","Ctrl++","\342\214\230+",Always},
    {CommandId::ZoomOut,"Zoom Out","\347\270\256\345\260\217","palette_zoom_out","zoom out font \347\270\256\345\260\217","Ctrl+-","\342\214\230-",Always},
    {CommandId::ZoomReset,"Reset Zoom","\346\213\241\345\244\247\347\216\207\343\202\222\343\203\252\343\202\273\343\203\203\343\203\210","palette_zoom_reset","reset zoom font \343\203\252\343\202\273\343\203\203\343\203\210","Ctrl+0","\342\214\230""0",Always},
    {CommandId::Help,"Help","\343\203\230\343\203\253\343\203\227","toolbar_help","help shortcuts \343\203\230\343\203\253\343\203\227 \343\202\267\343\203\247\343\203\274\343\203\210\343\202\253\343\203\203\343\203\210","F1","F1",Always}
}};
inline constexpr size_t commandCount = commandCatalog.size();
inline const CommandDescriptor* commandDescriptor(CommandId id) {
    for (const auto& c : commandCatalog) if (c.id == id) return &c;
    return nullptr;
}

namespace PaletteDetail {
struct Text {
    std::array<uint32_t, 256> chars{};
    std::array<uint16_t, 256> utf16Offsets{};
    size_t size = 0;
    explicit Text(std::string_view s) {
        uint16_t utf16 = 0;
        for (size_t i = 0; i < s.size() && size < chars.size();) {
            utf16Offsets[size] = utf16;
            unsigned char c = static_cast<unsigned char>(s[i++]);
            uint32_t cp = c;
            int more = c < 0x80 ? 0 : (c >= 0xc2 && c <= 0xdf ? 1 : (c >= 0xe0 && c <= 0xef ? 2 : (c >= 0xf0 && c <= 0xf4 ? 3 : -1)));
            if (more < 0) { chars[size++] = 0xfffd; ++utf16; continue; }
            if (more) {
                cp &= (1u << (6 - more)) - 1;
                bool valid = i + static_cast<size_t>(more) <= s.size();
                for (int j = 0; valid && j < more; ++j) {
                    unsigned char next = static_cast<unsigned char>(s[i + j]);
                    if ((next & 0xc0) != 0x80) valid = false;
                    else cp = (cp << 6) | (next & 63);
                }
                if (!valid) cp = 0xfffd;
                else {
                    i += more;
                    if ((more == 1 && cp < 0x80) || (more == 2 && cp < 0x800) ||
                        (more == 3 && cp < 0x10000) || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) cp = 0xfffd;
                }
            }
            chars[size++] = cp;
            utf16 += cp > 0xffff ? 2 : 1;
        }
    }
};
inline uint32_t fold(uint32_t c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; }
inline bool separator(uint32_t c) { return c == ' ' || c == '_' || c == '-' || c == '/' || c == '.'; }
inline int score(const Text& query, const Text& text, uint64_t* mask) {
    if (mask) *mask = 0;
    if (!query.size) return 0;
    size_t q = 0, previous = 0;
    int score = 0;
    uint64_t matched = 0;
    for (size_t i = 0; i < text.size && q < query.size; ++i) {
        if (fold(text.chars[i]) != fold(query.chars[q])) continue;
        bool boundary = i == 0 || separator(text.chars[i - 1]) ||
            (text.chars[i] >= 'A' && text.chars[i] <= 'Z' && text.chars[i - 1] >= 'a' && text.chars[i - 1] <= 'z');
        score += 20 + (boundary ? 30 : 0) + (q && i == previous + 1 ? 18 : 0);
        size_t offset = text.utf16Offsets[i];
        if (offset < 64) matched |= uint64_t{1} << offset;
        if (text.chars[i] > 0xffff && offset + 1 < 64) matched |= uint64_t{1} << (offset + 1);
        previous = i;
        ++q;
    }
    if (q != query.size) return -1;
    if (mask) *mask = matched;
    return std::max(0, score + (query.size == text.size ? 100 : 0) - static_cast<int>(text.size - query.size));
}
}
inline int scoreFuzzyCommand(std::string_view query, std::string_view label,
                            std::string_view aliases, uint32_t* outMatchMask = nullptr) {
    PaletteDetail::Text q(query);
    uint64_t mask = 0;
    int labelScore = PaletteDetail::score(q, PaletteDetail::Text(label), &mask);
    int aliasScore = PaletteDetail::score(q, PaletteDetail::Text(aliases), nullptr);
    if (outMatchMask) *outMatchMask = static_cast<uint32_t>(mask);
    return std::max(labelScore, aliasScore);
}

enum class PaletteMode { Commands, Line, Symbols, InvalidLine };
struct PaletteResult { CommandId id = CommandId::None; int score = 0; uint64_t matchMask = 0; };
struct CommandPalette {
    static constexpr size_t maxQueryBytes = 256;
    std::array<std::string, commandCount> labels;
    std::array<PaletteResult, commandCount> results{};
    std::array<CommandId, 10> recent{};
    size_t count = 0, selected = 0;
    unsigned available = NeedsUndo | NeedsRedo | NeedsSelection;
    PaletteMode mode = PaletteMode::Commands;
    int line = 0;
    std::string query;
    CommandPalette() { for (size_t i = 0; i < commandCount; ++i) labels[i] = commandCatalog[i].label; }
    const std::string& label(CommandId id) const {
        for (size_t i = 0; i < commandCount; ++i) if (commandCatalog[i].id == id) return labels[i];
        static const std::string empty;
        return empty;
    }
    bool enabled(const CommandDescriptor& c) const { return (available & c.requirements) == c.requirements; }
    void remember(CommandId id) {
        if (!commandDescriptor(id)) return;
        auto end = std::find(recent.begin(), recent.end(), id);
        size_t pos = end == recent.end() ? recent.size() - 1 : static_cast<size_t>(end - recent.begin());
        for (; pos > 0; --pos) recent[pos] = recent[pos - 1];
        recent[0] = id;
    }
    void search(std::string_view input) {
        // Truncate on a UTF-8 boundary. UI fields also enforce a length limit.
        size_t len = std::min(input.size(), maxQueryBytes);
        while (len && len < input.size() && (static_cast<unsigned char>(input[len]) & 0xc0) == 0x80) --len;
        query.assign(input.substr(0, len));
        std::string_view q(query);
        while (!q.empty() && q.front() == ' ') q.remove_prefix(1);
        while (!q.empty() && q.back() == ' ') q.remove_suffix(1);
        selected = count = 0; line = 0; mode = PaletteMode::Commands;
        if (!q.empty() && q.front() == '@') { mode = PaletteMode::Symbols; return; }
        if (!q.empty() && (q.front() == ':' || (q.front() >= '0' && q.front() <= '9'))) {
            mode = PaletteMode::InvalidLine;
            if (q.front() == ':') q.remove_prefix(1);
            if (q.empty()) return;
            for (char c : q) {
                if (c < '0' || c > '9' || line > (std::numeric_limits<int>::max() - (c - '0')) / 10) { line = 0; return; }
                line = line * 10 + c - '0';
            }
            if (line <= 0) return;
            mode = PaletteMode::Line; results[count++] = {CommandId::GoToLine, 0, 0}; return;
        }
        if (!q.empty() && q.front() == '>') { q.remove_prefix(1); while (!q.empty() && q.front() == ' ') q.remove_prefix(1); }
        PaletteDetail::Text needle(q);
        for (size_t i = 0; i < commandCount; ++i) {
            const auto& c = commandCatalog[i];
            if (!enabled(c)) continue;
            uint64_t mask = 0;
            int score = PaletteDetail::score(needle, PaletteDetail::Text(labels[i]), &mask);
            if (q.empty()) {
                auto it = std::find(recent.begin(), recent.end(), c.id);
                score = it == recent.end() ? 0 : 1000 - static_cast<int>(it - recent.begin());
            } else {
                score = std::max(score, PaletteDetail::score(needle, PaletteDetail::Text(c.label), nullptr));
                score = std::max(score, PaletteDetail::score(needle, PaletteDetail::Text(c.aliases), nullptr));
                score = std::max(score, PaletteDetail::score(needle, PaletteDetail::Text(c.japanese), nullptr));
                if (score < 0) continue;
            }
            results[count++] = {c.id, score, mask};
        }
        // Insertion sort keeps catalog order for ties and needs no heap allocation.
        for (size_t i = 1; i < count; ++i) {
            auto value = results[i]; size_t j = i;
            while (j && results[j - 1].score < value.score) { results[j] = results[j - 1]; --j; }
            results[j] = value;
        }
    }
    void move(int delta) {
        if (!count) return;
        auto next = static_cast<long long>(selected) + delta;
        selected = static_cast<size_t>(std::clamp(next, 0LL, static_cast<long long>(count - 1)));
    }
    CommandId current() const { return selected < count ? results[selected].id : CommandId::None; }
    size_t firstVisible(size_t rows = 8) const { return rows && selected >= rows ? selected - rows + 1 : 0; }
};
inline void rankCommandsForPalette(CommandPalette& palette, std::string_view query) { palette.search(query); }

inline std::string transformPaletteLines(std::string_view input, bool join) {
    if (join) {
        size_t first = input.find_first_of("\r\n");
        if (first == std::string_view::npos) return std::string(input);
        size_t after = first + 1;
        if (input[first] == '\r' && after < input.size() && input[after] == '\n') ++after;
        if (after == input.size()) return std::string(input);
    }
    std::string out; out.reserve(input.size());
    for (size_t start = 0; start < input.size();) {
        size_t end = input.find_first_of("\r\n", start);
        if (end == std::string_view::npos) end = input.size();
        size_t next = end;
        if (next < input.size()) { if (input[next++] == '\r' && next < input.size() && input[next] == '\n') ++next; }
        size_t trimmed = end;
        while (trimmed > start && (input[trimmed - 1] == ' ' || input[trimmed - 1] == '\t')) --trimmed;
        if (join && !out.empty()) while (start < trimmed && (input[start] == ' ' || input[start] == '\t')) ++start;
        out.append(input.substr(start, trimmed - start));
        if (join && next < input.size()) { if (!out.empty() && out.back() != ' ') out += ' '; }
        else out.append(input.substr(end, next - end));
        start = next;
    }
    return out;
}
} // namespace MiuCore
