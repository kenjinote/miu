#include "fuzz_common.h"
#include "MiuPreview.h"
#include "Pele.h"
#include "pele/math_engine.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

namespace {

[[noreturn]] void failPreviewSecurityOrSafety(const char* msg, std::string_view detail = {}) {
    std::fprintf(stderr, "[fuzz_preview_pele_math] FAILURE: %s", msg);
    if (!detail.empty()) {
        std::fprintf(stderr, " (detail='%.*s')",
                     static_cast<int>(std::min<size_t>(detail.size(), 120)), detail.data());
    }
    std::fprintf(stderr, "\n");
    std::abort();
}

char asciiLower(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

std::string toLowerAsciiStr(std::string_view sv) {
    std::string out(sv.size(), '\0');
    for (size_t i = 0; i < sv.size(); ++i) out[i] = asciiLower(sv[i]);
    return out;
}

bool isHtmlSpace(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

bool isTagNameChar(char c) noexcept {
    unsigned char u = static_cast<unsigned char>(c);
    return std::isalnum(u) || c == '-' || c == ':' || c == '_';
}

bool isAttrNameChar(char c) noexcept {
    unsigned char u = static_cast<unsigned char>(c);
    return u > 0x20 && c != '=' && c != '>' && c != '/' && c != '"' && c != '\'';
}

// Decode HTML numeric & named character references and strip ASCII control/whitespace
// to catch obfuscated URL schemes like "java&#x09;script:" or "&#106;avascript:".
std::string decodeEntitiesAndStripControlsForSchemeCheck(std::string_view raw) {
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c <= 0x20 || c == 0x7F) continue;
        if (c == '&') {
            if (i + 2 < raw.size() && raw[i + 1] == '#') {
                size_t k = i + 2;
                uint64_t cp = 0;
                bool hasDigits = false;
                if (k < raw.size() && (raw[k] == 'x' || raw[k] == 'X')) {
                    ++k;
                    while (k < raw.size() && std::isxdigit(static_cast<unsigned char>(raw[k]))) {
                        char hc = raw[k++];
                        uint64_t v = (hc >= '0' && hc <= '9') ? (hc - '0')
                                   : (hc >= 'a' && hc <= 'f') ? (hc - 'a' + 10)
                                                              : (hc - 'A' + 10);
                        cp = std::min<uint64_t>(0x110000ULL, (cp << 4) | v);
                        hasDigits = true;
                    }
                } else {
                    while (k < raw.size() && std::isdigit(static_cast<unsigned char>(raw[k]))) {
                        cp = std::min<uint64_t>(0x110000ULL, cp * 10 + static_cast<uint64_t>(raw[k++] - '0'));
                        hasDigits = true;
                    }
                }
                if (hasDigits) {
                    i = (k < raw.size() && raw[k] == ';') ? k : (k - 1);
                    if (cp > 0x20 && cp < 0x7F) {
                        out.push_back(asciiLower(static_cast<char>(cp)));
                    }
                    continue;
                }
            } else {
                size_t semi = raw.find(';', i + 1);
                if (semi != std::string_view::npos && semi - i <= 12) {
                    std::string ent = toLowerAsciiStr(raw.substr(i + 1, semi - (i + 1)));
                    if (ent == "colon") { out.push_back(':'); i = semi; continue; }
                    if (ent == "tab" || ent == "newline") { i = semi; continue; }
                }
            }
        }
        out.push_back(asciiLower(static_cast<char>(c)));
    }
    return out;
}

bool containsNonFiniteToken(std::string_view attrVal) {
    std::string low = toLowerAsciiStr(attrVal);
    return low.find("nan") != std::string::npos || low.find("inf") != std::string::npos;
}

// HTML5-aware security & finite-geometry oracle for rendered Markdown / Pele SVG / MathML output.
void verifySafeRenderedHtmlFragment(std::string_view html, bool checkGeometryAttrs) {
#ifdef MIU_FUZZ_INJECT_TEST_BUG
    if (html.size() > 8 && html.find('!') != std::string_view::npos) {
        failPreviewSecurityOrSafety("Intentional fault-injection verification triggered");
    }
#endif
    const size_t n = html.size();
    size_t i = 0;
    while (i < n) {
        size_t lt = html.find('<', i);
        if (lt == std::string_view::npos) break;

        // Check HTML comment: <!-- ... -->
        if (lt + 4 <= n && html.substr(lt, 4) == "<!--") {
            size_t closeComment = html.find("-->", lt + 4);
            if (closeComment == std::string_view::npos) {
                failPreviewSecurityOrSafety("Unclosed HTML comment in rendered output", html.substr(lt, 40));
            }
            // HTML5 abrupt-closing / "--!>" check
            if (html.substr(lt + 4, closeComment - (lt + 4)).find("--!>") != std::string_view::npos) {
                failPreviewSecurityOrSafety("Ambiguous --!> HTML comment breakout in rendered output");
            }
            i = closeComment + 3;
            continue;
        }

        size_t p = lt + 1;
        if (p >= n) {
            failPreviewSecurityOrSafety("Trailing unescaped '<' at end of rendered HTML");
        }
        if (html[p] == '!' || html[p] == '?') {
            failPreviewSecurityOrSafety("Unexpected declaration/processing instruction in fragment", html.substr(lt, 32));
        }

        bool isClosing = false;
        if (html[p] == '/') {
            isClosing = true;
            ++p;
        }
        size_t nameStart = p;
        while (p < n && isTagNameChar(html[p])) ++p;
        if (p == nameStart) {
            failPreviewSecurityOrSafety("Unescaped raw '<' in rendered HTML text", html.substr(lt, 32));
        }

        const std::string tagName = toLowerAsciiStr(html.substr(nameStart, p - nameStart));
        static const char* const kForbiddenTags[] = {
            "script", "iframe", "frame", "frameset", "object", "embed",
            "applet", "base", "meta", "link", "form", "portal", "noscript"
        };
        for (const char* bad : kForbiddenTags) {
            if (tagName == bad) {
                failPreviewSecurityOrSafety("Forbidden executable/navigation HTML tag emitted", tagName);
            }
        }

        // Parse attributes until closing '>'
        while (p < n) {
            while (p < n && isHtmlSpace(html[p])) ++p;
            if (p >= n) {
                failPreviewSecurityOrSafety("Unclosed HTML tag in rendered output", tagName);
            }
            if (html[p] == '>') {
                ++p;
                break;
            }
            if (html[p] == '/') {
                ++p;
                while (p < n && isHtmlSpace(html[p])) ++p;
                if (p >= n || html[p] != '>') {
                    failPreviewSecurityOrSafety("Malformed self-closing slash in tag", tagName);
                }
                ++p;
                break;
            }
            if (isClosing) {
                failPreviewSecurityOrSafety("Unexpected attribute on closing HTML tag", tagName);
            }

            size_t attrStart = p;
            while (p < n && isAttrNameChar(html[p])) ++p;
            if (p == attrStart) {
                failPreviewSecurityOrSafety("Malformed attribute token in rendered HTML tag", html.substr(lt, 48));
            }
            const std::string attrName = toLowerAsciiStr(html.substr(attrStart, p - attrStart));

            // Forbid all inline event handlers (onclick, onerror, onload, onmouseover, onanimationstart, ...)
            if (attrName.size() >= 3 && attrName[0] == 'o' && attrName[1] == 'n') {
                failPreviewSecurityOrSafety("Inline on* event handler attribute emitted", attrName);
            }
            if (attrName == "srcdoc" || attrName == "formaction") {
                failPreviewSecurityOrSafety("Dangerous attribute emitted", attrName);
            }

            while (p < n && isHtmlSpace(html[p])) ++p;
            std::string_view attrVal;
            if (p < n && html[p] == '=') {
                ++p;
                while (p < n && isHtmlSpace(html[p])) ++p;
                if (p >= n) {
                    failPreviewSecurityOrSafety("Missing attribute value before EOF", attrName);
                }
                if (html[p] == '"' || html[p] == '\'') {
                    char quote = html[p++];
                    size_t valStart = p;
                    while (p < n && html[p] != quote) ++p;
                    if (p >= n) {
                        failPreviewSecurityOrSafety("Unclosed quoted attribute value", attrName);
                    }
                    attrVal = html.substr(valStart, p - valStart);
                    ++p;
                } else {
                    size_t valStart = p;
                    while (p < n && !isHtmlSpace(html[p]) && html[p] != '>') ++p;
                    attrVal = html.substr(valStart, p - valStart);
                }
            }

            if (attrName == "href" || attrName == "src" || attrName == "xlink:href" || attrName == "action") {
                const std::string norm = decodeEntitiesAndStripControlsForSchemeCheck(attrVal);
                if (norm.compare(0, 11, "javascript:") == 0 ||
                    norm.compare(0, 9, "vbscript:") == 0 ||
                    norm.compare(0, 14, "data:text/html") == 0) {
                    failPreviewSecurityOrSafety("Dangerous URI scheme emitted in attribute", attrVal);
                }
            }

            if (checkGeometryAttrs &&
                (attrName == "x" || attrName == "y" || attrName == "width" || attrName == "height" ||
                 attrName == "cx" || attrName == "cy" || attrName == "r" || attrName == "rx" || attrName == "ry" ||
                 attrName == "x1" || attrName == "y1" || attrName == "x2" || attrName == "y2" ||
                 attrName == "viewbox")) {
                if (containsNonFiniteToken(attrVal)) {
                    failPreviewSecurityOrSafety("NaN/Inf emitted in SVG/MathML numeric geometry attribute", attrVal);
                }
            }
        }
        i = p;
    }
}

void verifyFullPreviewShellOnlyHasNonceScript(std::string_view fullHtml, const std::string& expectedNonce) {
    const std::string allowedPrefix = "<script nonce=\"" + expectedNonce + "\">";
    size_t pos = 0;
    int scriptCount = 0;
    const std::string low = toLowerAsciiStr(fullHtml);
    while ((pos = low.find("<script", pos)) != std::string::npos) {
        if (fullHtml.substr(pos, allowedPrefix.size()) != allowedPrefix) {
            failPreviewSecurityOrSafety("Unauthorized <script> tag in Markdown/Mermaid fullHtml shell",
                                        fullHtml.substr(pos, 48));
        }
        ++scriptCount;
        pos += allowedPrefix.size();
    }
    if (scriptCount > 1) {
        failPreviewSecurityOrSafety("Multiple <script> tags found in Markdown/Mermaid fullHtml shell");
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size > 32768) return 0;

    FuzzedDataProvider fdp(data, size);
    const uint8_t mode = fdp.ConsumeIntegralInRange<uint8_t>(0, 3);
    const bool isDark = fdp.ConsumeBool();
    const bool displayMath = fdp.ConsumeBool();
    const uint8_t diagChoice = fdp.ConsumeIntegral<uint8_t>();
    const std::string body = fdp.ConsumeRemainingBytesAsString();

    // 1. LaTeX Math Engine (typesetLatexMath & latexToMathML)
    if (mode == 0 || body.size() <= 1024) {
        const std::string mathInput = body.substr(0, std::min<size_t>(body.size(), 4096));
        const Pele::MathBox box = Pele::detail::typesetLatexMath(mathInput, 16.0, displayMath);
        if (!std::isfinite(box.width) || !std::isfinite(box.height) || box.width < 0.0 || box.height < 0.0) {
            failPreviewSecurityOrSafety("typesetLatexMath produced non-finite or negative dimensions");
        }
        if (!box.html.empty()) verifySafeRenderedHtmlFragment(box.html, true);
        if (!box.svg.empty()) verifySafeRenderedHtmlFragment(box.svg, true);

        const std::string mml = Pele::latexToMathML(mathInput, displayMath);
        if (!mml.empty()) verifySafeRenderedHtmlFragment(mml, true);
    }

    // 2. Pele 33-Diagram Mermaid Engine
    if (mode == 1 || mode == 2) {
        static const char* const kDiagramHeaders[] = {
            "",
            "flowchart TD\n",
            "sequenceDiagram\n",
            "classDiagram\n",
            "stateDiagram-v2\n",
            "erDiagram\n",
            "gantt\n",
            "pie\n",
            "gitGraph\n",
            "mindmap\n",
            "timeline\n",
            "journey\n",
            "sankey-beta\n",
            "quadrantChart\n",
            "xychart-beta\n",
            "block-beta\n",
            "packet-beta\n",
            "kanban\n",
            "architecture-beta\n",
            "C4Context\n",
            "requirementDiagram\n",
            "swimlane\n",
            "usecase\n",
            "agentflow\n",
            "venn\n",
            "wardley-beta\n",
            "railroad\n",
            "radar\n",
            "treemap\n",
            "cynefin\n",
            "treeView\n",
            "eventmodeling\n",
            "info\n",
            "ishikawa\n"
        };
        const char* hdr = kDiagramHeaders[diagChoice % std::size(kDiagramHeaders)];
        std::string mmdSrc = std::string(hdr) + body.substr(0, std::min<size_t>(body.size(), 8192));
        Pele::RenderOptions opts;
        opts.responsive = isDark;
        opts.hasResponsive = true;
        const Pele::RenderResult res = Pele::render(mmdSrc, opts);
        if (res.ok) {
            if (!std::isfinite(res.width) || res.width <= 0.0 ||
                !std::isfinite(res.height) || res.height <= 0.0) {
                failPreviewSecurityOrSafety("Pele::render returned ok with non-positive/non-finite dimensions");
            }
            verifySafeRenderedHtmlFragment(res.svg, true);
            for (const auto& lnk : res.links) {
                const std::string norm = decodeEntitiesAndStripControlsForSchemeCheck(lnk.href);
                if (norm.compare(0, 11, "javascript:") == 0 ||
                    norm.compare(0, 9, "vbscript:") == 0 ||
                    norm.compare(0, 14, "data:text/html") == 0) {
                    failPreviewSecurityOrSafety("Pele::render emitted dangerous link URL scheme", lnk.href);
                }
            }
        }
    }

    // 3. Markdown & Live Preview Shell + Verified Task Checkbox Toggling
    if (mode == 2 || mode == 3 || body.size() <= 1024) {
        static constexpr const char kTestNonce[] = "a1b2c3d4e5f60718293a4b5c6d7e8f90";
        const std::string mdInput = body.substr(0, std::min<size_t>(body.size(), 8192));

        const MiuPreview::PreviewRenderResult mdRes =
            MiuPreview::renderPreview(mdInput, "md", isDark, kTestNonce, false);
        verifySafeRenderedHtmlFragment(mdRes.bodyContent, false);
        verifyFullPreviewShellOnlyHasNonceScript(mdRes.fullHtml, kTestNonce);

        if (mode == 3) {
            const MiuPreview::PreviewRenderResult txtRes =
                MiuPreview::renderPreview(mdInput, "txt", isDark, kTestNonce, false);
            verifySafeRenderedHtmlFragment(txtRes.bodyContent, false);
            verifyFullPreviewShellOnlyHasNonceScript(txtRes.fullHtml, kTestNonce);

            int parsedLine = -1;
            (void)MiuPreview::parseVerifiedTaskToggleMessage(
                mdInput, kTestNonce, "md", mdInput.substr(0, std::min<size_t>(mdInput.size(), 512)), parsedLine, false);

            std::string toggled;
            const int targetLine = static_cast<int>(diagChoice % 32);
            if (MiuPreview::toggleTaskCheckboxInMarkdown(mdInput, targetLine, toggled)) {
                if (toggled.size() != mdInput.size()) {
                    failPreviewSecurityOrSafety("toggleTaskCheckboxInMarkdown changed byte length");
                }
            }
        }
    }

    return 0;
}
