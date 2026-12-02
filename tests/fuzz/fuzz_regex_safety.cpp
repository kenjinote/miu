#include "fuzz_common.h"
#include "MiuCore.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <regex>
#include <string>

namespace {

[[noreturn]] void failRegexSafety(const char* msg, const std::string& pattern, double ms) {
    std::fprintf(stderr, "[fuzz_regex_safety] FAILURE: %s (pattern_len=%zu, elapsed=%.2fms)\n",
                 msg, pattern.size(), ms);
    std::abort();
}

double runBoundedRegexPipelineOnce(
    const std::regex& compiled,
    const MiuCore::RegexPreprocessInfo& info,
    const std::string& rawQuery,
    const std::string& subject,
    const std::string& rawFmt)
{
    const auto t0 = std::chrono::steady_clock::now();

    try {
        const bool hasAnyBolCaret = info.hasAnyBolCaret;
        const bool startsWithCaret = (!rawQuery.empty() && rawQuery[0] == '^');
        const bool endsWithDollar = info.endsWithDollar;

        auto searchStart = subject.cbegin();
        std::smatch m;
        size_t currentOffset = 0;
        std::regex_constants::match_flag_type mflags = std::regex_constants::match_default;
        size_t matchIterations = 0;

        while (std::regex_search(searchStart, subject.cend(), m, compiled, mflags)) {
            const size_t matchPos = currentOffset + static_cast<size_t>(m.position());
            const size_t matchLen = static_cast<size_t>(m.length());
            const size_t anchorLen = MiuCore::computeMatchAnchorLen(m, info);
            if (anchorLen > matchLen) {
                failRegexSafety("computeMatchAnchorLen exceeded matchLen", rawQuery, 0.0);
            }
            const size_t contentPos = matchPos + anchorLen;
            const size_t contentLen = matchLen - anchorLen;
            if (contentPos + contentLen > subject.size()) {
                failRegexSafety("Match range exceeded subject bounds", rawQuery, 0.0);
            }

            if (matchIterations < 16 && rawFmt.size() <= 128) {
                (void)MiuCore::formatRegexReplacement(m, subject, contentPos, contentLen, rawFmt, info);
            }
            (void)startsWithCaret;
            (void)endsWithDollar;

            size_t step = matchLen;
            if (step == 0) {
                const bool isBolCaret = (hasAnyBolCaret && !(mflags & std::regex_constants::match_not_bol));
                step = isBolCaret ? 0 : MiuCore::utf8CharLenAt(subject, matchPos);
            }
            if (step == 0 && (mflags & std::regex_constants::match_not_bol)) {
                step = MiuCore::utf8CharLenAt(subject, matchPos);
                if (step == 0) step = 1;
            }
            const size_t relAdvance = static_cast<size_t>(m.position()) + step;
            const size_t rem = static_cast<size_t>(std::distance(searchStart, subject.cend()));
            if (relAdvance > rem) break;
            std::advance(searchStart, static_cast<std::ptrdiff_t>(relAdvance));
            currentOffset += relAdvance;
            mflags |= std::regex_constants::match_not_bol;

            if (++matchIterations >= 256) break;
        }
    } catch (const std::regex_error&) {
        // Execution complexity guard triggered cleanly inside std::regex.
    }

    const auto t1 = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::milli>(t1 - t0).count();
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size == 0 || size > 16384) return 0;

    FuzzedDataProvider fdp(data, size);
    const bool icase = fdp.ConsumeBool();
    const std::string newlineStr = fdp.ConsumeBool() ? "\r\n" : "\n";
    const std::string rawQuery = fdp.ConsumeRandomLengthString(1200);
    const std::string rawReplace = fdp.ConsumeRandomLengthString(256);
    const std::string rawSubject = fdp.ConsumeRemainingBytesAsString();
    const std::string subject = MiuCore::SanitizeUtf8(
        rawSubject.data(), std::min<size_t>(rawSubject.size(), 256));

    // Always exercise static analyzers and string preprocessors on untrusted raw strings.
    const bool safe = MiuCore::isSafeUserRegex(rawQuery);
    (void)MiuCore::hasUnescapedTrailingDollar(rawQuery);
    const std::string unescapedFmt = MiuCore::unescapeReplaceString(rawReplace, newlineStr);
    const bool startsCaret = (!rawQuery.empty() && rawQuery[0] == '^');
    (void)MiuCore::adjustCaretGroupReferences(unescapedFmt, startsCaret, rawQuery);

    if (!safe) {
        return 0;
    }

    const MiuCore::RegexPreprocessInfo info = MiuCore::preprocessRegexEx(rawQuery);
    if (MiuCore::preprocessRegexQuery(rawQuery) != info.pattern) {
        failRegexSafety("preprocessRegexQuery diverged from preprocessRegexEx", rawQuery, 0.0);
    }
    if (info.pattern.size() > 32768) {
        failRegexSafety("Safe regex expanded past 32768-byte compilation guard", rawQuery, 0.0);
    }

    std::regex_constants::syntax_option_type synFlags = std::regex_constants::ECMAScript;
    if (icase) synFlags |= std::regex_constants::icase;

    std::regex compiled;
    try {
        compiled = std::regex(info.pattern, synFlags);
    } catch (const std::regex_error&) {
        return 0;
    }

    // Enforce <= 100ms per input; re-confirm on a second run before aborting to eliminate OS scheduler spikes.
    const double ms1 = runBoundedRegexPipelineOnce(compiled, info, rawQuery, subject, unescapedFmt);
    if (ms1 > 100.0) {
        const double ms2 = runBoundedRegexPipelineOnce(compiled, info, rawQuery, subject, unescapedFmt);
        if (ms2 > 100.0) {
            failRegexSafety("ReDoS budget exceeded (> 100ms on consecutive runs)", rawQuery, ms2);
        }
    }

    return 0;
}
