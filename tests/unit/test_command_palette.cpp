#include "miu_test_harness.h"
#include "editor_test_support.h"
#include "MiuPaletteInput.h"
#include <chrono>
#include <random>
#include <set>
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
    p.search("@symbol"); CHECK(p.mode==MiuCore::PaletteMode::Symbols && !p.count,"symbol prefix is reserved explicitly");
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
        p.available=random()%8;
        p.search(query);
        CHECK(p.count<=MiuCore::commandCount && p.query.size()<=256,"arbitrary query bounded");
        std::set<int> unique;
        for(size_t i=0;i<p.count;++i) {
            auto* c=MiuCore::commandDescriptor(p.results[i].id);
            CHECK(c && p.enabled(*c),"random query returns valid enabled command");
            CHECK(unique.insert(static_cast<int>(c->id)).second,"random query has no duplicate commands");
        }
        p.move(static_cast<int>(random()%100)-50);
        CHECK(p.count==0 || p.selected<p.count,"random navigation stays within results");
    }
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
        CHECK(e.executePaletteCommand(c.id),"transform dispatches");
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
    e.executePaletteCommand(CommandId::TrimWhitespace);
    CHECK(e.pt.getRange(0,e.pt.length())=="a\nb  \nc\nd  \n","only selected lines trimmed for multiple cursors");
    e.performUndo(); CHECK(e.pt.getRange(0,e.pt.length())==original,"multi-cursor undo restores bytes");
    CHECK(e.cursors.size()==2 && e.cursors[1].anchor==11,"multi-cursor undo restores selections");
    e.cursors={{0,9},{4,14}};
    e.executePaletteCommand(CommandId::TrimWhitespace);
    CHECK(e.pt.getRange(0,e.pt.length())=="a\nb\nc\nd\n","overlapping line ranges transformed once");
    e.performUndo(); CHECK(e.pt.getRange(0,e.pt.length())==original,"overlap undo restores bytes");
    e.prepareCommandPalette();
    auto before=e.pt.getRange(0,e.pt.length()); auto cursor=e.cursors.back(); auto undoSize=e.undo.undoStack.size();
    for(const char* q:{"wrap","行",":2","@test","not a command"}) e.commandPalette.search(q);
    CHECK(e.pt.getRange(0,e.pt.length())==before && e.undo.undoStack.size()==undoSize,"query never edits document/history");
    CHECK(e.cursors.back().head==cursor.head && e.cursors.back().anchor==cursor.anchor,"query preserves selection");
    e.executePaletteCommand(CommandId::GoToLine,999999);
    CHECK(e.cursors[0].head==e.lineStarts.back(),"goto clamps to last line");
    e.executePaletteCommand(CommandId::GoToLine,1);
    CHECK(e.cursors[0].head==0,"goto first line");
    int called=0; e.cbPaletteAction=[&](CommandId id) { ++called; return id==CommandId::Find; };
    CHECK(e.executePaletteCommand(CommandId::Find) && called==1,"native host action dispatched exactly once");
    CHECK(!e.executePaletteCommand(static_cast<CommandId>(999)),"unknown command rejected");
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
int main() { inputTests(); modelTests(); editingTests(); largeDocumentTest(); return miu_test::finish(); }
