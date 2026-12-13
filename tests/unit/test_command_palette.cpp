#include "miu_test_harness.h"
#include "editor_test_support.h"
#include "MiuPaletteInput.h"
#include <chrono>
#include <fstream>
#include <random>
#include <set>
#include <string>
#include <vector>
#if defined(_WIN32)
#include <windows.h>
#include <winioctl.h>
#else
#include <sys/mman.h>
#include <fcntl.h>
#include <unistd.h>
#endif

using MiuCore::CommandId;
using MiuCore::CommandPalette;

static std::set<int> g_executedCommands;

static bool execTracked(TestEditor& e, CommandId id, int aux = 0) {
    bool ok = e.executePaletteCommand(id, aux);
    if (ok) g_executedCommands.insert(static_cast<int>(id));
    return ok;
}

static bool isValidUuidV4(std::string_view s) {
    if (s.size() != 36) return false;
    auto isHex = [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    };
    for (size_t i = 0; i < 36; ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (s[i] != '-') return false;
        } else if (!isHex(s[i])) {
            return false;
        }
    }
    if (s[14] != '4') return false;
    if (s[19] != '8' && s[19] != '9' && s[19] != 'a' && s[19] != 'b') return false;
    return true;
}

static void inputTests() {
    MiuCore::PaletteInput p;
    CHECK(p.scrollForCaret(700,80,80,528)==0,"short replacement resets stale horizontal scroll");
    CHECK(p.scrollForCaret(0,800,800,528)==274,"long query keeps caret at visible right edge");
    CHECK(p.scrollForCaret(274,0,800,528)==0,"Home scrolls the query back to the start");
    p.replace(u"save as"); p.move(false,false,true);
    CHECK(p.value.head==5,"query Ctrl+Left uses word boundary");
    p.move(false,true,true); p.replace(u"open ");
    CHECK(p.value.text==u"open as","query replacement respects selection");
    p.undo(); CHECK(p.value.text==u"save as","query undo restores text");
    p.undo(true); CHECK(p.value.text==u"open as","query redo restores replacement");
    p.selectAll(); p.replace(u"a\U0001f600b"); p.select(3); p.erase(false);
    CHECK(p.value.text==u"ab" && p.value.head==1,"backspace removes a complete surrogate pair");
    p.undo(); CHECK(p.value.text==u"a\U0001f600b" && p.value.head==3 && p.value.anchor==3,"undo restores original caret before deletion");
    p.select(1); p.move(true,true,false);
    CHECK(p.value.head==3 && p.start()==1,"shift selection never splits a surrogate pair");
    p.beginComposition(); p.composition=u"\u3042"; p.compositionCursor=1;
    CHECK(p.display()==u"a\u3042b" && p.value.text==u"a\U0001f600b","preedit replaces selection visually without modifying committed text");
    CHECK(p.displayCaret()==2,"composition caret follows the IME offset");
    p.cancelComposition(); CHECK(p.value.text==u"a\U0001f600b" && p.start()==1 && p.end()==3,"cancel restores the original query and selection");
    p.beginComposition(); p.commitComposition(u"\u884c"); p.cancelComposition();
    CHECK(p.value.text==u"a\u884cb","IME result replaces selection exactly once");
    p.undo(); CHECK(p.value.text==u"a\U0001f600b","IME commit is a single undo step");
    p={}; p.replace(std::u16string(127,u'x')); p.replace(u"\U0001f600");
    CHECK(p.value.text.size()==127,"length limit never stores half a surrogate pair");
    p.replace(u"y"); p.replace(u"z"); CHECK(p.value.text.size()==128,"query length is bounded");
    p.selectAll(); p.replace(u"a\r\nb\t\x0001"); CHECK(p.value.text==u"ab","clipboard control characters cannot create extra lines");
    p={}; p.replace(u"ab"); p.select(0); p.erase(false); p.select(2); p.erase(true);
    CHECK(p.past.size()==1,"boundary deletion creates no empty undo records");
    p.erase(false,true); CHECK(p.value.text.empty(),"Ctrl+Backspace deletes one word");
    for (int i=0;i<100;++i) { p.selectAll(); p.replace(i%2 ? u"a" : u"b"); }
    CHECK(p.past.size()==64,"query undo history is bounded");
}

static void expectFirst(CommandPalette& p, const std::string& query, CommandId id) {
    p.search(query); CHECK(p.current() == id, "first result for '"+query+"'");
}

static void modelTests() {
    CommandPalette p;
    expectFirst(p,"jl",CommandId::JoinLines);
    expectFirst(p,"ttw",CommandId::TrimWhitespace);
    expectFirst(p,"stws",CommandId::TrimWhitespace);
    expectFirst(p,"WRAP",CommandId::WordWrap);
    expectFirst(p,"> preview",CommandId::Preview);
    expectFirst(p,"行結合",CommandId::JoinLines);
    expectFirst(p,"折り返し",CommandId::WordWrap);
    expectFirst(p,"save as",CommandId::SaveAs);
    for (size_t i=0;i<MiuCore::commandCount;++i) p.labels[i]=MiuCore::commandCatalog[i].japanese;
    expectFirst(p,"wrap",CommandId::WordWrap);
    expectFirst(p,"プレビュー",CommandId::Preview);
    CHECK(p.results[0].matchMask != 0,"localized match highlights characters");
    uint32_t mask=0;
    CHECK(MiuCore::scoreFuzzyCommand("jl","Join Lines","",&mask)>0 && mask==((1u<<0)|(1u<<5)),"initials highlight J and L");
    CHECK(MiuCore::scoreFuzzyCommand("zzq","Join Lines","",&mask)<0 && mask==0,"nonmatch has no stale highlight");
    CHECK(MiuCore::scoreFuzzyCommand("😀w","😀 Wrap","",&mask)>=0 && mask==11,"highlight offsets use UTF-16 on all native UIs");
    CHECK(MiuCore::scoreFuzzyCommand("a",std::string(200,'a'),"",&mask)>=0,"long matching labels are not discarded");
    expectFirst(p,":240",CommandId::GoToLine);
    CHECK(p.mode==MiuCore::PaletteMode::Line && p.line==240,"line prefix parsed");
    expectFirst(p,"42",CommandId::GoToLine);
    CHECK(p.line==42,"bare line parsed");
    for(const char* invalid:{":",":0",":-1",":12x","9999999999999999999999"}) {
        p.search(invalid); CHECK(p.count==0 && p.mode==MiuCore::PaletteMode::InvalidLine,"invalid or overflow line rejected");
    }
    p.search("@symbol"); CHECK(p.mode==MiuCore::PaletteMode::Symbols && !p.count,"symbol prefix is reserved explicitly when symbols empty");
    p.search("zzqxyz"); p.move(100); CHECK(p.current()==CommandId::None,"empty list cannot execute");
    for(const auto& c:MiuCore::commandCatalog) p.remember(c.id);
    p.remember(CommandId::JoinLines); p.remember(CommandId::JoinLines);
    p.search(""); CHECK(p.current()==CommandId::JoinLines,"MRU is first on reopen");
    std::set<int> ids; for(auto id:p.recent) ids.insert(static_cast<int>(id));
    CHECK(ids.size()==10,"MRU bounded to ten unique commands");
    p.remember(CommandId::None); p.search(""); CHECK(p.current()==CommandId::JoinLines,"invalid id cannot pollute MRU");
    p.available=0; p.search("");
    for(size_t i=0;i<p.count;++i) CHECK(MiuCore::commandDescriptor(p.results[i].id)->requirements==0,"disabled actions excluded");
    p.move(999); CHECK(p.selected==p.count-1,"navigation clamps at bottom");
    CHECK(p.firstVisible()==p.selected-7,"selected row remains visible");
    p.move(-999); CHECK(p.selected==0,"navigation clamps at top");
    p.search(std::string(255,'a')+"東京"); CHECK(p.query.size()==255,"query bound preserves UTF-8 boundary");

    std::mt19937 random(57);
    for(int iteration=0;iteration<10000;++iteration) {
        std::string query(random()%300,' ');
        for(auto& c:query) c=static_cast<char>(random()%256);
        p.available=random()%128;
        p.search(query);
        CHECK(p.query.size()<=256,"arbitrary query bounded");
        if (p.mode == MiuCore::PaletteMode::Commands) {
            CHECK(p.count<=MiuCore::commandCount,"command results bounded by catalog size");
            std::set<int> unique;
            for(size_t i=0;i<p.count;++i) {
                auto* c=MiuCore::commandDescriptor(p.results[i].id);
                CHECK(c && p.enabled(*c),"random query returns valid enabled command");
                CHECK(unique.insert(static_cast<int>(c->id)).second,"random query has no duplicate commands");
            }
        }
        p.move(static_cast<int>(random()%100)-50);
        CHECK(p.count==0 || p.selected<p.count,"random navigation stays within results");
    }
}

static void catalogAndAvailabilityTests() {
    CHECK(MiuCore::commandCount == 96, "command catalog has all 96 commands");
    std::set<int> seenIds;
    std::set<std::string> seenAndroidKeys;
    CommandPalette enP;
    CommandPalette jaP;
    for (size_t i = 0; i < MiuCore::commandCount; ++i) {
        jaP.labels[i] = MiuCore::commandCatalog[i].japanese;
    }

    for (const auto& c : MiuCore::commandCatalog) {
        int rawId = static_cast<int>(c.id);
        CHECK(rawId >= 1 && rawId <= 96, "command ID in [1..96]");
        CHECK(seenIds.insert(rawId).second, "command ID is unique");
        CHECK(c.label && std::strlen(c.label) > 0 && MiuCore::IsValidUtf8(c.label, std::strlen(c.label)), "English label valid UTF-8");
        CHECK(c.japanese && std::strlen(c.japanese) > 0 && MiuCore::IsValidUtf8(c.japanese, std::strlen(c.japanese)), "Japanese label valid UTF-8");
        CHECK(c.androidKey && std::strlen(c.androidKey) > 0, "Android key non-empty");
        CHECK(seenAndroidKeys.insert(c.androidKey).second, "Android key unique across all 96 commands");
        CHECK(c.aliases && MiuCore::IsValidUtf8(c.aliases, std::strlen(c.aliases)), "aliases valid UTF-8");
        CHECK(c.windowsShortcut && MiuCore::IsValidUtf8(c.windowsShortcut, std::strlen(c.windowsShortcut)), "Windows shortcut valid UTF-8");
        CHECK(c.appleShortcut && MiuCore::IsValidUtf8(c.appleShortcut, std::strlen(c.appleShortcut)), "Apple shortcut valid UTF-8");

        enP.search(c.label, false);
        bool foundEn = false;
        for (size_t k = 0; k < enP.count; ++k) if (enP.results[k].id == c.id) { foundEn = true; break; }
        CHECK(foundEn, std::string("English label searchable: ") + c.label);

        jaP.search(c.japanese, true);
        bool foundJa = false;
        for (size_t k = 0; k < jaP.count; ++k) if (jaP.results[k].id == c.id) { foundJa = true; break; }
        CHECK(foundJa, std::string("Japanese label searchable: ") + c.japanese);
    }
    CHECK(seenIds.size() == 96, "exact 96 distinct IDs verified");

    // Requirement gating checks on real Editor state
    TestEditor e;
    e.initGraphics();
    e.pt.initEmpty();
    e.pt.insert(0, "hello world\nsecond line");
    e.rebuildLineStarts();
    e.cursors.assign(1, Cursor{0, 0});
    e.undo.clear();
    e.currentFilePath.clear();
    e.palettePlatformFlags = 0; // Mobile platform (iOS / Android)
    e.prepareCommandPalette();
    CHECK((e.commandPalette.available & MiuCore::NeedsUndo) == 0, "NeedsUndo off when clean");
    CHECK((e.commandPalette.available & MiuCore::NeedsRedo) == 0, "NeedsRedo off when clean");
    CHECK((e.commandPalette.available & MiuCore::NeedsSelection) == 0, "NeedsSelection off when collapsed");
    CHECK((e.commandPalette.available & MiuCore::NeedsMultiCursor) == 0, "NeedsMultiCursor off on single caret");
    CHECK((e.commandPalette.available & MiuCore::NeedsFileOnDisk) == 0, "NeedsFileOnDisk off on untitled buffer");
    CHECK((e.commandPalette.available & MiuCore::NeedsDesktopWindow) == 0, "NeedsDesktopWindow off on mobile");
    CHECK(!e.commandPalette.enabled(*MiuCore::commandDescriptor(CommandId::ToggleFullScreen)), "ToggleFullScreen hidden on mobile");
    CHECK(!e.commandPalette.enabled(*MiuCore::commandDescriptor(CommandId::RevealInFolder)), "RevealInFolder hidden on mobile");
    CHECK(!e.commandPalette.enabled(*MiuCore::commandDescriptor(CommandId::TitleCase)), "TitleCase hidden without selection");
    CHECK(!e.commandPalette.enabled(*MiuCore::commandDescriptor(CommandId::ReloadFromDisk)), "ReloadFromDisk hidden on untitled");

    // Desktop + selection + undo + redo + file on disk
    e.palettePlatformFlags = MiuCore::NeedsDesktopWindow | MiuCore::NeedsDesktopFileManager;
    e.insertAtCursors("!");
    e.performUndo();
    e.insertAtCursors("?");
    e.performUndo();
    e.insertAtCursors("X"); // Undo available
    e.cursors.assign(1, Cursor{5, 0}); // Selection active
    e.currentFilePath = L"/tmp/demo.md";
    e.prepareCommandPalette();
    CHECK((e.commandPalette.available & MiuCore::NeedsUndo) != 0, "NeedsUndo active after edit");
    CHECK((e.commandPalette.available & MiuCore::NeedsSelection) != 0, "NeedsSelection active with selection");
    CHECK((e.commandPalette.available & MiuCore::NeedsMultiCursor) != 0, "NeedsMultiCursor active with selection");
    CHECK((e.commandPalette.available & MiuCore::NeedsFileOnDisk) != 0, "NeedsFileOnDisk active with file path");
    CHECK(e.commandPalette.enabled(*MiuCore::commandDescriptor(CommandId::RevealInFolder)), "RevealInFolder enabled on desktop file");

    e.performUndo();
    e.cursors = {Cursor{0, 0}, Cursor{6, 6}};
    e.prepareCommandPalette();
    CHECK((e.commandPalette.available & MiuCore::NeedsRedo) != 0, "NeedsRedo active after undo");
    CHECK((e.commandPalette.available & MiuCore::NeedsMultiCursor) != 0, "NeedsMultiCursor active with 2 carets");
}

static void languageModeTests() {
    CHECK(MiuCore::languageCount == 68, "68 selectable language modes");
    std::set<std::string> exts;
    for (const auto& lg : MiuCore::languageCatalog) {
        CHECK(lg.ext && std::strlen(lg.ext) > 0, "language ext non-empty");
        CHECK(exts.insert(lg.ext).second, std::string("unique language ext: ") + lg.ext);
        CHECK(lg.name && MiuCore::IsValidUtf8(lg.name, std::strlen(lg.name)), "language name valid UTF-8");
        CHECK(lg.japanese && MiuCore::IsValidUtf8(lg.japanese, std::strlen(lg.japanese)), "language Japanese valid UTF-8");
        CHECK(lg.aliases && MiuCore::IsValidUtf8(lg.aliases, std::strlen(lg.aliases)), "language aliases valid UTF-8");
    }

    CommandPalette p;
    p.search("lang:");
    CHECK(p.mode == MiuCore::PaletteMode::Languages && p.count == 68, "lang: lists all 68 languages");
    CHECK(p.current() == CommandId::ChangeLanguageMode && p.currentAuxArg() >= 1, "lang: item dispatches ChangeLanguageMode with 1-based aux");

    p.search("lang: rust");
    CHECK(p.mode == MiuCore::PaletteMode::Languages && p.count > 0, "lang: rust matches");
    CHECK(p.resultLabel(0, false) == "Rust" && p.resultBadge(0, false) == ".rs", "lang: rust top match and badge");

    p.search("lang:マークダウン", true);
    CHECK(p.count > 0 && p.resultBadge(0, true) == ".md", "Japanese language search matches Markdown");

    p.search("lang:nonexistent_xyz_999");
    CHECK(p.mode == MiuCore::PaletteMode::Languages && p.count == 0, "unmatched lang: returns empty");

    TestEditor e;
    e.initGraphics();
    e.pt.initEmpty();
    e.pt.insert(0, "int main() { return 0; }\n");
    e.rebuildLineStarts();

    // Direct execution with aux==0 transitions palette into lang: mode
    CHECK(execTracked(e, CommandId::ChangeLanguageMode, 0), "ChangeLanguageMode(0) enters lang: sub-mode");
    CHECK(e.commandPalette.mode == MiuCore::PaletteMode::Languages && e.commandPalette.count == 68, "sub-mode populated");

    // Test every single one of the 68 language modes!
    for (size_t i = 0; i < MiuCore::languageCount; ++i) {
        const auto& lg = MiuCore::languageCatalog[i];
        CHECK(execTracked(e, CommandId::ChangeLanguageMode, static_cast<int>(i + 1)), std::string("set language mode ") + lg.name);
        CHECK(e.currentFileExt == lg.ext, std::string("currentFileExt updated to ") + lg.ext);
        CHECK(e.currentSyntax.active, std::string("Syntax active for ") + lg.ext);
        if (std::string_view(lg.ext) == "txt") {
            CHECK(e.currentSyntax.lang == "default" && e.currentSyntax.keywords.lookup.empty(), "Plain Text uses default syntax without code keywords");
        } else {
            CHECK(e.currentSyntax.lang != "default", std::string("Dedicated syntax loaded for ") + lg.ext);
        }
    }
}

static void symbolNavigationTests() {
    // 1. Markdown headings ignoring fenced code blocks
    TestEditor mdEd;
    mdEd.initGraphics();
    const std::string mdDoc =
        "# Title Heading\n"
        "Intro text.\n"
        "```python\n"
        "# python comment inside backtick fence\n"
        "## also inside fence\n"
        "```\n"
        "## Section Two ###\n"
        "~~~sh\n"
        "### bash comment inside tilde fence\n"
        "~~~\n"
        "### Deep Heading\n";
    mdEd.pt.initEmpty();
    mdEd.pt.insert(0, mdDoc);
    mdEd.rebuildLineStarts();
    mdEd.setLanguageMode("md", "Markdown");

    CHECK(execTracked(mdEd, CommandId::GoToSymbol, 0), "GoToSymbol(0) loads symbols and enters @ mode");
    CHECK(mdEd.commandPalette.mode == MiuCore::PaletteMode::Symbols, "palette in Symbols mode");
    CHECK(mdEd.commandPalette.symbols.size() == 3, "extracted 3 real headings and skipped 3 fenced comments");
    if (mdEd.commandPalette.symbols.size() == 3) {
        CHECK(mdEd.commandPalette.symbols[0].label == "Title Heading" && mdEd.commandPalette.symbols[0].kind == "H1" && mdEd.commandPalette.symbols[0].line == 1, "H1 extracted");
        CHECK(mdEd.commandPalette.symbols[1].label == "Section Two" && mdEd.commandPalette.symbols[1].kind == "H2" && mdEd.commandPalette.symbols[1].line == 7, "H2 stripped closing ###");
        CHECK(mdEd.commandPalette.symbols[2].label == "Deep Heading" && mdEd.commandPalette.symbols[2].kind == "H3" && mdEd.commandPalette.symbols[2].line == 11, "H3 extracted after tilde fence");
    }

    mdEd.commandPalette.search("@Deep");
    CHECK(mdEd.commandPalette.count >= 1 && mdEd.commandPalette.currentAuxArg() == 11, "@Deep resolves to line 11");
    CHECK(mdEd.commandPalette.resultBadge(0, true) == "H3 :11", "symbol badge shows kind and line");
    CHECK(execTracked(mdEd, CommandId::GoToSymbol, mdEd.commandPalette.currentAuxArg()), "jump to @Deep heading");
    CHECK(mdEd.getLineIdx(mdEd.cursors[0].head) == 10, "caret moved to 0-based line 10 (1-based line 11)");

    // 2. Multi-language code symbol extraction (C++, Python, Rust, Go, TypeScript)
    const std::string codeDoc =
        "// Leading comment: class IgnoredComment {}\n"
        "/* Multi-line comment\n"
        "   struct IgnoredInBlockComment {\n"
        "*/\n"
        "namespace EngineCore {\n"
        "class ForwardOnly;\n"
        "struct WidgetState {\n"
        "    int x = 0;\n"
        "};\n"
        "enum class RenderMode {\n"
        "    Fast\n"
        "};\n"
        "int computeScore(int a, int b) {\n"
        "    if (a > b) {\n"
        "        return a;\n"
        "    }\n"
        "    return b;\n"
        "}\n"
        "pub fn parse_tokens(input: &str) -> bool {\n"
        "    true\n"
        "}\n"
        "func (s *Server) ServeHTTP(w Response, r Request) {\n"
        "}\n"
        "async def fetch_user_profile(uid):\n"
        "    return uid\n"
        "}\n";
    PieceTable codePt;
    codePt.initEmpty();
    codePt.insert(0, codeDoc);
    auto syms = MiuCore::extractPaletteSymbols(codePt, "cpp");
    auto hasSym = [&](std::string_view name, std::string_view kind, int line) {
        for (const auto& s : syms) {
            if (s.label == name && s.kind == kind && s.line == line) return true;
        }
        return false;
    };
    CHECK(hasSym("EngineCore", "module", 5), "namespace extracted");
    CHECK(!hasSym("ForwardOnly", "class", 6), "forward declaration ignored");
    CHECK(!hasSym("IgnoredComment", "class", 1), "line comment ignored");
    CHECK(!hasSym("IgnoredInBlockComment", "struct", 3), "block comment ignored");
    CHECK(hasSym("WidgetState", "struct", 7), "struct extracted");
    CHECK(hasSym("RenderMode", "enum", 10), "enum class extracted");
    CHECK(hasSym("computeScore", "fn", 13), "C++ function extracted while if(...) ignored");
    CHECK(hasSym("parse_tokens", "fn", 19), "Rust pub fn extracted");
    CHECK(hasSym("ServeHTTP", "fn", 22), "Go receiver method extracted");
    CHECK(hasSym("fetch_user_profile", "fn", 24), "Python async def extracted");

    // 3. Boundedness check (maxSymbols & maxScanBytes)
    std::string manyHeadings;
    for (int i = 0; i < 400; ++i) manyHeadings += "## Heading " + std::to_string(i) + "\n";
    PieceTable bigPt;
    bigPt.initEmpty();
    bigPt.insert(0, manyHeadings);
    auto capped = MiuCore::extractPaletteSymbols(bigPt, "md");
    CHECK(capped.size() == 256, "symbol extraction capped at 256 symbols");
}

static void editingTests() {
    struct Case { const char* input; const char* output; CommandId id; };
    const Case cases[]={
        {"one  \n  two\nthird","one two\nthird",CommandId::JoinLines},
        {"one\r\n\ttwo\r\n","one two\r\n",CommandId::JoinLines},
        {"日本\r語\r","日本 語\r",CommandId::JoinLines},
        {"last  ","last  ",CommandId::JoinLines},
        {"last  \n","last  \n",CommandId::JoinLines},
        {"a \r\nb\t\rc  \n終端 \t","a\r\nb\rc\n終端",CommandId::TrimWhitespace}
    };
    for(const auto& c:cases) {
        TestEditor e; e.initGraphics(); e.pt.initEmpty(); e.pt.insert(0,c.input); e.rebuildLineStarts(); e.cursors.assign(1,Cursor{});
        CHECK(execTracked(e, c.id),"transform dispatches");
        CHECK(e.pt.getRange(0,e.pt.length())==c.output,"transform preserves expected text/newlines");
        if(std::string(c.input)!=c.output) {
            CHECK(e.undo.undoStack.size()==1,"transform is one undo transaction");
            e.performUndo(); CHECK(e.pt.getRange(0,e.pt.length())==c.input,"undo restores exact bytes");
            e.performRedo(); CHECK(e.pt.getRange(0,e.pt.length())==c.output,"redo restores transform");
        } else CHECK(e.undo.undoStack.empty(),"no-op does not create an undo entry");
    }
    TestEditor e; e.initGraphics();
    const std::string original="a  \nb  \nc  \nd  \n";
    e.pt.initEmpty(); e.pt.insert(0,original); e.rebuildLineStarts();
    e.cursors={{0,3},{8,11}};
    execTracked(e, CommandId::TrimWhitespace);
    CHECK(e.pt.getRange(0,e.pt.length())=="a\nb  \nc\nd  \n","only selected lines trimmed for multiple cursors");
    e.performUndo(); CHECK(e.pt.getRange(0,e.pt.length())==original,"multi-cursor undo restores bytes");
    CHECK(e.cursors.size()==2 && e.cursors[1].anchor==11,"multi-cursor undo restores selections");
    e.cursors={{0,9},{4,14}};
    execTracked(e, CommandId::TrimWhitespace);
    CHECK(e.pt.getRange(0,e.pt.length())=="a\nb\nc\nd\n","overlapping line ranges transformed once");
    e.performUndo(); CHECK(e.pt.getRange(0,e.pt.length())==original,"overlap undo restores bytes");
    e.prepareCommandPalette();
    auto before=e.pt.getRange(0,e.pt.length()); auto cursor=e.cursors.back(); auto undoSize=e.undo.undoStack.size();
    for(const char* q:{"wrap","行",":2","@test","lang:cpp","not a command"}) e.commandPalette.search(q);
    CHECK(e.pt.getRange(0,e.pt.length())==before && e.undo.undoStack.size()==undoSize,"query never edits document/history");
    CHECK(e.cursors.back().head==cursor.head && e.cursors.back().anchor==cursor.anchor,"query preserves selection");
    execTracked(e, CommandId::GoToLine, 999999);
    CHECK(e.cursors[0].head==e.lineStarts.back(),"goto clamps to last line");
    execTracked(e, CommandId::GoToLine, 1);
    CHECK(e.cursors[0].head==0,"goto first line");
    int called=0; e.cbPaletteAction=[&](CommandId id) { ++called; return id==CommandId::Find; };
    CHECK(execTracked(e, CommandId::Find) && called==1,"native host action dispatched exactly once");
    CHECK(!e.executePaletteCommand(static_cast<CommandId>(999)),"unknown command rejected");
}

static void lineOrganizationTests() {
    struct WholeDocCase {
        CommandId id;
        const char* input;
        const char* expected;
        const char* desc;
    };
    const WholeDocCase cases[] = {
        {CommandId::SortLinesAsc, "cherry\r\napple\r\nbanana\r\n", "apple\r\nbanana\r\ncherry\r\n", "SortLinesAsc preserves trailing CRLF"},
        {CommandId::SortLinesAsc, "う\nあ\nい", "あ\nい\nう", "SortLinesAsc UTF-8 without trailing newline"},
        {CommandId::SortLinesDesc, "apple\ncherry\nbanana", "cherry\nbanana\napple", "SortLinesDesc"},
        {CommandId::SortLinesNatural, "item10\nitem2\nitem1\nitem02\nitem20\n", "item02\nitem1\nitem2\nitem10\nitem20\n", "SortLinesNaturalWaitCheck"},
        {CommandId::UniqueLines, "b\na\nb\nc\na\n", "b\na\nc\n", "UniqueLines preserves first-occurrence order"},
        {CommandId::DeleteEmptyLines, "first\r\n   \r\n\t\r\nsecond\r\n\r\n", "first\r\nsecond\r\n", "DeleteEmptyLines strips blank and whitespace-only lines"},
        {CommandId::CollapseBlankLines, "a\n\n\n\nb\n   \n\t\nc", "a\n\nb\n   \nc", "CollapseBlankLines squeezes runs of blank lines to 1"},
        {CommandId::ReverseLines, "one\r\ntwo\r\nthree", "three\r\ntwo\r\none", "ReverseLines without trailing EOL"},
        {CommandId::InsertLineNumbers, "alpha\nbeta\ngamma\n", "1. alpha\n2. beta\n3. gamma\n", "InsertLineNumbers"},
        {CommandId::TabsToSpaces, "\tfoo\n  \tbar\n\t\tbaz\\KEEP\tTAB", "    foo\n    bar\n        baz\\KEEP\tTAB", "TabsToSpaces tab-stop aware leading indentation"},
        {CommandId::SpacesToTabs, "    foo\n      bar\n   baz\n        qux", "\tfoo\n\t  bar\n   baz\n\t\tqux", "SpacesToTabs 4-space leading groups"}
    };

    for (const auto& tc : cases) {
        TestEditor e;
        e.initGraphics();
        e.pt.initEmpty();
        e.pt.insert(0, tc.input);
        e.rebuildLineStarts();
        e.cursors.assign(1, Cursor{0, 0});
        CHECK(execTracked(e, tc.id), tc.desc);
        if (tc.id == CommandId::SortLinesNatural) {
            CHECK(e.pt.getRange(0, e.pt.length()) == "item1\nitem02\nitem2\nitem10\nitem20\n", "SortLinesNatural numeric magnitude order 1 < 02 <= 2 < 10 < 20");
        } else {
            CHECK(e.pt.getRange(0, e.pt.length()) == tc.expected, std::string("exact output for ") + tc.desc);
        }
        CHECK(e.undo.undoStack.size() == 1, std::string("single undo batch for ") + tc.desc);
        e.performUndo();
        CHECK(e.pt.getRange(0, e.pt.length()) == tc.input, std::string("undo exact bytes for ") + tc.desc);
        e.performRedo();
        if (tc.id != CommandId::SortLinesNatural) {
            CHECK(e.pt.getRange(0, e.pt.length()) == tc.expected, std::string("redo exact bytes for ") + tc.desc);
        }
    }

    // QuoteLines toggle round-trip (selected lines + blank line in middle)
    {
        TestEditor e;
        e.initGraphics();
        const std::string orig = "keep top\nhello\n\nworld\nkeep bottom";
        e.pt.initEmpty();
        e.pt.insert(0, orig);
        e.rebuildLineStarts();
        e.cursors.assign(1, Cursor{20, 9}); // selects "hello\n\nworld"
        CHECK(execTracked(e, CommandId::QuoteLines), "QuoteLines quotes selected block");
        CHECK(e.pt.getRange(0, e.pt.length()) == "keep top\n> hello\n>\n> world\nkeep bottom", "QuoteLines adds > prefix");
        e.cursors.assign(1, Cursor{25, 9});
        CHECK(execTracked(e, CommandId::QuoteLines), "QuoteLines toggles off");
        CHECK(e.pt.getRange(0, e.pt.length()) == orig, "QuoteLines unquotes back to exact original");
        e.performUndo();
        CHECK(e.pt.getRange(0, e.pt.length()) == "keep top\n> hello\n>\n> world\nkeep bottom", "QuoteLines undo restores quoted state");
        e.performUndo();
        CHECK(e.pt.getRange(0, e.pt.length()) == orig, "QuoteLines second undo restores original");
    }

    // WrapCodeFence on current line & empty buffer
    {
        TestEditor e;
        e.initGraphics();
        e.newlineStr = "\r\n";
        e.pt.initEmpty();
        e.rebuildLineStarts();
        e.cursors.assign(1, Cursor{0, 0});
        CHECK(execTracked(e, CommandId::WrapCodeFence), "WrapCodeFence on empty buffer");
        CHECK(e.pt.getRange(0, e.pt.length()) == "```\r\n\r\n```", "WrapCodeFence uses document CRLF");
        CHECK(e.cursors[0].head == 5, "WrapCodeFence places caret on inner line");
        e.performUndo();
        CHECK(e.pt.length() == 0, "WrapCodeFence undo restores empty buffer");

        e.pt.insert(0, "line1\r\nint x = 42;\r\nline3");
        e.rebuildLineStarts();
        e.cursors.assign(1, Cursor{10, 10}); // inside line 2
        e.undo.clear();
        CHECK(execTracked(e, CommandId::WrapCodeFence), "WrapCodeFence on current line");
        CHECK(e.pt.getRange(0, e.pt.length()) == "line1\r\n```\r\nint x = 42;\r\n```\r\nline3", "WrapCodeFence wraps current line preserving trailing CRLF");
    }
}

static void textTransformAndCodecTests() {
    // 1. Case transforms (TitleCase, SnakeCase, CamelCase, KebabCase, Uppercase, Lowercase)
    {
        TestEditor e;
        e.initGraphics();
        e.pt.initEmpty();
        e.pt.insert(0, "parseHTTPResponseCode\nhello world");
        e.rebuildLineStarts();

        e.cursors.assign(1, Cursor{21, 0}); // "parseHTTPResponseCode"
        CHECK(execTracked(e, CommandId::SnakeCase), "SnakeCase");
        CHECK(e.pt.getRange(0, e.pt.length()) == "parse_http_response_code\nhello world", "SnakeCase handles acronym boundary");
        CHECK(execTracked(e, CommandId::CamelCase), "CamelCase");
        CHECK(e.pt.getRange(0, e.pt.length()) == "parseHttpResponseCode\nhello world", "CamelCase");
        CHECK(execTracked(e, CommandId::KebabCase), "KebabCase");
        CHECK(e.pt.getRange(0, e.pt.length()) == "parse-http-response-code\nhello world", "KebabCase");

        e.cursors.assign(1, Cursor{e.pt.length(), 25}); // "hello world"
        CHECK(execTracked(e, CommandId::TitleCase), "TitleCase");
        CHECK(e.pt.getRange(25, e.pt.length() - 25) == "Hello World", "TitleCase capitalizes words");
        CHECK(execTracked(e, CommandId::Uppercase), "Uppercase");
        CHECK(e.pt.getRange(25, e.pt.length() - 25) == "HELLO WORLD", "Uppercase");
        CHECK(execTracked(e, CommandId::Lowercase), "Lowercase");
        CHECK(e.pt.getRange(25, e.pt.length() - 25) == "hello world", "Lowercase");
    }

    // 2. Full-width <-> Half-width round-trip (preserving Japanese kana/kanji)
    {
        TestEditor e;
        e.initGraphics();
        const std::string fw = "Ｍｉｕ　２０２６！「テスト・漢字」\n（１２３）";
        const std::string hw = "Miu 2026!「テスト・漢字」\n(123)";
        e.pt.initEmpty();
        e.pt.insert(0, fw);
        e.rebuildLineStarts();
        e.cursors.assign(1, Cursor{0, 0}); // No selection -> whole document
        CHECK(execTracked(e, CommandId::FullwidthToHalfwidth), "FullwidthToHalfwidth whole doc");
        CHECK(e.pt.getRange(0, e.pt.length()) == hw, "Fullwidth ASCII converted while Japanese punctuation/kana preserved");
        CHECK(execTracked(e, CommandId::HalfwidthToFullwidth), "HalfwidthToFullwidth whole doc");
        CHECK(e.pt.getRange(0, e.pt.length()) == fw, "HalfwidthToFullwidth lossless round-trip");
    }

    // 3. JSON Format & Minify + Malformed JSON Resilience + Deep Nesting Fuzz Safety
    {
        TestEditor e;
        e.initGraphics();
        e.newlineStr = "\n";
        e.pt.initEmpty();
        e.pt.insert(0, "{\"title\":\"日本語\",\"items\":[1,-2.5e3,true,false,null,{},[]]}");
        e.rebuildLineStarts();
        e.cursors.assign(1, Cursor{0, 0});
        CHECK(execTracked(e, CommandId::JsonFormat), "JsonFormat dispatches");
        const std::string expectedPretty =
            "{\n"
            "  \"title\": \"日本語\",\n"
            "  \"items\": [\n"
            "    1,\n"
            "    -2.5e3,\n"
            "    true,\n"
            "    false,\n"
            "    null,\n"
            "    {},\n"
            "    []\n"
            "  ]\n"
            "}";
        CHECK(e.pt.getRange(0, e.pt.length()) == expectedPretty, "JsonFormat RFC 8259 2-space indent with compact empty {}/[]");
        CHECK(execTracked(e, CommandId::JsonMinify), "JsonMinify dispatches");
        CHECK(e.pt.getRange(0, e.pt.length()) == "{\"title\":\"日本語\",\"items\":[1,-2.5e3,true,false,null,{},[]]}", "JsonMinify exact compact output");

        // Malformed JSON must NOT mutate buffer or push undo!
        for (const char* badJson : {"{bad:1}", "{\"a\":1,}", "[1,2,]", "{\"a\":1} extra", "", "\"unterminated"}) {
            e.pt.initEmpty();
            e.pt.insert(0, badJson);
            e.rebuildLineStarts();
            e.undo.clear();
            e.cursors.assign(1, Cursor{0, 0});
            CHECK(execTracked(e, CommandId::JsonFormat), "JsonFormat handles invalid input gracefully");
            CHECK(e.pt.getRange(0, e.pt.length()) == badJson && e.undo.undoStack.empty(), "invalid JSON leaves document and undo untouched");
        }
        // Deep nesting > 2048 brackets rejected iteratively without stack overflow
        std::string deep(3000, '[');
        deep.append(3000, ']');
        auto deepRes = MiuCore::transformPaletteText(deep, MiuCore::PaletteTextOp::JsonFormat);
        CHECK(!deepRes.ok, "excessive JSON depth rejected safely without recursion crash");
    }

    // 4. Base64, URL, HTML Encode & Decode + Invalid Input Rejection
    {
        TestEditor e;
        e.initGraphics();
        const std::string sample = "miu 東京 <a href=\"x&y\">'100%'</a> 😀";
        e.pt.initEmpty();
        e.pt.insert(0, sample);
        e.rebuildLineStarts();
        e.cursors.assign(1, Cursor{e.pt.length(), 0});

        CHECK(execTracked(e, CommandId::Base64Encode), "Base64Encode");
        std::string b64 = e.pt.getRange(0, e.pt.length());
        CHECK(b64 != sample && b64.find(' ') == std::string::npos, "Base64 encoded cleanly");
        e.cursors.assign(1, Cursor{e.pt.length(), 0});
        CHECK(execTracked(e, CommandId::Base64Decode), "Base64Decode");
        CHECK(e.pt.getRange(0, e.pt.length()) == sample, "Base64 round-trip exact");

        e.cursors.assign(1, Cursor{e.pt.length(), 0});
        CHECK(execTracked(e, CommandId::UrlEncode), "UrlEncode");
        std::string urlEnc = e.pt.getRange(0, e.pt.length());
        CHECK(urlEnc.find("%E6%9D%B1%E4%BA%AC") != std::string::npos, "UTF-8 percent-encoded");
        e.cursors.assign(1, Cursor{e.pt.length(), 0});
        CHECK(execTracked(e, CommandId::UrlDecode), "UrlDecode");
        CHECK(e.pt.getRange(0, e.pt.length()) == sample, "URL round-trip exact");

        e.cursors.assign(1, Cursor{e.pt.length(), 0});
        CHECK(execTracked(e, CommandId::HtmlEscape), "HtmlEscape");
        std::string htmlEsc = e.pt.getRange(0, e.pt.length());
        CHECK(htmlEsc.find("&lt;a href=&quot;x&amp;y&quot;&gt;&#39;100%&#39;&lt;/a&gt;") != std::string::npos, "HTML entities escaped");
        e.cursors.assign(1, Cursor{e.pt.length(), 0});
        CHECK(execTracked(e, CommandId::HtmlUnescape), "HtmlUnescape");
        CHECK(e.pt.getRange(0, e.pt.length()) == sample, "HTML round-trip exact");

        // Numeric & hex HTML entities
        auto numHtml = MiuCore::transformPaletteText("&#12354;&#x1F600;&nbsp;&unknown;", MiuCore::PaletteTextOp::HtmlUnescape);
        CHECK(numHtml.ok && numHtml.text == "あ😀\xC2\xA0&unknown;", "HTML numeric/hex/nbsp/unknown entity handling");

        // Invalid Base64 & invalid URL decode do not mutate buffer
        e.pt.initEmpty();
        e.pt.insert(0, "%%%invalid");
        e.rebuildLineStarts();
        e.undo.clear();
        e.cursors.assign(1, Cursor{e.pt.length(), 0});
        execTracked(e, CommandId::UrlDecode);
        CHECK(e.pt.getRange(0, e.pt.length()) == "%%%invalid" && e.undo.undoStack.empty(), "invalid URL percent sequence rejected without mutation");

        e.pt.initEmpty();
        e.pt.insert(0, "/w=="); // 0xFF invalid UTF-8
        e.rebuildLineStarts();
        e.undo.clear();
        e.cursors.assign(1, Cursor{e.pt.length(), 0});
        execTracked(e, CommandId::Base64Decode);
        CHECK(e.pt.getRange(0, e.pt.length()) == "/w==" && e.undo.undoStack.empty(), "non-UTF-8 Base64 rejected without corrupting PieceTable");
    }
}

static void editorActionsAndUtilitiesTests() {
    // 1. Core file/clipboard/view/zoom/help/undo/redo commands
    {
        TestEditor e;
        e.initGraphics();
        std::string clipBuf;
        e.cbSetClipboard = [&](const std::string& s, bool) { clipBuf = s; };
        e.cbGetClipboard = [&](bool& isRect) { isRect = false; return clipBuf; };
        bool openCalled = false, saveAsCalled = false;
        e.cbOpenFile = [&]() { openCalled = true; return true; };
        e.cbSaveFileAs = [&]() { saveAsCalled = true; return true; };

        CHECK(execTracked(e, CommandId::NewFile), "NewFile");
        e.insertAtCursors("alpha\nbeta\ngamma");
        CHECK(execTracked(e, CommandId::Undo), "Undo");
        CHECK(e.pt.length() == 0, "Undo cleared insert");
        CHECK(execTracked(e, CommandId::Redo), "Redo");
        CHECK(e.pt.getRange(0, e.pt.length()) == "alpha\nbeta\ngamma", "Redo restored insert");

        CHECK(execTracked(e, CommandId::SelectAll), "SelectAll");
        CHECK(e.cursors[0].start() == 0 && e.cursors[0].end() == e.pt.length(), "SelectAll selected entire document");
        CHECK(execTracked(e, CommandId::Copy), "Copy");
        CHECK(clipBuf == "alpha\nbeta\ngamma", "Copy wrote selection to clipboard");
        CHECK(execTracked(e, CommandId::Cut), "Cut");
        CHECK(e.pt.length() == 0, "Cut removed selected text");
        CHECK(execTracked(e, CommandId::Paste), "Paste");
        CHECK(e.pt.getRange(0, e.pt.length()) == "alpha\nbeta\ngamma", "Paste restored clipboard text");

        CHECK(execTracked(e, CommandId::Open), "Open");
        CHECK(openCalled, "Open callback invoked");
        CHECK(execTracked(e, CommandId::SaveAs), "SaveAs");
        CHECK(saveAsCalled, "SaveAs callback invoked");

        auto savePath = miu_test::tempRoot() / "palette_save_test.txt";
        e.currentFilePath = savePath.wstring();
        CHECK(execTracked(e, CommandId::Save), "Save to currentFilePath");
        CHECK(std::filesystem::exists(savePath), "Save wrote file on disk");

        CHECK(execTracked(e, CommandId::Replace), "Replace sets replace mode");
        CHECK(e.isReplaceMode, "isReplaceMode true");
        e.cbPaletteAction = nullptr;
        CHECK(execTracked(e, CommandId::Find), "Find clears replace mode");
        CHECK(!e.isReplaceMode, "isReplaceMode false");

        bool prevWrap = e.wordWrapEnabled;
        CHECK(execTracked(e, CommandId::WordWrap), "WordWrap");
        CHECK(e.wordWrapEnabled != prevWrap, "WordWrap toggled");

        bool prevPreview = e.showPreview;
        CHECK(execTracked(e, CommandId::Preview), "Preview");
        CHECK(e.showPreview != prevPreview, "Preview toggled");

        e.setLanguageMode("cpp", "C++");
        e.cursors.assign(1, Cursor{0, 0});
        CHECK(execTracked(e, CommandId::Comment), "Comment");
        CHECK(e.pt.getRange(0, 2) == "//", "Comment inserted // in C++ mode");
        CHECK(execTracked(e, CommandId::Comment), "Uncomment");
        CHECK(e.pt.getRange(0, 5) == "alpha", "Comment toggled off");

        float f0 = e.currentFontSize;
        CHECK(execTracked(e, CommandId::ZoomIn), "ZoomIn");
        CHECK(e.currentFontSize > f0, "ZoomIn increased font");
        CHECK(execTracked(e, CommandId::ZoomOut), "ZoomOut");
        CHECK(execTracked(e, CommandId::ZoomReset), "ZoomReset");
        CHECK(e.currentFontSize == 14.0f, "ZoomReset restored 14pt");
        e.defaultFontSize = 23.5f;
        e.uiScaleFactor = 23.5f / 14.0f;
        e.updateFont(30.0f);
        CHECK(execTracked(e, CommandId::ZoomReset), "ZoomReset with accessibility defaultFontSize");
        CHECK(e.currentFontSize == 23.5f, "ZoomReset restored accessibility defaultFontSize (23.5pt)");
        e.defaultFontSize = 14.0f;
        e.uiScaleFactor = 1.0f;
        CHECK(execTracked(e, CommandId::ZoomReset), "ZoomReset back to 14pt");
        CHECK(e.currentFontSize == 14.0f, "ZoomReset restored 14pt after accessibility reset");
        CHECK(execTracked(e, CommandId::Help), "Help");
        CHECK(e.showHelpPopup, "Help opened popup");
    }

    // 2. Line manipulation, Emmet, Multi-cursor, Bracket, Navigation, Search Next/Prev, Window & Mode toggles
    {
        TestEditor e;
        e.initGraphics();
        e.pt.initEmpty();
        e.pt.insert(0, "one\ntwo\nthree");
        e.rebuildLineStarts();
        e.cursors.assign(1, Cursor{4, 4}); // "two"

        CHECK(execTracked(e, CommandId::MoveLineUp), "MoveLineUp");
        CHECK(e.pt.getRange(0, e.pt.length()) == "two\none\nthree", "MoveLineUp swapped line 2 and 1");
        CHECK(execTracked(e, CommandId::MoveLineDown), "MoveLineDown");
        CHECK(e.pt.getRange(0, e.pt.length()) == "one\ntwo\nthree", "MoveLineDown swapped back");

        CHECK(execTracked(e, CommandId::DuplicateLineDown), "DuplicateLineDown");
        CHECK(e.pt.getRange(0, e.pt.length()) == "one\ntwo\ntwo\nthree", "DuplicateLineDown");
        e.performUndo();
        e.cursors.assign(1, Cursor{4, 4});
        CHECK(execTracked(e, CommandId::DuplicateLineUp), "DuplicateLineUp");
        CHECK(e.pt.getRange(0, e.pt.length()) == "one\ntwo\ntwo\nthree", "DuplicateLineUp");

        CHECK(execTracked(e, CommandId::DeleteLine), "DeleteLine");
        CHECK(e.pt.getRange(0, e.pt.length()) == "one\ntwo\nthree", "DeleteLine removed duplicate");

        e.cursors.assign(1, Cursor{0, 0});
        CHECK(execTracked(e, CommandId::IndentLine), "IndentLine");
        CHECK(e.pt.getRange(0, 4) == "\tone", "IndentLine indented line without requiring selection");
        CHECK(execTracked(e, CommandId::OutdentLine), "OutdentLine");
        CHECK(e.pt.getRange(0, 3) == "one", "OutdentLine removed leading indent");

        // EmmetExpand
        e.pt.initEmpty();
        e.pt.insert(0, "ul>li*2");
        e.rebuildLineStarts();
        e.setLanguageMode("html", "HTML");
        e.cursors.assign(1, Cursor{7, 7});
        CHECK(execTracked(e, CommandId::EmmetExpand), "EmmetExpand");
        CHECK(e.pt.getRange(0, e.pt.length()).find("<ul>") != std::string::npos &&
              e.pt.getRange(0, e.pt.length()).find("<li></li>") != std::string::npos, "Emmet expanded ul>li*2");

        // Multi-cursor & selection commands
        e.pt.initEmpty();
        e.pt.insert(0, "word other\nword second\n{ [ (ok) ] }");
        e.rebuildLineStarts();
        e.cursors.assign(1, Cursor{1, 1});
        CHECK(execTracked(e, CommandId::SelectWord), "SelectWord");
        CHECK(e.cursors[0].start() == 0 && e.cursors[0].end() == 4, "SelectWord selected 'word'");
        CHECK(execTracked(e, CommandId::SelectNextOccurrence), "SelectNextOccurrence");
        CHECK(e.cursors.size() == 2, "SelectNextOccurrence added second cursor");
        CHECK(execTracked(e, CommandId::SingleCursor), "SingleCursor");
        CHECK(e.cursors.size() == 1 && !e.cursors[0].hasSelection(), "SingleCursor collapsed to 1 caret");

        e.cursors.assign(1, Cursor{0, 0});
        CHECK(execTracked(e, CommandId::AddCursorBelow), "AddCursorBelow");
        CHECK(e.cursors.size() == 2, "AddCursorBelow added cursor on line 2");
        e.cursors.assign(1, Cursor{e.lineStarts[1], e.lineStarts[1]});
        CHECK(execTracked(e, CommandId::AddCursorAbove), "AddCursorAbove");
        CHECK(e.cursors.size() == 2, "AddCursorAbove added cursor on line 1");

        e.cursors.assign(1, Cursor{1, 1});
        CHECK(execTracked(e, CommandId::SelectLine), "SelectLine");
        CHECK(e.cursors[0].start() == 0 && e.cursors[0].end() == e.lineStarts[1], "SelectLine selected full first line");

        // GoToBracket, GoToBottom, GoToTop, FindNext, FindPrevious
        size_t bracePos = e.pt.getRange(0, e.pt.length()).find('{');
        e.cursors.assign(1, Cursor{bracePos, bracePos});
        CHECK(execTracked(e, CommandId::GoToBracket), "GoToBracket");
        CHECK(e.cursors[0].head == e.pt.length() - 1, "GoToBracket jumped to matching '}'");

        CHECK(execTracked(e, CommandId::GoToTop), "GoToTop");
        CHECK(e.cursors[0].head == 0, "GoToTop moved to 0");
        CHECK(execTracked(e, CommandId::GoToBottom), "GoToBottom");
        CHECK(e.cursors[0].head == e.pt.length(), "GoToBottom moved to EOF");

        e.searchQuery = "word";
        e.cursors.assign(1, Cursor{0, 0});
        CHECK(execTracked(e, CommandId::FindNext), "FindNext");
        CHECK(e.cursors[0].start() == 0 && e.cursors[0].end() == 4, "FindNext matched first 'word'");
        CHECK(execTracked(e, CommandId::FindNext), "FindNext second");
        CHECK(e.cursors[0].start() == 11, "FindNext matched second 'word'");
        CHECK(execTracked(e, CommandId::FindPrevious), "FindPrevious");
        CHECK(e.cursors[0].start() == 0, "FindPrevious returned to first 'word'");

        // Window & overwrite toggles
        bool fullCb = false;
        e.cbToggleFullScreen = [&]() { fullCb = true; };
        CHECK(execTracked(e, CommandId::ToggleAlwaysOnTop), "ToggleAlwaysOnTop");
        CHECK(e.isAlwaysOnTop, "isAlwaysOnTop toggled on");
        CHECK(execTracked(e, CommandId::ToggleFullScreen), "ToggleFullScreen");
        CHECK(e.isFullScreen && fullCb, "ToggleFullScreen toggled and called host");
        CHECK(execTracked(e, CommandId::ToggleOverwriteMode), "ToggleOverwriteMode");
        CHECK(e.isOverwriteMode, "isOverwriteMode toggled on");
        e.cursors.assign(1, Cursor{0, 0});
        e.insertAtCursors("W");
        CHECK(e.pt.getRange(0, 4) == "Word", "Overwrite mode replaced 'w' with 'W'");
        CHECK(execTracked(e, CommandId::ToggleOverwriteMode), "ToggleOverwriteMode off");
        CHECK(!e.isOverwriteMode, "isOverwriteMode toggled off");
    }

    // 3. Line Endings, Encodings, ReloadFromDisk, ReopenWithUtf8/ShiftJis, ClearRecentFiles
    {
        TestEditor e;
        e.initGraphics();
        e.pt.initEmpty();
        e.pt.insert(0, "a\r\nb\rc\nd");
        e.rebuildLineStarts();
        e.cursors.assign(1, Cursor{5, 5}); // points at 'c' (after "a\r\nb\r")

        CHECK(execTracked(e, CommandId::LineEndingLF), "LineEndingLF");
        CHECK(e.newlineStr == "\n" && e.pt.getRange(0, e.pt.length()) == "a\nb\nc\nd", "normalized to LF");
        CHECK(e.pt.charAt(e.cursors[0].head) == 'c', "cursor stayed on 'c' across CRLF->LF");

        CHECK(execTracked(e, CommandId::LineEndingCRLF), "LineEndingCRLF");
        CHECK(e.newlineStr == "\r\n" && e.pt.getRange(0, e.pt.length()) == "a\r\nb\r\nc\r\nd", "normalized to CRLF");
        CHECK(e.pt.charAt(e.cursors[0].head) == 'c', "cursor stayed on 'c' across LF->CRLF");

        CHECK(execTracked(e, CommandId::LineEndingCR), "LineEndingCR");
        CHECK(e.newlineStr == "\r" && e.pt.getRange(0, e.pt.length()) == "a\rb\rc\rd", "normalized to CR");

        // Save in all 5 encodings & test Reopen / Reload / ClearRecentFiles
        auto encFile = miu_test::tempRoot() / "encoding_test.txt";
        e.pt.initEmpty();
        e.pt.insert(0, "日本語テスト\n");
        e.rebuildLineStarts();
        e.currentFilePath = encFile.wstring();

        CHECK(execTracked(e, CommandId::EncodingUtf8Bom), "EncodingUtf8Bom");
        CHECK(e.saveFile(e.currentFilePath), "save UTF-8 BOM");
        {
            std::ifstream ifs(encFile, std::ios::binary);
            std::string bytes((std::istreambuf_iterator<char>(ifs)), {});
            CHECK(bytes.size() > 3 && (unsigned char)bytes[0] == 0xEF && (unsigned char)bytes[1] == 0xBB && (unsigned char)bytes[2] == 0xBF, "UTF-8 BOM header written");
        }

        CHECK(execTracked(e, CommandId::EncodingUtf16LE), "EncodingUtf16LE");
        CHECK(e.saveFile(e.currentFilePath), "save UTF-16LE");
        {
            std::ifstream ifs(encFile, std::ios::binary);
            std::string bytes((std::istreambuf_iterator<char>(ifs)), {});
            CHECK(bytes.size() >= 4 && (unsigned char)bytes[0] == 0xFF && (unsigned char)bytes[1] == 0xFE, "UTF-16LE BOM written");
        }

        CHECK(execTracked(e, CommandId::EncodingUtf16BE), "EncodingUtf16BE");
        CHECK(e.saveFile(e.currentFilePath), "save UTF-16BE");
        {
            std::ifstream ifs(encFile, std::ios::binary);
            std::string bytes((std::istreambuf_iterator<char>(ifs)), {});
            CHECK(bytes.size() >= 4 && (unsigned char)bytes[0] == 0xFE && (unsigned char)bytes[1] == 0xFF, "UTF-16BE BOM written");
        }

        CHECK(execTracked(e, CommandId::EncodingShiftJis), "EncodingShiftJis");
        CHECK(e.saveFile(e.currentFilePath), "save Shift_JIS");
        CHECK(execTracked(e, CommandId::ReopenWithShiftJis), "ReopenWithShiftJis");
        CHECK(e.pt.getRange(0, e.pt.length()) == "日本語テスト\n", "ReopenWithShiftJis decoded exact Japanese text");

        CHECK(execTracked(e, CommandId::EncodingUtf8), "EncodingUtf8");
        CHECK(e.saveFile(e.currentFilePath), "save UTF-8 no BOM");
        CHECK(execTracked(e, CommandId::ReopenWithUtf8), "ReopenWithUtf8");
        CHECK(e.pt.getRange(0, e.pt.length()) == "日本語テスト\n", "ReopenWithUtf8 decoded exact UTF-8 text");

        // Modify file externally on disk and run ReloadFromDisk
        {
            std::ofstream ofs(encFile, std::ios::binary | std::ios::trunc);
            ofs << "disk updated content\n";
        }
        CHECK(execTracked(e, CommandId::ReloadFromDisk), "ReloadFromDisk");
        CHECK(e.pt.getRange(0, e.pt.length()) == "disk updated content\n", "ReloadFromDisk loaded external update");

        e.addToRecentFiles(miu_test::utf8Path(encFile));
        CHECK(!e.recentFiles.empty(), "recentFiles populated");
        CHECK(execTracked(e, CommandId::ClearRecentFiles), "ClearRecentFiles");
        CHECK(e.recentFiles.empty(), "ClearRecentFiles emptied history");
    }

    // 4. Timestamps, Multi-cursor UUID v4, Stats, Path, Reveal, Theme, Preview HTML & SVG
    {
        TestEditor e;
        e.initGraphics();
        std::string clipBuf;
        std::string revealedPath;
        std::string exportedHtml;
        int lastThemeMode = -1;
        e.cbSetClipboard = [&](const std::string& s, bool) { clipBuf = s; };
        e.cbRevealInFolder = [&](const std::string& p) { revealedPath = p; return true; };
        e.cbExportPreviewHtml = [&](const std::string& h) { exportedHtml = h; return true; };
        e.cbApplyThemeOverride = [&](int m) { lastThemeMode = m; };

        e.pt.initEmpty();
        e.rebuildLineStarts();
        e.cursors.assign(1, Cursor{0, 0});
        CHECK(execTracked(e, CommandId::InsertTimestamp), "InsertTimestamp");
        std::string ts = e.pt.getRange(0, e.pt.length());
        CHECK(ts.size() == 19 && ts[4] == '-' && ts[7] == '-' && ts[10] == ' ' && ts[13] == ':' && ts[16] == ':', "YYYY-MM-DD HH:MM:SS format");

        e.pt.initEmpty();
        e.rebuildLineStarts();
        e.cursors.assign(1, Cursor{0, 0});
        CHECK(execTracked(e, CommandId::InsertIsoTimestamp), "InsertIsoTimestamp");
        std::string iso = e.pt.getRange(0, e.pt.length());
        CHECK(iso.size() >= 20 && iso[4] == '-' && iso[10] == 'T' && (iso.back() == 'Z' || iso[19] == '+' || iso[19] == '-'), "ISO 8601 timestamp format");

        // Multi-cursor UUID v4: 2 cursors must insert 2 distinct valid UUIDs in 1 Undo batch!
        e.pt.initEmpty();
        e.pt.insert(0, "id1=\nid2=");
        e.rebuildLineStarts();
        e.undo.clear();
        e.cursors = {Cursor{4, 4}, Cursor{9, 9}};
        CHECK(execTracked(e, CommandId::InsertUuid), "InsertUuid multi-cursor");
        CHECK(e.undo.undoStack.size() == 1, "multi-cursor InsertUuid is 1 undo step");
        std::string uuidDoc = e.pt.getRange(0, e.pt.length());
        CHECK(uuidDoc.size() == 4 + 36 + 5 + 36, "2 UUIDs inserted");
        std::string u1 = uuidDoc.substr(4, 36);
        std::string u2 = uuidDoc.substr(4 + 36 + 5, 36);
        CHECK(isValidUuidV4(u1) && isValidUuidV4(u2) && u1 != u2, "both UUIDs are valid RFC 4122 v4 and distinct");
        e.performUndo();
        CHECK(e.pt.getRange(0, e.pt.length()) == "id1=\nid2=", "Undo restores both cursors cleanly");

        // DocumentStats
        e.pt.initEmpty();
        e.pt.insert(0, "東京タワー 2026\nHello 😀");
        e.rebuildLineStarts();
        e.cursors.assign(1, Cursor{15, 0}); // selects "東京タワー" (5 UTF-8 chars, 15 bytes)
        CHECK(execTracked(e, CommandId::DocumentStats), "DocumentStats");
        auto st = MiuCore::computeDocumentStats(e.pt, e.cursors, e.lineStarts.size());
        CHECK(st.hasSelection && st.selChars == 5 && st.selWords == 1 && st.selBytes == 15, "selection UTF-8 codepoint & byte stats exact");
        CHECK(st.lines == 2 && st.words == 4 && st.chars == 18, "document UTF-8 codepoint (including 4-byte emoji as 1 char) & word stats exact");

        // CopyFilePath & RevealInFolder
        e.currentFilePath = L"/workspace/docs/readme.md";
        CHECK(execTracked(e, CommandId::CopyFilePath), "CopyFilePath");
        CHECK(clipBuf == "/workspace/docs/readme.md", "CopyFilePath copied path");
        CHECK(execTracked(e, CommandId::RevealInFolder), "RevealInFolder");
        CHECK(revealedPath == "/workspace/docs/readme.md", "RevealInFolder invoked host with path");

        // ToggleTheme & ThemeSystem
        bool initDark = e.isDarkMode;
        CHECK(execTracked(e, CommandId::ToggleTheme), "ToggleTheme");
        CHECK(e.isDarkMode != initDark && (lastThemeMode == 1 || lastThemeMode == 2), "ToggleTheme flipped theme");
        CHECK(execTracked(e, CommandId::ThemeSystem), "ThemeSystem");
        CHECK(e.themeModeOverride == 0 && lastThemeMode == 0, "ThemeSystem reset override to 0");

        // ExportPreviewHtml & CopyPreviewSvg (with KaTeX radical BEFORE Mermaid diagram!)
        e.setLanguageMode("md", "Markdown");
        e.pt.initEmpty();
        e.pt.insert(0,
            "# Diagram Report\n\n"
            "Formula: $\\sqrt{x^2 + 1}$\n\n"
            "```mermaid\n"
            "graph LR\n"
            "  Start --> Finish\n"
            "```\n");
        e.rebuildLineStarts();

        CHECK(execTracked(e, CommandId::ExportPreviewHtml), "ExportPreviewHtml");
        CHECK(exportedHtml.find("<!DOCTYPE html>") != std::string::npos, "exported full HTML document");
        CHECK(exportedHtml.find("Content-Security-Policy") == std::string::npos, "standalone HTML stripped restrictive WebView CSP");
        CHECK(exportedHtml.find("<script nonce=") == std::string::npos, "standalone HTML stripped internal WebView IPC script");
        CHECK(exportedHtml.find("Diagram Report") != std::string::npos, "standalone HTML contains rendered Markdown");

        clipBuf.clear();
        CHECK(execTracked(e, CommandId::CopyPreviewSvg), "CopyPreviewSvg");
        CHECK(clipBuf.find("<svg") == 0 && clipBuf.find("pele") != std::string::npos && clipBuf.find("Finish") != std::string::npos,
              "CopyPreviewSvg extracted Mermaid diagram SVG rather than KaTeX radical SVG");
    }

    // Verify 100% of all 96 CommandIds were executed and tested!
    CHECK(g_executedCommands.size() == MiuCore::commandCount,
          "100% of all 96 Command Palette commands executed in automated test suite (actual=" + std::to_string(g_executedCommands.size()) + ")");
}

static void transformFuzzTests() {
    std::mt19937 rng(20261210);
    const CommandId fuzzCmds[] = {
        CommandId::JoinLines, CommandId::TrimWhitespace,
        CommandId::SortLinesAsc, CommandId::SortLinesDesc, CommandId::SortLinesNatural,
        CommandId::UniqueLines, CommandId::DeleteEmptyLines, CommandId::CollapseBlankLines,
        CommandId::ReverseLines, CommandId::InsertLineNumbers,
        CommandId::TitleCase, CommandId::SnakeCase, CommandId::CamelCase, CommandId::KebabCase,
        CommandId::FullwidthToHalfwidth, CommandId::HalfwidthToFullwidth,
        CommandId::TabsToSpaces, CommandId::SpacesToTabs, CommandId::QuoteLines, CommandId::WrapCodeFence,
        CommandId::LineEndingLF, CommandId::LineEndingCRLF, CommandId::LineEndingCR,
        CommandId::JsonFormat, CommandId::JsonMinify,
        CommandId::Base64Encode, CommandId::Base64Decode,
        CommandId::UrlEncode, CommandId::UrlDecode,
        CommandId::HtmlEscape, CommandId::HtmlUnescape,
        CommandId::InsertUuid
    };
    const char* tokens[] = {
        "alpha", "beta10", "beta2", "HTTPCode", "　全角１２３！", "東京", "😀",
        "   ", "\t\t", "{\"k\":1}", "&lt;tag&gt;", "%E3%81%82", "SGVsbG8=",
        "\n", "\r\n", "\r"
    };

    // Also fuzz strict-weak-ordering of naturalCompare directly on 150 random strings
    std::vector<std::string> natPool;
    for (int i = 0; i < 150; ++i) {
        std::string s;
        int parts = 1 + (rng() % 5);
        for (int p = 0; p < parts; ++p) {
            if (rng() % 2) s += std::string(rng() % 4, '0') + std::to_string(rng() % 1000);
            else s += tokens[rng() % 7];
        }
        natPool.push_back(std::move(s));
    }
    std::sort(natPool.begin(), natPool.end(), [](const std::string& a, const std::string& b) {
        return MiuCore::PaletteEditDetail::naturalCompare(a, b) < 0;
    });
    for (size_t i = 0; i < natPool.size(); ++i) {
        CHECK(MiuCore::PaletteEditDetail::naturalCompare(natPool[i], natPool[i]) == 0, "naturalCompare irreflexive");
        if (i + 1 < natPool.size()) {
            int ab = MiuCore::PaletteEditDetail::naturalCompare(natPool[i], natPool[i + 1]);
            int ba = MiuCore::PaletteEditDetail::naturalCompare(natPool[i + 1], natPool[i]);
            CHECK(ab <= 0 && ba >= 0 && (ab == -ba), "naturalCompare antisymmetric & sorted");
        }
    }

    for (int iter = 0; iter < 1500; ++iter) {
        TestEditor e;
        e.initGraphics();
        std::string doc;
        int nTok = static_cast<int>(rng() % 14);
        for (int t = 0; t < nTok; ++t) doc += tokens[rng() % (sizeof(tokens) / sizeof(tokens[0]))];
        e.pt.initEmpty();
        e.pt.insert(0, doc);
        e.rebuildLineStarts();
        e.undo.clear();

        auto snapBoundary = [&](size_t p) {
            p = std::min(p, doc.size());
            while (p > 0 && p < doc.size() && (static_cast<unsigned char>(doc[p]) & 0xC0) == 0x80) --p;
            if (p > 0 && p < doc.size() && doc[p - 1] == '\r' && doc[p] == '\n') --p;
            return p;
        };

        int nCur = 1 + static_cast<int>(rng() % 3);
        e.cursors.clear();
        for (int c = 0; c < nCur; ++c) {
            size_t h = doc.empty() ? 0 : snapBoundary(rng() % (doc.size() + 1));
            size_t a = (rng() % 2 == 0 || doc.empty()) ? h : snapBoundary(rng() % (doc.size() + 1));
            e.cursors.push_back(Cursor{h, a});
        }
        e.mergeCursors();
        const auto origCursors = e.cursors;

        CommandId cmd = fuzzCmds[rng() % (sizeof(fuzzCmds) / sizeof(fuzzCmds[0]))];
        e.executePaletteCommand(cmd);

        std::string after = e.pt.getRange(0, e.pt.length());
        CHECK(MiuCore::IsValidUtf8(after.data(), after.size()), "fuzz output is valid UTF-8");
        for (const auto& c : e.cursors) {
            CHECK(c.head <= after.size() && c.anchor <= after.size(), "fuzz cursor within bounds");
            if (c.head < after.size()) CHECK((static_cast<unsigned char>(after[c.head]) & 0xC0) != 0x80, "fuzz cursor head on UTF-8 boundary");
            if (c.anchor < after.size()) CHECK((static_cast<unsigned char>(after[c.anchor]) & 0xC0) != 0x80, "fuzz cursor anchor on UTF-8 boundary");
        }

        if (!e.undo.undoStack.empty()) {
            CHECK(e.undo.undoStack.size() == 1, "fuzz command pushed at most 1 undo batch");
            e.performUndo();
            CHECK(e.pt.getRange(0, e.pt.length()) == doc, "fuzz undo restored exact original bytes");
            CHECK(e.cursors.size() == origCursors.size(), "fuzz undo restored cursor count");
            e.performRedo();
            CHECK(e.pt.getRange(0, e.pt.length()) == after, "fuzz redo restored exact transformed bytes");
        } else {
            CHECK(after == doc, "unchanged undo stack implies byte-identical buffer");
        }
    }
}

static void largeDocumentTest() {
    constexpr size_t bytes=(size_t{1}<<30)+4096;
    auto path=miu_test::tempRoot()/"palette-large.txt";
    { std::ofstream file(path,std::ios::binary); }
#if defined(_WIN32)
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
    DWORD returned=0; DeviceIoControl(file,FSCTL_SET_SPARSE,nullptr,0,nullptr,0,&returned,nullptr);
    LARGE_INTEGER size{}; size.QuadPart=bytes; SetFilePointerEx(file,size,nullptr,FILE_BEGIN); SetEndOfFile(file);
    HANDLE mapping=CreateFileMappingW(file,nullptr,PAGE_READONLY,0,0,nullptr);
    const char* data=static_cast<const char*>(MapViewOfFile(mapping,FILE_MAP_READ,0,0,bytes));
#else
    int file=::open(path.c_str(),O_RDWR);
    int truncateResult=ftruncate(file,static_cast<off_t>(bytes)); CHECK(truncateResult==0,"large sparse file created");
    const char* data=static_cast<const char*>(mmap(nullptr,bytes,PROT_READ,MAP_PRIVATE,file,0));
    if(data==MAP_FAILED) data=nullptr;
#endif
    CHECK(data!=nullptr,"file larger than 1 GiB mapped");
    if(data) {
        TestEditor e; e.pt.initFromFile(data,bytes); e.cursors.assign(1,Cursor{bytes-1,bytes-1});
        e.lineStarts={0};
        const char* queries[]={"wrap","jl","ttw","preview","検索","",":999"};
        auto start=std::chrono::steady_clock::now();
        size_t count=0;
        for(int i=0;i<14000;++i) { if(i%7==0) e.prepareCommandPalette(); e.commandPalette.search(queries[i%7]); count+=e.commandPalette.count; }
        double micros=std::chrono::duration<double,std::micro>(std::chrono::steady_clock::now()-start).count()/14000;
        std::cout<<"Palette search with >1 GiB mmap: "<<micros<<" us/query; checksum "<<count<<'\n';
        CHECK(count>0 && e.pt.length()==bytes && e.cursors[0].head==bytes-1,"large mapped document and cursor untouched");
        CHECK(micros<1000,"search remains sub-millisecond including periodic reopen (generous CI guard)");
    }
#if defined(_WIN32)
    if(data) UnmapViewOfFile(data); if(mapping) CloseHandle(mapping); if(file!=INVALID_HANDLE_VALUE) CloseHandle(file);
#else
    if(data) munmap(const_cast<char*>(data),bytes); if(file>=0) ::close(file);
#endif
}

int main() {
    inputTests();
    modelTests();
    catalogAndAvailabilityTests();
    languageModeTests();
    symbolNavigationTests();
    editingTests();
    lineOrganizationTests();
    textTransformAndCodecTests();
    editorActionsAndUtilitiesTests();
    transformFuzzTests();
    largeDocumentTest();
    return miu_test::finish();
}
