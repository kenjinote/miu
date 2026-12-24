#include "miu_test_harness.h"
#include "MiuCore.h"
#include <string>

using MiuCore::LinkSpan;
using MiuCore::extractLinkAtColumn;

// Hover anywhere inside `text` at `offset` and expect an HttpUrl pointing to
// `expectedTarget`.
static void checkUrl(const std::string& text, size_t offset,
                     const std::string& expectedTarget,
                     const char* label) {
    LinkSpan s = extractLinkAtColumn(text, offset);
    CHECK(s.kind == LinkSpan::Kind::HttpUrl, std::string(label) + ": kind==HttpUrl");
    CHECK(s.target == expectedTarget, std::string(label) + ": target matches");
    CHECK(s.spanBegin <= offset && offset < s.spanEnd,
          std::string(label) + ": offset is inside span");
}

// Hover anywhere inside `text` at `offset` and expect no link.
static void checkNone(const std::string& text, size_t offset,
                      const char* label) {
    LinkSpan s = extractLinkAtColumn(text, offset);
    CHECK(s.kind == LinkSpan::Kind::None, std::string(label) + ": kind==None");
}

int main() {
    // -----------------------------------------------------------------------
    // HTTP / HTTPS URL extraction
    // -----------------------------------------------------------------------

    // Basic https URL -- hover in the middle
    checkUrl("see https://example.com/path for details",
             18,                             // inside "example"
             "https://example.com/path",
             "basic https mid-hover");

    // Hover at the very first byte of the scheme
    checkUrl("https://example.com", 0, "https://example.com",
             "https at offset 0");

    // http scheme
    checkUrl("visit http://foo.org/x?a=1&b=2 now",
             14,
             "http://foo.org/x?a=1&b=2",
             "http with query string");

    // Trailing dot is stripped
    checkUrl("see https://example.com.",
             10,
             "https://example.com",
             "trailing dot stripped");

    // Trailing ) after a markdown link `[text](https://example.com/path(1)?a=1&b=2).`
    // The inner `(1)` is balanced; the outer `)` and `.` belong to Markdown syntax.
    {
        std::string md = "[link](https://example.com/path(1)?a=1&b=2).";
        // Hover on the URL body (e.g. "path")
        LinkSpan s = extractLinkAtColumn(md, 15);
        CHECK(s.kind == LinkSpan::Kind::HttpUrl, "markdown link: kind==HttpUrl");
        CHECK(s.target == "https://example.com/path(1)?a=1&b=2",
              "markdown link: trailing ). stripped");
    }

    // Wikipedia URL with balanced inner parens must be preserved
    checkUrl("see https://en.wikipedia.org/wiki/C_(programming_language) for more",
             10,
             "https://en.wikipedia.org/wiki/C_(programming_language)",
             "wikipedia balanced parens");

    // Two URLs on the same line -- hover on the second one
    {
        std::string two = "a https://first.com b https://second.com/x c";
        // offset 23 is inside "second"
        checkUrl(two, 26, "https://second.com/x", "second URL on line");
        // offset 4 is inside "first"
        checkUrl(two, 4, "https://first.com", "first URL on line");
    }

    // Hover on plain text between two URLs returns None
    {
        std::string gap = "https://a.com   https://b.com";
        checkNone(gap, 14, "gap between two URLs");
    }

    // -----------------------------------------------------------------------
    // Security: non-http(s) schemes must NOT be returned as HttpUrl.
    // javascript: and ms-msdt: have no path characters that look like a path,
    // so they produce no match at all.  file:///... yields a LocalFilePath for
    // the path portion -- the caller is responsible for opening it in-editor
    // rather than dispatching it to ShellExecute / NSWorkspace as a URL.
    // -----------------------------------------------------------------------
    checkNone("javascript:alert(1)", 5, "javascript: rejected as URL");
    checkNone("ms-msdt://foo", 3,       "ms-msdt: rejected as URL");
    {
        // file: is NOT returned as an HttpUrl (the only URL-safe dispatch path).
        std::string fileUrl = "file:///etc/passwd";
        LinkSpan sp = extractLinkAtColumn(fileUrl, 5);
        CHECK(sp.kind != LinkSpan::Kind::HttpUrl,
              "file: scheme is never an HttpUrl");
    }

    // -----------------------------------------------------------------------
    // Local file path extraction
    // -----------------------------------------------------------------------

    // Relative path with line:col (GCC/Clang format)
    {
        std::string s = "include/MiuCore.h:120:5: error: foo";
        LinkSpan sp = extractLinkAtColumn(s, 8); // hover on "MiuCore"
        CHECK(sp.kind == LinkSpan::Kind::LocalFilePath,
              "rel path gcc: kind==LocalFilePath");
        CHECK(sp.target == "include/MiuCore.h", "rel path gcc: target");
        CHECK(sp.line == 120, "rel path gcc: line");
        CHECK(sp.col  == 5,   "rel path gcc: col");
    }

    // Relative path with just :line
    {
        std::string s = "src/main.rs:42 is broken";
        LinkSpan sp = extractLinkAtColumn(s, 5);
        CHECK(sp.kind == LinkSpan::Kind::LocalFilePath, "rel path line only: kind");
        CHECK(sp.target == "src/main.rs", "rel path line only: target");
        CHECK(sp.line == 42, "rel path line only: line");
        CHECK(sp.col  == -1, "rel path line only: col absent");
    }

    // MSVC format: Source.cpp(450,12)
    {
        std::string s = "Source.cpp(450,12): error C2143";
        LinkSpan sp = extractLinkAtColumn(s, 4);
        CHECK(sp.kind == LinkSpan::Kind::LocalFilePath, "msvc path: kind");
        CHECK(sp.target == "Source.cpp", "msvc path: target");
        CHECK(sp.line == 450, "msvc path: line");
        CHECK(sp.col  == 12,  "msvc path: col");
    }

    // MSVC format: file(line) without col
    {
        std::string s = "foo/bar.cpp(99)";
        LinkSpan sp = extractLinkAtColumn(s, 5);
        CHECK(sp.kind == LinkSpan::Kind::LocalFilePath, "msvc no-col: kind");
        CHECK(sp.target == "foo/bar.cpp", "msvc no-col: target");
        CHECK(sp.line == 99, "msvc no-col: line");
        CHECK(sp.col  == -1, "msvc no-col: col absent");
    }

    // Absolute Unix path
    {
        std::string s = "open /usr/local/include/stdio.h please";
        LinkSpan sp = extractLinkAtColumn(s, 10);
        CHECK(sp.kind == LinkSpan::Kind::LocalFilePath, "abs unix: kind");
        CHECK(sp.target == "/usr/local/include/stdio.h", "abs unix: target");
        CHECK(sp.line == -1, "abs unix: no line");
    }

    // Dot-relative path ./foo/bar.cpp
    {
        std::string s = "./foo/bar.cpp:7:3";
        LinkSpan sp = extractLinkAtColumn(s, 2);
        CHECK(sp.kind == LinkSpan::Kind::LocalFilePath, "dot-relative: kind");
        CHECK(sp.target == "./foo/bar.cpp", "dot-relative: target");
        CHECK(sp.line == 7, "dot-relative: line");
        CHECK(sp.col  == 3, "dot-relative: col");
    }

    // Parent-relative path ../include/MiuCore.h
    {
        std::string s = "../include/MiuCore.h:240:12";
        LinkSpan sp = extractLinkAtColumn(s, 5);
        CHECK(sp.kind == LinkSpan::Kind::LocalFilePath, "dotdot-relative: kind");
        CHECK(sp.target == "../include/MiuCore.h", "dotdot-relative: target");
        CHECK(sp.line == 240, "dotdot-relative: line");
        CHECK(sp.col  == 12,  "dotdot-relative: col");
    }

    // -----------------------------------------------------------------------
    // No-match cases
    // -----------------------------------------------------------------------

    // Plain word with no slash -- should not match as a path
    checkNone("hello world", 3, "plain word: no match");

    // Single dot
    checkNone("a . b", 2, "lone dot: no match");

    // Hover past end of line is clamped safely
    {
        std::string s = "hello";
        LinkSpan sp = extractLinkAtColumn(s, 999);
        CHECK(sp.kind == LinkSpan::Kind::None, "past-end offset: no crash");
    }

    // Empty string
    {
        LinkSpan sp = extractLinkAtColumn("", 0);
        CHECK(sp.kind == LinkSpan::Kind::None, "empty string: no match");
    }

    // -----------------------------------------------------------------------
    // Window limit: very long line must not block
    // -----------------------------------------------------------------------
    {
        std::string longLine(10000, 'x');
        // Embed a URL in the middle, then terminate it with a space so the
        // surrounding 'x' padding doesn't extend the URL body.
        const size_t mid = 5000;
        const std::string url = "https://test.example.org/long";
        longLine.replace(mid, url.size(), url);
        longLine[mid + url.size()] = ' '; // terminate with non-URL char
        LinkSpan sp = extractLinkAtColumn(longLine, mid + 10);
        CHECK(sp.kind == LinkSpan::Kind::HttpUrl, "long line URL found");
        CHECK(sp.target == url, "long line URL target correct");
    }

    return miu_test::finish();
}
