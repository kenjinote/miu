#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

// UI-independent, bounded command, language-mode, and symbol search.
// Command/line/language search never reads the document; @symbol search uses bounded pre-extracted symbols.
namespace MiuCore {

enum class CommandId : int {
    None = 0,
    NewFile = 1,
    Open = 2,
    Save = 3,
    SaveAs = 4,
    Undo = 5,
    Redo = 6,
    Cut = 7,
    Copy = 8,
    Paste = 9,
    SelectAll = 10,
    Find = 11,
    Replace = 12,
    GoToLine = 13,
    WordWrap = 14,
    Preview = 15,
    Comment = 16,
    Uppercase = 17,
    Lowercase = 18,
    JoinLines = 19,
    TrimWhitespace = 20,
    ZoomIn = 21,
    ZoomOut = 22,
    ZoomReset = 23,
    Help = 24,
    // Appended stable IDs (25..96)
    DeleteLine = 25,
    DuplicateLineUp = 26,
    DuplicateLineDown = 27,
    MoveLineUp = 28,
    MoveLineDown = 29,
    IndentLine = 30,
    OutdentLine = 31,
    EmmetExpand = 32,
    SelectNextOccurrence = 33,
    AddCursorAbove = 34,
    AddCursorBelow = 35,
    SelectLine = 36,
    SelectWord = 37,
    SingleCursor = 38,
    GoToBracket = 39,
    GoToTop = 40,
    GoToBottom = 41,
    FindNext = 42,
    FindPrevious = 43,
    ToggleAlwaysOnTop = 44,
    ToggleFullScreen = 45,
    ToggleOverwriteMode = 46,
    ReloadFromDisk = 47,
    ClearRecentFiles = 48,
    SortLinesAsc = 49,
    SortLinesDesc = 50,
    SortLinesNatural = 51,
    UniqueLines = 52,
    DeleteEmptyLines = 53,
    CollapseBlankLines = 54,
    ReverseLines = 55,
    InsertLineNumbers = 56,
    TitleCase = 57,
    SnakeCase = 58,
    CamelCase = 59,
    KebabCase = 60,
    FullwidthToHalfwidth = 61,
    HalfwidthToFullwidth = 62,
    TabsToSpaces = 63,
    SpacesToTabs = 64,
    QuoteLines = 65,
    WrapCodeFence = 66,
    ChangeLanguageMode = 67,
    GoToSymbol = 68,
    LineEndingLF = 69,
    LineEndingCRLF = 70,
    LineEndingCR = 71,
    EncodingUtf8 = 72,
    EncodingUtf8Bom = 73,
    EncodingUtf16LE = 74,
    EncodingUtf16BE = 75,
    EncodingShiftJis = 76,
    ReopenWithUtf8 = 77,
    ReopenWithShiftJis = 78,
    JsonFormat = 79,
    JsonMinify = 80,
    Base64Encode = 81,
    Base64Decode = 82,
    UrlEncode = 83,
    UrlDecode = 84,
    HtmlEscape = 85,
    HtmlUnescape = 86,
    InsertTimestamp = 87,
    InsertIsoTimestamp = 88,
    InsertUuid = 89,
    DocumentStats = 90,
    CopyFilePath = 91,
    RevealInFolder = 92,
    ToggleTheme = 93,
    ThemeSystem = 94,
    ExportPreviewHtml = 95,
    CopyPreviewSvg = 96
};

enum CommandRequirement : unsigned {
    Always = 0,
    NeedsUndo = 1u << 0,
    NeedsRedo = 1u << 1,
    NeedsSelection = 1u << 2,
    NeedsMultiCursor = 1u << 3,
    NeedsFileOnDisk = 1u << 4,
    NeedsDesktopWindow = 1u << 5,
    NeedsDesktopFileManager = 1u << 6
};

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

inline constexpr std::array<CommandDescriptor, 96> commandCatalog{{
    {CommandId::NewFile, "New", "\346\226\260\350\246\217\343\203\225\343\202\241\343\202\244\343\203\253", "toolbar_new", "new file document \346\226\260\350\246\217", "Ctrl+N", "\342\214\230N", Always},
    {CommandId::Open, "Open...", "\351\226\213\343\201\217\342\200\246", "toolbar_open", "open file \351\226\213\343\201\217", "Ctrl+O", "\342\214\230O", Always},
    {CommandId::Save, "Save", "\344\277\235\345\255\230", "toolbar_save", "save file \344\277\235\345\255\230", "Ctrl+S", "\342\214\230S", Always},
    {CommandId::SaveAs, "Save As...", "\345\220\215\345\211\215\343\202\222\344\273\230\343\201\221\343\201\246\344\277\235\345\255\230\342\200\246", "toolbar_save_as", "save as export \345\210\245\345\220\215 \344\277\235\345\255\230", "Ctrl+Shift+S", "\342\207\247\342\214\230S", Always},
    {CommandId::Undo, "Undo", "\345\205\203\343\201\253\346\210\273\343\201\231", "toolbar_undo", "undo \345\205\203\343\201\253\346\210\273\343\201\231", "Ctrl+Z", "\342\214\230Z", NeedsUndo},
    {CommandId::Redo, "Redo", "\343\202\204\343\202\212\347\233\264\343\201\227", "toolbar_redo", "redo \343\202\204\343\202\212\347\233\264\343\201\227", "Ctrl+Y", "\342\207\247\342\214\230Z", NeedsRedo},
    {CommandId::Cut, "Cut", "\345\210\207\343\202\212\345\217\226\343\202\212", "toolbar_cut", "cut clipboard \345\210\207\343\202\212\345\217\226\343\202\212", "Ctrl+X", "\342\214\230X", Always},
    {CommandId::Copy, "Copy", "\343\202\263\343\203\224\343\203\274", "toolbar_copy", "copy clipboard \343\202\263\343\203\224\343\203\274", "Ctrl+C", "\342\214\230C", Always},
    {CommandId::Paste, "Paste", "\350\262\274\343\202\212\344\273\230\343\201\221", "toolbar_paste", "paste clipboard \350\262\274\343\202\212\344\273\230\343\201\221", "Ctrl+V", "\342\214\230V", Always},
    {CommandId::SelectAll, "Select All", "\343\201\231\343\201\271\343\201\246\351\201\270\346\212\236", "toolbar_select_all", "select all \345\205\250\351\201\270\346\212\236", "Ctrl+A", "\342\214\230A", Always},
    {CommandId::Find, "Find...", "\346\244\234\347\264\242\342\200\246", "toolbar_find", "find search \346\244\234\347\264\242", "Ctrl+F", "\342\214\230F", Always},
    {CommandId::Replace, "Replace...", "\347\275\256\346\217\233\342\200\246", "toolbar_replace", "replace \346\244\234\347\264\242 \347\275\256\346\217\233", "Ctrl+H", "\342\214\245\342\214\230F", Always},
    {CommandId::GoToLine, "Go to Line...", "\346\214\207\345\256\232\350\241\214\343\201\270\347\247\273\345\213\225\342\200\246", "toolbar_goto", "goto line jump \350\241\214 \347\247\273\345\213\225", "Ctrl+G", "\342\214\230G", Always},
    {CommandId::WordWrap, "Word Wrap", "\346\212\230\343\202\212\350\277\224\343\201\227", "menu_word_wrap", "toggle word wrap \346\212\230\343\202\212\350\277\224\343\201\227", "Alt+Z", "\342\214\245Z", Always},
    {CommandId::Preview, "Live Preview", "\343\203\251\343\202\244\343\203\226\343\203\227\343\203\254\343\203\223\343\203\245\343\203\274", "menu_live_preview", "toggle live preview markdown \343\203\227\343\203\254\343\203\223\343\203\245\343\203\274", "Alt+P", "\342\214\245P", Always},
    {CommandId::Comment, "Toggle Comment", "\343\202\263\343\203\241\343\203\263\343\203\210\345\210\207\346\233\277", "menu_toggle_comment", "toggle comment \343\202\263\343\203\241\343\203\263\343\203\210", "Ctrl+/", "\342\214\230/", Always},
    {CommandId::Uppercase, "Uppercase", "\345\244\247\346\226\207\345\255\227\343\201\253\345\244\211\346\217\233", "palette_uppercase", "uppercase upper case \345\244\247\346\226\207\345\255\227", "Ctrl+U", "\342\214\230U", NeedsSelection},
    {CommandId::Lowercase, "Lowercase", "\345\260\217\346\226\207\345\255\227\343\201\253\345\244\211\346\217\233", "palette_lowercase", "lowercase lower case \345\260\217\346\226\207\345\255\227", "Ctrl+Shift+U", "\342\207\247\342\214\230U", NeedsSelection},
    {CommandId::JoinLines, "Join Lines", "\350\241\214\343\202\222\347\265\220\345\220\210", "palette_join_lines", "join lines jl \350\241\214\347\265\220\345\220\210", "", "", Always},
    {CommandId::TrimWhitespace, "Trim Trailing Whitespace", "\350\241\214\346\234\253\343\201\256\347\251\272\347\231\275\343\202\222\345\211\212\351\231\244", "palette_trim_whitespace", "trim trailing whitespace strip trailing white space ttw stws \350\241\214\346\234\253 \347\251\272\347\231\275 \345\211\212\351\231\244", "", "", Always},
    {CommandId::ZoomIn, "Zoom In", "\346\213\241\345\244\247", "palette_zoom_in", "zoom in font \346\213\241\345\244\247", "Ctrl++", "\342\214\230+", Always},
    {CommandId::ZoomOut, "Zoom Out", "\347\270\256\345\260\217", "palette_zoom_out", "zoom out font \347\270\256\345\260\217", "Ctrl+-", "\342\214\230-", Always},
    {CommandId::ZoomReset, "Reset Zoom", "\346\213\241\345\244\247\347\216\207\343\202\222\343\203\252\343\202\273\343\203\203\343\203\210", "palette_zoom_reset", "reset zoom font \343\203\252\343\202\273\343\203\203\343\203\210", "Ctrl+0", "\342\214\230" "0", Always},
    {CommandId::Help, "Help", "\343\203\230\343\203\253\343\203\227", "toolbar_help", "help shortcuts \343\203\230\343\203\253\343\203\227 \343\202\267\343\203\247\343\203\274\343\203\210\343\202\253\343\203\203\343\203\210", "F1", "F1", Always},

    // Existing editor capabilities newly exposed in Command Palette
    {CommandId::DeleteLine, "Delete Line", "\350\241\214\343\202\222\345\211\212\351\231\244", "palette_delete_line", "delete line remove line \350\241\214\345\211\212\351\231\244 \344\270\200\350\241\214\345\211\212\351\231\244", "Ctrl+Shift+K", "\342\207\247\342\214\230K", Always},
    {CommandId::DuplicateLineUp, "Duplicate Line Up", "\350\241\214\343\202\222\344\270\212\343\201\253\350\244\207\350\243\275", "palette_dup_line_up", "duplicate copy line up \350\241\214\350\244\207\350\243\275 \344\270\212\343\201\253\350\244\207\350\243\275 \350\241\214\343\202\263\343\203\224\343\203\274", "Alt+Shift+Up", "\342\207\247\342\214\245\342\206\221", Always},
    {CommandId::DuplicateLineDown, "Duplicate Line Down", "\350\241\214\343\202\222\344\270\213\343\201\253\350\244\207\350\243\275", "palette_dup_line_down", "duplicate copy line down \350\241\214\350\244\207\350\243\275 \344\270\213\343\201\253\350\244\207\350\243\275 \350\241\214\343\202\263\343\203\224\343\203\274", "Alt+Shift+Down", "\342\207\247\342\214\245\342\206\223", Always},
    {CommandId::MoveLineUp, "Move Line Up", "\350\241\214\343\202\222\344\270\212\343\201\253\347\247\273\345\213\225", "palette_move_line_up", "move line up swap \350\241\214\347\247\273\345\213\225 \344\270\212\343\201\253\347\247\273\345\213\225", "Alt+Up", "\342\214\245\342\206\221", Always},
    {CommandId::MoveLineDown, "Move Line Down", "\350\241\214\343\202\222\344\270\213\343\201\253\347\247\273\345\213\225", "palette_move_line_down", "move line down swap \350\241\214\347\247\273\345\213\225 \344\270\213\343\201\253\347\247\273\345\213\225", "Alt+Down", "\342\214\245\342\206\223", Always},
    {CommandId::IndentLine, "Indent Line", "\343\202\244\343\203\263\343\203\207\343\203\263\343\203\210\343\202\222\345\242\227\343\202\204\343\201\231", "palette_indent_line", "indent line shift right \343\202\244\343\203\263\343\203\207\343\203\263\343\203\210 \345\255\227\344\270\213\343\201\222", "Tab", "\342\207\245", Always},
    {CommandId::OutdentLine, "Outdent Line", "\343\202\244\343\203\263\343\203\207\343\203\263\343\203\210\343\202\222\346\270\233\343\202\211\343\201\231", "palette_outdent_line", "outdent unindent dedent shift left \351\200\206\343\202\244\343\203\263\343\203\207\343\203\263\343\203\210 \345\255\227\344\270\212\343\201\222", "Shift+Tab", "\342\207\247\342\207\245", Always},
    {CommandId::EmmetExpand, "Emmet: Expand Abbreviation", "Emmet: \347\234\201\347\225\245\350\250\230\346\263\225\343\202\222\345\261\225\351\226\213", "palette_emmet_expand", "emmet expand html css abbreviation \345\261\225\351\226\213", "Tab", "\342\207\245", Always},
    {CommandId::SelectNextOccurrence, "Add Next Occurrence", "\346\254\241\343\201\256\345\220\214\343\201\230\346\226\207\345\255\227\345\210\227\343\202\222\351\201\270\346\212\236\343\201\253\350\277\275\345\212\240", "palette_select_next", "add next occurrence multi cursor select match \350\244\207\346\225\260\351\201\270\346\212\236 \343\203\236\343\203\253\343\203\201\343\202\253\343\203\274\343\202\275\343\203\253 \346\254\241\343\201\256\345\200\231\350\243\234", "Ctrl+D", "\342\214\230D", Always},
    {CommandId::AddCursorAbove, "Add Cursor Above", "\344\270\212\343\201\256\350\241\214\343\201\253\343\202\253\343\203\274\343\202\275\343\203\253\343\202\222\350\277\275\345\212\240", "palette_cursor_above", "add cursor above multi cursor \343\203\236\343\203\253\343\203\201\343\202\253\343\203\274\343\202\275\343\203\253 \344\270\212\343\201\253\343\202\253\343\203\274\343\202\275\343\203\253", "Ctrl+Alt+Up", "\342\214\203\342\214\245\342\206\221", Always},
    {CommandId::AddCursorBelow, "Add Cursor Below", "\344\270\213\343\201\256\350\241\214\343\201\253\343\202\253\343\203\274\343\202\275\343\203\253\343\202\222\350\277\275\345\212\240", "palette_cursor_below", "add cursor below multi cursor \343\203\236\343\203\253\343\203\201\343\202\253\343\203\274\343\202\275\343\203\253 \344\270\213\343\201\253\343\202\253\343\203\274\343\202\275\343\203\253", "Ctrl+Alt+Down", "\342\214\203\342\214\245\342\206\223", Always},
    {CommandId::SelectLine, "Select Current Line", "\347\217\276\345\234\250\350\241\214\343\202\222\351\201\270\346\212\236", "palette_select_line", "select current line \350\241\214\351\201\270\346\212\236 \344\270\200\350\241\214\351\201\270\346\212\236", "", "", Always},
    {CommandId::SelectWord, "Select Word", "\343\202\253\343\203\274\343\202\275\343\203\253\344\275\215\347\275\256\343\201\256\345\215\230\350\252\236\343\202\222\351\201\270\346\212\236", "palette_select_word", "select word \345\215\230\350\252\236\351\201\270\346\212\236", "", "", Always},
    {CommandId::SingleCursor, "Single Cursor / Clear Selection", "\343\203\236\343\203\253\343\203\201\343\202\253\343\203\274\343\202\275\343\203\253\343\203\273\351\201\270\346\212\236\343\202\222\350\247\243\351\231\244", "palette_single_cursor", "single cursor collapse clear selection \351\201\270\346\212\236\350\247\243\351\231\244 \345\215\230\344\270\200\343\202\253\343\203\274\343\202\275\343\203\253", "Esc", "\342\216\213", NeedsMultiCursor},
    {CommandId::GoToBracket, "Go to Matching Bracket", "\345\257\276\345\277\234\343\201\231\343\202\213\343\202\253\343\203\203\343\202\263\343\201\270\347\247\273\345\213\225", "palette_goto_bracket", "go to matching bracket brace paren \343\202\253\343\203\203\343\202\263 \346\213\254\345\274\247 \343\202\270\343\203\243\343\203\263\343\203\227", "Ctrl+B", "\342\214\230B", Always},
    {CommandId::GoToTop, "Go to Top of File", "\343\203\225\343\202\241\343\202\244\343\203\253\343\201\256\345\205\210\351\240\255\343\201\270\347\247\273\345\213\225", "palette_goto_top", "go to top beginning start of file \345\205\210\351\240\255 \346\226\207\351\240\255", "Ctrl+Home", "\342\214\230\342\206\221", Always},
    {CommandId::GoToBottom, "Go to Bottom of File", "\343\203\225\343\202\241\343\202\244\343\203\253\343\201\256\346\234\253\345\260\276\343\201\270\347\247\273\345\213\225", "palette_goto_bottom", "go to bottom end of file eof \346\234\253\345\260\276 \346\226\207\346\234\253", "Ctrl+End", "\342\214\230\342\206\223", Always},
    {CommandId::FindNext, "Find Next", "\346\254\241\343\202\222\346\244\234\347\264\242", "palette_find_next", "find next search forward \346\254\241\343\202\222\346\244\234\347\264\242", "F3", "F3", Always},
    {CommandId::FindPrevious, "Find Previous", "\345\211\215\343\202\222\346\244\234\347\264\242", "palette_find_prev", "find previous search backward \345\211\215\343\202\222\346\244\234\347\264\242", "Shift+F3", "\342\207\247F3", Always},
    {CommandId::ToggleAlwaysOnTop, "Toggle Always on Top", "\345\270\270\343\201\253\346\234\200\345\211\215\351\235\242\343\201\253\350\241\250\347\244\272", "palette_always_on_top", "always on top pin window \346\234\200\345\211\215\351\235\242 \343\203\224\343\203\263\347\225\231\343\202\201", "Alt+T", "\342\214\245T", NeedsDesktopWindow},
    {CommandId::ToggleFullScreen, "Toggle Full Screen", "\345\205\250\347\224\273\351\235\242\350\241\250\347\244\272\343\201\256\345\210\207\346\233\277", "palette_full_screen", "full screen maximize \343\203\225\343\203\253\343\202\271\343\202\257\343\203\252\343\203\274\343\203\263 \345\205\250\347\224\273\351\235\242", "F11", "\342\214\203\342\214\230F", NeedsDesktopWindow},
    {CommandId::ToggleOverwriteMode, "Toggle Overwrite Mode", "\344\270\212\346\233\270\343\201\215 / \346\214\277\345\205\245\343\203\242\343\203\274\343\203\211\345\210\207\346\233\277", "palette_overwrite_mode", "overwrite insert mode \344\270\212\346\233\270\343\201\215 \346\214\277\345\205\245 \343\203\242\343\203\274\343\203\211", "Insert", "Ins", Always},
    {CommandId::ReloadFromDisk, "Revert / Reload File from Disk", "\343\203\207\343\202\243\343\202\271\343\202\257\343\201\213\343\202\211\345\206\215\350\252\255\343\201\277\350\276\274\343\201\277", "palette_reload_disk", "revert reload file from disk \345\206\215\350\252\255\343\201\277\350\276\274\343\201\277 \343\203\252\343\203\255\343\203\274\343\203\211 \347\240\264\346\243\204", "", "", NeedsFileOnDisk},
    {CommandId::ClearRecentFiles, "Clear Recent Files", "\346\234\200\350\277\221\351\226\213\343\201\204\343\201\237\343\203\225\343\202\241\343\202\244\343\203\253\343\201\256\345\261\245\346\255\264\343\202\222\346\266\210\345\216\273", "palette_clear_recent", "clear recent files history \345\261\245\346\255\264\346\266\210\345\216\273 \346\234\200\350\277\221\344\275\277\343\201\243\343\201\237\351\240\205\347\233\256", "", "", Always},

    // Line sorting, deduplication & organization
    {CommandId::SortLinesAsc, "Sort Lines Ascending", "\350\241\214\343\202\222\346\230\207\351\240\206\343\202\275\343\203\274\343\203\210", "palette_sort_asc", "sort lines ascending a-z \343\202\275\343\203\274\343\203\210 \346\230\207\351\240\206 \344\270\246\343\201\263\346\233\277\343\201\210", "", "", Always},
    {CommandId::SortLinesDesc, "Sort Lines Descending", "\350\241\214\343\202\222\351\231\215\351\240\206\343\202\275\343\203\274\343\203\210", "palette_sort_desc", "sort lines descending z-a \343\202\275\343\203\274\343\203\210 \351\231\215\351\240\206 \351\200\206\351\240\206 \344\270\246\343\201\263\346\233\277\343\201\210", "", "", Always},
    {CommandId::SortLinesNatural, "Sort Lines Naturally", "\350\241\214\343\202\222\346\225\260\345\200\244\351\240\206\357\274\210\350\207\252\347\204\266\351\240\206\357\274\211\343\201\247\343\202\275\343\203\274\343\203\210", "palette_sort_natural", "sort lines natural numeric number \350\207\252\347\204\266\351\240\206 \346\225\260\345\200\244\351\240\206 \343\202\275\343\203\274\343\203\210", "", "", Always},
    {CommandId::UniqueLines, "Remove Duplicate Lines", "\351\207\215\350\244\207\350\241\214\343\202\222\345\211\212\351\231\244", "palette_unique_lines", "remove delete duplicate unique lines deduplicate uniq \351\207\215\350\244\207\350\241\214 \345\211\212\351\231\244 \343\203\246\343\203\213\343\203\274\343\202\257", "", "", Always},
    {CommandId::DeleteEmptyLines, "Delete Empty Lines", "\347\251\272\350\241\214\343\202\222\345\211\212\351\231\244", "palette_delete_empty_lines", "delete remove empty blank lines \347\251\272\350\241\214\345\211\212\351\231\244 \347\251\272\347\231\275\350\241\214", "", "", Always},
    {CommandId::CollapseBlankLines, "Collapse Multiple Blank Lines", "\351\200\243\347\266\232\343\201\231\343\202\213\347\251\272\350\241\214\343\202\222" "1\350\241\214\343\201\253\345\234\247\347\270\256", "palette_collapse_blank_lines", "collapse squeeze multiple blank empty lines \347\251\272\350\241\214\345\234\247\347\270\256 \351\200\243\347\266\232\347\251\272\350\241\214", "", "", Always},
    {CommandId::ReverseLines, "Reverse Lines", "\350\241\214\343\201\256\351\240\206\345\272\217\343\202\222\345\217\215\350\273\242", "palette_reverse_lines", "reverse flip lines order \350\241\214\345\217\215\350\273\242 \351\200\206\351\240\206", "", "", Always},
    {CommandId::InsertLineNumbers, "Insert Line Numbers", "\350\241\214\343\201\253\351\200\243\347\225\252\343\202\222\344\273\230\344\270\216", "palette_insert_line_numbers", "insert add line numbers enumerate \351\200\243\347\225\252 \350\241\214\347\225\252\345\217\267\344\273\230\344\270\216 \346\216\241\347\225\252", "", "", Always},

    // Case, width, indentation & Markdown block transforms
    {CommandId::TitleCase, "Title Case", "\343\202\277\343\202\244\343\203\210\343\203\253\343\202\261\343\203\274\343\202\271\343\201\253\345\244\211\346\217\233", "palette_title_case", "title case capitalize words \345\205\210\351\240\255\345\244\247\346\226\207\345\255\227 \343\202\277\343\202\244\343\203\210\343\203\253\343\202\261\343\203\274\343\202\271", "", "", NeedsSelection},
    {CommandId::SnakeCase, "Convert to snake_case", "snake_case \343\201\253\345\244\211\346\217\233", "palette_snake_case", "snake_case underscore \343\202\271\343\203\215\343\203\274\343\202\257\343\202\261\343\203\274\343\202\271 \343\202\242\343\203\263\343\203\200\343\203\274\343\202\271\343\202\263\343\202\242", "", "", NeedsSelection},
    {CommandId::CamelCase, "Convert to camelCase", "camelCase \343\201\253\345\244\211\346\217\233", "palette_camel_case", "camelcase lower camel \343\202\255\343\203\243\343\203\241\343\203\253\343\202\261\343\203\274\343\202\271", "", "", NeedsSelection},
    {CommandId::KebabCase, "Convert to kebab-case", "kebab-case \343\201\253\345\244\211\346\217\233", "palette_kebab_case", "kebab-case hyphen dash \343\202\261\343\203\220\343\203\226\343\202\261\343\203\274\343\202\271 \343\203\217\343\202\244\343\203\225\343\203\263", "", "", NeedsSelection},
    {CommandId::FullwidthToHalfwidth, "Full-width to Half-width", "\345\205\250\350\247\222\350\213\261\346\225\260\350\250\230\345\217\267\343\202\222\345\215\212\350\247\222\343\201\253\345\244\211\346\217\233", "palette_zen_to_han", "fullwidth to halfwidth zenkaku hankaku ascii \345\205\250\350\247\222 \345\215\212\350\247\222 \345\244\211\346\217\233", "", "", Always},
    {CommandId::HalfwidthToFullwidth, "Half-width to Full-width", "\345\215\212\350\247\222\350\213\261\346\225\260\350\250\230\345\217\267\343\202\222\345\205\250\350\247\222\343\201\253\345\244\211\346\217\233", "palette_han_to_zen", "halfwidth to fullwidth hankaku zenkaku \345\215\212\350\247\222 \345\205\250\350\247\222 \345\244\211\346\217\233", "", "", Always},
    {CommandId::TabsToSpaces, "Convert Indentation to Spaces", "\343\202\244\343\203\263\343\203\207\343\203\263\343\203\210\343\201\256\343\202\277\343\203\226\343\202\222\343\202\271\343\203\232\343\203\274\343\202\271\343\201\253\345\244\211\346\217\233", "palette_tabs_to_spaces", "convert tabs to spaces expand tabs \343\202\277\343\203\226 \343\202\271\343\203\232\343\203\274\343\202\271 \345\244\211\346\217\233", "", "", Always},
    {CommandId::SpacesToTabs, "Convert Indentation to Tabs", "\343\202\244\343\203\263\343\203\207\343\203\263\343\203\210\343\201\256\343\202\271\343\203\232\343\203\274\343\202\271\343\202\222\343\202\277\343\203\226\343\201\253\345\244\211\346\217\233", "palette_spaces_to_tabs", "convert spaces to tabs unexpand \343\202\271\343\203\232\343\203\274\343\202\271 \343\202\277\343\203\226 \345\244\211\346\217\233", "", "", Always},
    {CommandId::QuoteLines, "Toggle Blockquote (> )", "\345\274\225\347\224\250\357\274\210> \357\274\211\343\202\222\344\273\230\344\270\216\343\203\273\350\247\243\351\231\244", "palette_quote_lines", "blockquote quote markdown \345\274\225\347\224\250 \343\203\236\343\203\274\343\202\257\343\203\200\343\202\246\343\203\263", "", "", Always},
    {CommandId::WrapCodeFence, "Code Block Fence (```)", "\343\202\263\343\203\274\343\203\211\343\203\226\343\203\255\343\203\203\343\202\257\357\274\210```\357\274\211\343\201\247\345\233\262\343\202\200", "palette_code_fence", "code block fence backticks markdown \343\202\263\343\203\274\343\203\211\343\203\226\343\203\255\343\203\203\343\202\257 \345\233\262\343\202\200", "", "", Always},

    // Language mode, symbol navigation, EOL & encoding
    {CommandId::ChangeLanguageMode, "Change Language Mode...", "\350\250\200\350\252\236\343\203\242\343\203\274\343\203\211\357\274\210\343\202\267\343\203\263\343\202\277\343\203\203\343\202\257\343\202\271\357\274\211\343\202\222\345\244\211\346\233\264\342\200\246", "palette_change_language", "change set syntax language mode highlight \350\250\200\350\252\236 \343\202\267\343\203\263\343\202\277\343\203\203\343\202\257\343\202\271 \343\203\217\343\202\244\343\203\251\343\202\244\343\203\210 \346\213\241\345\274\265\345\255\220 lang", "", "", Always},
    {CommandId::GoToSymbol, "Go to Heading / Symbol...", "\350\246\213\345\207\272\343\201\227\343\203\273\343\202\267\343\203\263\343\203\234\343\203\253\343\201\270\347\247\273\345\213\225\342\200\246", "palette_goto_symbol", "go to symbol heading outline function class @ \350\246\213\345\207\272\343\201\227 \343\202\242\343\202\246\343\203\210\343\203\251\343\202\244\343\203\263 \343\202\267\343\203\263\343\203\234\343\203\253 \351\226\242\346\225\260", "Ctrl+Shift+O", "\342\207\247\342\214\230O", Always},
    {CommandId::LineEndingLF, "Change End of Line to LF", "\346\224\271\350\241\214\343\202\263\343\203\274\343\203\211\343\202\222 LF (\\n) \343\201\253\345\244\211\346\233\264", "palette_eol_lf", "eol line ending lf unix macos \346\224\271\350\241\214\343\202\263\343\203\274\343\203\211", "", "", Always},
    {CommandId::LineEndingCRLF, "Change End of Line to CRLF", "\346\224\271\350\241\214\343\202\263\343\203\274\343\203\211\343\202\222 CRLF (\\r\\n) \343\201\253\345\244\211\346\233\264", "palette_eol_crlf", "eol line ending crlf windows \346\224\271\350\241\214\343\202\263\343\203\274\343\203\211", "", "", Always},
    {CommandId::LineEndingCR, "Change End of Line to CR", "\346\224\271\350\241\214\343\202\263\343\203\274\343\203\211\343\202\222 CR (\\r) \343\201\253\345\244\211\346\233\264", "palette_eol_cr", "eol line ending cr classic mac \346\224\271\350\241\214\343\202\263\343\203\274\343\203\211", "", "", Always},
    {CommandId::EncodingUtf8, "Set Encoding: UTF-8", "\346\226\207\345\255\227\343\202\263\343\203\274\343\203\211\343\202\222 UTF-8 \343\201\253\350\250\255\345\256\232", "palette_enc_utf8", "set save encoding charset utf-8 utf8 nobom \346\226\207\345\255\227\343\202\263\343\203\274\343\203\211 \343\202\250\343\203\263\343\202\263\343\203\274\343\203\207\343\202\243\343\203\263\343\202\260", "", "", Always},
    {CommandId::EncodingUtf8Bom, "Set Encoding: UTF-8 with BOM", "\346\226\207\345\255\227\343\202\263\343\203\274\343\203\211\343\202\222 UTF-8 (BOM\344\273\230\343\201\215) \343\201\253\350\250\255\345\256\232", "palette_enc_utf8_bom", "set save encoding charset utf-8 bom \346\226\207\345\255\227\343\202\263\343\203\274\343\203\211 \343\203\234\343\203\240", "", "", Always},
    {CommandId::EncodingUtf16LE, "Set Encoding: UTF-16 LE", "\346\226\207\345\255\227\343\202\263\343\203\274\343\203\211\343\202\222 UTF-16 LE \343\201\253\350\250\255\345\256\232", "palette_enc_utf16le", "set save encoding charset utf-16le utf16 little endian unicode \346\226\207\345\255\227\343\202\263\343\203\274\343\203\211", "", "", Always},
    {CommandId::EncodingUtf16BE, "Set Encoding: UTF-16 BE", "\346\226\207\345\255\227\343\202\263\343\203\274\343\203\211\343\202\222 UTF-16 BE \343\201\253\350\250\255\345\256\232", "palette_enc_utf16be", "set save encoding charset utf-16be utf16 big endian \346\226\207\345\255\227\343\202\263\343\203\274\343\203\211", "", "", Always},
    {CommandId::EncodingShiftJis, "Set Encoding: Shift_JIS", "\346\226\207\345\255\227\343\202\263\343\203\274\343\203\211\343\202\222 Shift_JIS \343\201\253\350\250\255\345\256\232", "palette_enc_sjis", "set save encoding charset shift_jis sjis cp932 ms932 \343\202\267\343\203\225\343\203\210JIS \346\226\207\345\255\227\343\202\263\343\203\274\343\203\211", "", "", Always},
    {CommandId::ReopenWithUtf8, "Reopen with Encoding: UTF-8", "UTF-8 \343\201\250\343\201\227\343\201\246\345\206\215\350\252\255\343\201\277\350\276\274\343\201\277", "palette_reopen_utf8", "reopen reload with encoding utf-8 utf8 \346\226\207\345\255\227\345\214\226\343\201\221 \345\206\215\350\252\255\343\201\277\350\276\274\343\201\277", "", "", NeedsFileOnDisk},
    {CommandId::ReopenWithShiftJis, "Reopen with Encoding: Shift_JIS", "Shift_JIS \343\201\250\343\201\227\343\201\246\345\206\215\350\252\255\343\201\277\350\276\274\343\201\277", "palette_reopen_sjis", "reopen reload with encoding shift_jis sjis cp932 \346\226\207\345\255\227\345\214\226\343\201\221 \343\202\267\343\203\225\343\203\210JIS \345\206\215\350\252\255\343\201\277\350\276\274\343\201\277", "", "", NeedsFileOnDisk},

    // Developer utilities, JSON, encoding/escaping, insertion, stats, path, theme & preview export
    {CommandId::JsonFormat, "Format JSON (Pretty Print)", "JSON \343\202\222\346\225\264\345\275\242\357\274\210Pretty Print\357\274\211", "palette_json_format", "json format pretty print beautify indent \346\225\264\345\275\242 \343\203\225\343\202\251\343\203\274\343\203\236\343\203\203\343\203\210", "", "", Always},
    {CommandId::JsonMinify, "Minify JSON", "JSON \343\202\222\345\234\247\347\270\256\357\274\210Minify\357\274\211", "palette_json_minify", "json minify compact compress 1\350\241\214 \345\234\247\347\270\256 \343\203\237\343\203\213\343\203\225\343\202\241\343\202\244", "", "", Always},
    {CommandId::Base64Encode, "Base64 Encode", "Base64 \343\202\250\343\203\263\343\202\263\343\203\274\343\203\211", "palette_base64_encode", "base64 encode b64 \343\202\250\343\203\263\343\202\263\343\203\274\343\203\211 \345\244\211\346\217\233", "", "", NeedsSelection},
    {CommandId::Base64Decode, "Base64 Decode", "Base64 \343\203\207\343\202\263\343\203\274\343\203\211", "palette_base64_decode", "base64 decode b64 \343\203\207\343\202\263\343\203\274\343\203\211 \345\276\251\345\217\267", "", "", NeedsSelection},
    {CommandId::UrlEncode, "URL Encode", "URL \343\202\250\343\203\263\343\202\263\343\203\274\343\203\211\357\274\210\343\203\221\343\203\274\343\202\273\343\203\263\343\203\210\357\274\211", "palette_url_encode", "url percent encode uri \343\202\250\343\203\263\343\202\263\343\203\274\343\203\211 \343\203\221\343\203\274\343\202\273\343\203\263\343\203\210", "", "", NeedsSelection},
    {CommandId::UrlDecode, "URL Decode", "URL \343\203\207\343\202\263\343\203\274\343\203\211", "palette_url_decode", "url percent decode uri \343\203\207\343\202\263\343\203\274\343\203\211", "", "", NeedsSelection},
    {CommandId::HtmlEscape, "HTML Escape", "HTML \343\202\250\343\202\271\343\202\261\343\203\274\343\203\227", "palette_html_escape", "html xml entity escape \343\202\250\343\202\271\343\202\261\343\203\274\343\203\227 \345\256\237\344\275\223\345\217\202\347\205\247", "", "", NeedsSelection},
    {CommandId::HtmlUnescape, "HTML Unescape", "HTML \343\202\242\343\203\263\343\202\250\343\202\271\343\202\261\343\203\274\343\203\227", "palette_html_unescape", "html xml entity unescape decode \343\202\242\343\203\263\343\202\250\343\202\271\343\202\261\343\203\274\343\203\227", "", "", NeedsSelection},
    {CommandId::InsertTimestamp, "Insert Date & Time", "\347\217\276\345\234\250\343\201\256\346\227\245\346\231\202\343\202\222\346\214\277\345\205\245", "palette_insert_timestamp", "insert date time now timestamp \346\227\245\346\231\202 \346\227\245\344\273\230 \346\231\202\345\210\273 \343\202\277\343\202\244\343\203\240\343\202\271\343\202\277\343\203\263\343\203\227 \346\214\277\345\205\245", "", "", Always},
    {CommandId::InsertIsoTimestamp, "Insert ISO 8601 Timestamp", "ISO 8601 \343\202\277\343\202\244\343\203\240\343\202\271\343\202\277\343\203\263\343\203\227\343\202\222\346\214\277\345\205\245", "palette_insert_iso_timestamp", "insert iso 8601 utc timestamp \346\227\245\346\231\202 \343\202\277\343\202\244\343\203\240\343\202\271\343\202\277\343\203\263\343\203\227", "", "", Always},
    {CommandId::InsertUuid, "Insert UUID v4", "UUID (v4) \343\202\222\346\214\277\345\205\245", "palette_insert_uuid", "insert uuid guid v4 random id \347\224\237\346\210\220 \346\214\277\345\205\245", "", "", Always},
    {CommandId::DocumentStats, "Word & Character Count", "\346\226\207\345\255\227\346\225\260\343\203\273\345\215\230\350\252\236\346\225\260\343\203\273\350\241\214\346\225\260\343\202\253\343\202\246\343\203\263\343\203\210", "palette_doc_stats", "word character line byte count statistics \346\226\207\345\255\227\346\225\260 \343\202\253\343\202\246\343\203\263\343\203\210 \347\265\261\350\250\210 \350\241\214\346\225\260 \343\203\220\343\202\244\343\203\210\346\225\260", "", "", Always},
    {CommandId::CopyFilePath, "Copy File Path", "\343\203\225\343\202\241\343\202\244\343\203\253\343\203\221\343\202\271\343\202\222\343\202\263\343\203\224\343\203\274", "palette_copy_path", "copy file path filename \343\203\221\343\202\271\343\202\263\343\203\224\343\203\274 \343\203\225\343\202\241\343\202\244\343\203\253\345\220\215", "", "", Always},
    {CommandId::RevealInFolder, "Reveal in File Explorer / Finder", "\344\277\235\345\255\230\345\205\210\343\203\225\343\202\251\343\203\253\343\203\200\343\202\222\351\226\213\343\201\217", "palette_reveal_folder", "reveal open containing folder explorer finder \343\203\225\343\202\251\343\203\253\343\203\200\343\202\222\351\226\213\343\201\217 \343\202\250\343\202\257\343\202\271\343\203\227\343\203\255\343\203\274\343\203\251\343\203\274", "", "", NeedsFileOnDisk | NeedsDesktopFileManager},
    {CommandId::ToggleTheme, "Toggle Light / Dark Theme", "\343\203\206\343\203\274\343\203\236\345\210\207\346\233\277\357\274\210\343\203\251\343\202\244\343\203\210 / \343\203\200\343\203\274\343\202\257\357\274\211", "palette_toggle_theme", "toggle switch light dark mode theme appearance \343\203\200\343\203\274\343\202\257\343\203\242\343\203\274\343\203\211 \343\203\251\343\202\244\343\203\210\343\203\242\343\203\274\343\203\211 \343\203\206\343\203\274\343\203\236 \351\205\215\350\211\262", "", "", Always},
    {CommandId::ThemeSystem, "Use System Theme", "\343\203\206\343\203\274\343\203\236\343\202\222OS\350\250\255\345\256\232\343\201\253\351\200\243\345\213\225", "palette_theme_system", "system auto theme appearance OS\351\200\243\345\213\225 \350\207\252\345\213\225\343\203\206\343\203\274\343\203\236", "", "", Always},
    {CommandId::ExportPreviewHtml, "Export Preview as HTML...", "HTML\343\201\270\346\233\270\343\201\215\345\207\272\343\201\227\357\274\210\343\203\227\343\203\254\343\203\223\343\203\245\343\203\274\357\274\211\342\200\246", "palette_export_preview_html", "export save rendered preview html markdown \346\233\270\343\201\215\345\207\272\343\201\227 \343\202\250\343\202\257\343\202\271\343\203\235\343\203\274\343\203\210", "", "", Always},
    {CommandId::CopyPreviewSvg, "Copy Preview SVG", "SVG\345\233\263\350\241\250\343\202\222\343\202\263\343\203\224\343\203\274\357\274\210\343\203\227\343\203\254\343\203\223\343\203\245\343\203\274\357\274\211", "palette_copy_preview_svg", "copy mermaid diagram svg vector \343\202\257\343\203\252\343\203\203\343\203\227\343\203\234\343\203\274\343\203\211 \345\233\263\350\241\250\343\202\263\343\203\224\343\203\274", "", "", Always}
}};

inline constexpr size_t commandCount = commandCatalog.size();

inline const CommandDescriptor* commandDescriptor(CommandId id) {
    for (const auto& c : commandCatalog) if (c.id == id) return &c;
    return nullptr;
}

// ============================================================================
// 68 Selectable Language Modes (All 65 MiuSyntax categories + TS / XML / SVG)
// ============================================================================
struct LanguageModeDescriptor {
    const char* ext;       // Representative extension passed to loadSyntaxForExtension & renderPreview
    const char* name;      // Display name (English)
    const char* japanese;  // Display name (Japanese)
    const char* aliases;   // Search aliases / extensions
};

inline constexpr std::array<LanguageModeDescriptor, 68> languageCatalog{{
    {"txt", "Plain Text", "\343\203\227\343\203\254\343\203\274\343\203\263\343\203\206\343\202\255\343\202\271\343\203\210", "plain text txt none \343\203\206\343\202\255\343\202\271\343\203\210 \346\250\231\346\272\226"},
    {"md", "Markdown", "Markdown", "markdown md gfm mdx \343\203\236\343\203\274\343\202\257\343\203\200\343\202\246\343\203\263"},
    {"mmd", "Mermaid Diagram", "Mermaid \345\233\263\350\241\250", "mermaid mmd diagram flowchart sequence \345\233\263\350\241\250"},
    {"html", "HTML", "HTML", "html htm xhtml vue svelte astro web"},
    {"css", "CSS / SCSS / Less", "CSS / SCSS", "css scss sass less postcss style"},
    {"js", "JavaScript", "JavaScript", "javascript js jsx mjs cjs node"},
    {"ts", "TypeScript", "TypeScript", "typescript ts tsx mts cts"},
    {"json", "JSON", "JSON", "json jsonc jsonl ndjson"},
    {"py", "Python", "Python", "python py pyi bzl bazel"},
    {"cpp", "C / C++", "C / C++", "c cpp cxx cc h hpp cu ino"},
    {"cs", "C#", "C#", "csharp cs csx dotnet"},
    {"rs", "Rust", "Rust", "rust rs cargo"},
    {"go", "Go", "Go", "golang go"},
    {"java", "Java", "Java", "java jav"},
    {"kt", "Kotlin", "Kotlin", "kotlin kt kts"},
    {"swift", "Swift", "Swift", "swift apple ios macos"},
    {"mm", "Objective-C / C++", "Objective-C / C++", "objc objective-c m mm"},
    {"dart", "Dart", "Dart", "dart flutter"},
    {"sql", "SQL", "SQL", "sql mysql postgres sqlite"},
    {"yaml", "YAML", "YAML", "yaml yml conf gitignore"},
    {"toml", "TOML / .env", "TOML / .env", "toml env dotenv"},
    {"xml", "XML / XAML / Plist", "XML / Plist", "xml xaml plist xsd xslt vcxproj csproj"},
    {"svg", "SVG", "SVG", "svg vector graphics"},
    {"sh", "Shell / Bash / Zsh", "\343\202\267\343\202\247\343\203\253\343\202\271\343\202\257\343\203\252\343\203\227\343\203\210 (Bash/Zsh)", "shell bash sh zsh fish"},
    {"ps1", "PowerShell", "PowerShell", "powershell ps1 psm1 psd1 pwsh"},
    {"bat", "Batch (cmd / bat)", "\343\203\220\343\203\203\343\203\201\343\203\225\343\202\241\343\202\244\343\203\253 (BAT/CMD)", "batch bat cmd dos"},
    {"php", "PHP", "PHP", "php phtml"},
    {"rb", "Ruby", "Ruby", "ruby rb gemfile rakefile podfile"},
    {"lua", "Lua", "Lua", "lua"},
    {"pl", "Perl", "Perl", "perl pl pm"},
    {"r", "R", "R", "r rstats"},
    {"jl", "Julia", "Julia", "julia jl"},
    {"scala", "Scala", "Scala", "scala sc sbt"},
    {"groovy", "Groovy / Gradle", "Groovy / Gradle", "groovy gradle jenkinsfile"},
    {"zig", "Zig", "Zig", "zig"},
    {"nim", "Nim", "Nim", "nim nims nimble"},
    {"d", "D", "D\350\250\200\350\252\236", "dlang d di"},
    {"hs", "Haskell", "Haskell", "haskell hs lhs"},
    {"ml", "OCaml / SML / ReScript", "OCaml / SML / ReScript", "ocaml sml ml mli rescript re res"},
    {"fs", "F#", "F#", "fsharp fs fsi fsx"},
    {"ex", "Elixir", "Elixir", "elixir ex exs"},
    {"erl", "Erlang", "Erlang", "erlang erl hrl"},
    {"lisp", "Lisp / Clojure / Scheme", "Lisp / Clojure / Scheme", "lisp clojure clj scheme scm racket rkt elisp el"},
    {"tex", "LaTeX / TeX", "LaTeX / TeX", "latex tex bib cls sty \346\225\260\345\274\217"},
    {"dockerfile", "Dockerfile", "Dockerfile", "dockerfile containerfile docker"},
    {"tf", "Terraform / HCL", "Terraform / HCL", "terraform tf tfvars hcl"},
    {"graphql", "GraphQL", "GraphQL", "graphql gql"},
    {"proto", "Protocol Buffers", "Protocol Buffers", "protobuf proto grpc"},
    {"prisma", "Prisma", "Prisma", "prisma"},
    {"sol", "Solidity", "Solidity", "solidity sol web3"},
    {"nix", "Nix", "Nix", "nix nixos"},
    {"cmake", "CMake", "CMake", "cmake cmakelists"},
    {"makefile", "Makefile / Justfile", "Makefile", "makefile mk mak gnumake justfile"},
    {"ini", "INI / EditorConfig", "INI / \350\250\255\345\256\232\343\203\225\343\202\241\343\202\244\343\203\253", "ini cfg inf editorconfig properties"},
    {"reg", "Windows Registry (.reg)", "\343\203\254\343\202\270\343\202\271\343\203\210\343\203\252 (.reg)", "registry reg"},
    {"hlsl", "Shaders (HLSL/GLSL/WGSL/Metal)", "\343\202\267\343\202\247\343\203\274\343\203\200\343\203\274 (HLSL/GLSL/Metal)", "shader hlsl glsl wgsl metal vert frag"},
    {"asm", "Assembly / WebAssembly", "\343\202\242\343\202\273\343\203\263\343\203\226\343\203\252 / WebAssembly", "assembly asm nasm masm gas s wat wasm"},
    {"sv", "Verilog / SystemVerilog", "Verilog / SystemVerilog", "verilog systemverilog v sv svh"},
    {"vhdl", "VHDL", "VHDL", "vhdl vhd"},
    {"f90", "Fortran", "Fortran", "fortran f f77 f90 f95 f03 f08"},
    {"cob", "COBOL", "COBOL", "cobol cob cbl"},
    {"pas", "Pascal / Delphi", "Pascal / Delphi", "pascal delphi pas dpr pp"},
    {"ada", "Ada", "Ada", "ada adb ads"},
    {"vb", "VB / VBA / VBScript", "VB / VBA / VBScript", "vb vba vbs visual basic"},
    {"pro", "Prolog", "Prolog", "prolog pro"},
    {"vim", "Vimscript", "Vimscript", "vim vimrc"},
    {"diff", "Diff / Patch", "Diff / Patch", "diff patch git"},
    {"log", "Log File", "\343\203\255\343\202\260\343\203\225\343\202\241\343\202\244\343\203\253 (.log)", "log logs audit"}
}};

inline constexpr size_t languageCount = languageCatalog.size();

struct PaletteSymbol {
    std::string label;
    std::string kind;
    int line = 1;
};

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
inline bool separator(uint32_t c) { return c == ' ' || c == '_' || c == '-' || c == '/' || c == '.' || c == ':'; }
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
inline bool startsWithIgnoreCaseAscii(std::string_view s, std::string_view pfx) {
    if (s.size() < pfx.size()) return false;
    for (size_t i = 0; i < pfx.size(); ++i) {
        unsigned char a = static_cast<unsigned char>(s[i]);
        unsigned char b = static_cast<unsigned char>(pfx[i]);
        if (a >= 'A' && a <= 'Z') a += ('a' - 'A');
        if (b >= 'A' && b <= 'Z') b += ('a' - 'A');
        if (a != b) return false;
    }
    return true;
}
} // namespace PaletteDetail

inline int scoreFuzzyCommand(std::string_view query, std::string_view label,
                            std::string_view aliases, uint32_t* outMatchMask = nullptr) {
    PaletteDetail::Text q(query);
    uint64_t mask = 0;
    int labelScore = PaletteDetail::score(q, PaletteDetail::Text(label), &mask);
    int aliasScore = PaletteDetail::score(q, PaletteDetail::Text(aliases), nullptr);
    if (outMatchMask) *outMatchMask = static_cast<uint32_t>(mask);
    return std::max(labelScore, aliasScore);
}

enum class PaletteMode { Commands, Line, Symbols, InvalidLine, Languages };

struct PaletteResult {
    CommandId id = CommandId::None;
    int score = 0;
    uint64_t matchMask = 0;
    int auxIndex = -1;
};

struct CommandPalette {
    static constexpr size_t maxQueryBytes = 256;
    static constexpr size_t maxResults = 256;
    std::array<std::string, commandCount> labels;
    std::array<PaletteResult, maxResults> results{};
    std::array<CommandId, 10> recent{};
    std::vector<PaletteSymbol> symbols;
    size_t count = 0, selected = 0;
    unsigned available = ~0u;
    PaletteMode mode = PaletteMode::Commands;
    int line = 0;
    std::string query;

    CommandPalette() {
        for (size_t i = 0; i < commandCount; ++i) labels[i] = commandCatalog[i].label;
    }
    const std::string& label(CommandId id) const {
        for (size_t i = 0; i < commandCount; ++i) if (commandCatalog[i].id == id) return labels[i];
        static const std::string empty;
        return empty;
    }
    std::string resultLabel(size_t idx, bool japanese = false) const {
        if (idx >= count) return "";
        const auto& r = results[idx];
        if (mode == PaletteMode::Line) {
            return label(CommandId::GoToLine) + " " + std::to_string(line);
        }
        if (mode == PaletteMode::Languages && r.auxIndex >= 0 && static_cast<size_t>(r.auxIndex) < languageCount) {
            const auto& lg = languageCatalog[static_cast<size_t>(r.auxIndex)];
            return japanese ? lg.japanese : lg.name;
        }
        if (mode == PaletteMode::Symbols && r.auxIndex >= 0 && static_cast<size_t>(r.auxIndex) < symbols.size()) {
            return symbols[static_cast<size_t>(r.auxIndex)].label;
        }
        return label(r.id);
    }
    std::string resultBadge(size_t idx, bool appleShortcut = false) const {
        if (idx >= count) return "";
        const auto& r = results[idx];
        if (mode == PaletteMode::Languages && r.auxIndex >= 0 && static_cast<size_t>(r.auxIndex) < languageCount) {
            return std::string(".") + languageCatalog[static_cast<size_t>(r.auxIndex)].ext;
        }
        if (mode == PaletteMode::Symbols && r.auxIndex >= 0 && static_cast<size_t>(r.auxIndex) < symbols.size()) {
            const auto& sym = symbols[static_cast<size_t>(r.auxIndex)];
            return sym.kind.empty() ? (":" + std::to_string(sym.line)) : (sym.kind + " :" + std::to_string(sym.line));
        }
        const auto* c = commandDescriptor(r.id);
        if (!c) return "";
        return appleShortcut ? c->appleShortcut : c->windowsShortcut;
    }
    int resultAuxArg(size_t idx) const {
        if (idx >= count) return 0;
        const auto& r = results[idx];
        if (mode == PaletteMode::Line) return line;
        if (mode == PaletteMode::Languages && r.auxIndex >= 0) return r.auxIndex + 1; // 1-based index into languageCatalog
        if (mode == PaletteMode::Symbols && r.auxIndex >= 0 && static_cast<size_t>(r.auxIndex) < symbols.size()) {
            return symbols[static_cast<size_t>(r.auxIndex)].line;
        }
        return 0;
    }
    int currentAuxArg() const {
        return selected < count ? resultAuxArg(selected) : 0;
    }
    bool enabled(const CommandDescriptor& c) const { return (available & c.requirements) == c.requirements; }
    void remember(CommandId id) {
        if (!commandDescriptor(id)) return;
        auto end = std::find(recent.begin(), recent.end(), id);
        size_t pos = end == recent.end() ? recent.size() - 1 : static_cast<size_t>(end - recent.begin());
        for (; pos > 0; --pos) recent[pos] = recent[pos - 1];
        recent[0] = id;
    }
    void sortResults() {
        for (size_t i = 1; i < count; ++i) {
            auto value = results[i]; size_t j = i;
            while (j && results[j - 1].score < value.score) { results[j] = results[j - 1]; --j; }
            results[j] = value;
        }
    }
    void search(std::string_view input, bool japanese = false) {
        size_t len = std::min(input.size(), maxQueryBytes);
        while (len && len < input.size() && (static_cast<unsigned char>(input[len]) & 0xc0) == 0x80) --len;
        query.assign(input.substr(0, len));
        std::string_view q(query);
        while (!q.empty() && q.front() == ' ') q.remove_prefix(1);
        while (!q.empty() && q.back() == ' ') q.remove_suffix(1);
        selected = count = 0; line = 0; mode = PaletteMode::Commands;

        // 1. @ Heading / Symbol search mode
        if (!q.empty() && q.front() == '@') {
            mode = PaletteMode::Symbols;
            q.remove_prefix(1);
            while (!q.empty() && q.front() == ' ') q.remove_prefix(1);
            if (symbols.empty()) return;
            PaletteDetail::Text needle(q);
            size_t lim = std::min(symbols.size(), maxResults);
            for (size_t i = 0; i < lim; ++i) {
                uint64_t mask = 0;
                int sc = PaletteDetail::score(needle, PaletteDetail::Text(symbols[i].label), &mask);
                if (!q.empty()) {
                    sc = std::max(sc, PaletteDetail::score(needle, PaletteDetail::Text(symbols[i].kind), nullptr));
                    if (sc < 0) continue;
                } else {
                    sc = 1000 - static_cast<int>(i);
                }
                results[count++] = {CommandId::GoToSymbol, sc, mask, static_cast<int>(i)};
            }
            sortResults();
            return;
        }

        // 2. lang: Interactive Language Mode picker
        if (PaletteDetail::startsWithIgnoreCaseAscii(q, "lang:")) {
            mode = PaletteMode::Languages;
            q.remove_prefix(5);
            while (!q.empty() && q.front() == ' ') q.remove_prefix(1);
            PaletteDetail::Text needle(q);
            for (size_t i = 0; i < languageCount && count < maxResults; ++i) {
                const auto& lg = languageCatalog[i];
                const char* disp = japanese ? lg.japanese : lg.name;
                uint64_t mask = 0;
                int sc = PaletteDetail::score(needle, PaletteDetail::Text(disp), &mask);
                if (!q.empty()) {
                    sc = std::max(sc, PaletteDetail::score(needle, PaletteDetail::Text(lg.name), nullptr));
                    sc = std::max(sc, PaletteDetail::score(needle, PaletteDetail::Text(lg.ext), nullptr));
                    sc = std::max(sc, PaletteDetail::score(needle, PaletteDetail::Text(lg.aliases), nullptr));
                    sc = std::max(sc, PaletteDetail::score(needle, PaletteDetail::Text(lg.japanese), nullptr));
                    if (sc < 0) continue;
                } else {
                    sc = 1000 - static_cast<int>(i);
                }
                results[count++] = {CommandId::ChangeLanguageMode, sc, mask, static_cast<int>(i)};
            }
            sortResults();
            return;
        }

        // 3. :line or bare positive integer Go-To-Line mode
        if (!q.empty() && (q.front() == ':' || (q.front() >= '0' && q.front() <= '9'))) {
            mode = PaletteMode::InvalidLine;
            if (q.front() == ':') q.remove_prefix(1);
            if (q.empty()) return;
            for (char c : q) {
                if (c < '0' || c > '9' || line > (std::numeric_limits<int>::max() - (c - '0')) / 10) { line = 0; return; }
                line = line * 10 + c - '0';
            }
            if (line <= 0) return;
            mode = PaletteMode::Line;
            results[count++] = {CommandId::GoToLine, 0, 0, -1};
            return;
        }

        // 4. Standard > command fuzzy search
        if (!q.empty() && q.front() == '>') {
            q.remove_prefix(1);
            while (!q.empty() && q.front() == ' ') q.remove_prefix(1);
        }
        PaletteDetail::Text needle(q);
        for (size_t i = 0; i < commandCount && count < maxResults; ++i) {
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
            results[count++] = {c.id, score, mask, -1};
        }
        sortResults();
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
