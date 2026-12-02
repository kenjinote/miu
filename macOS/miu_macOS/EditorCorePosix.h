#pragma once
// Non-Apple POSIX support for the shared EditorCore regression suite.
// Apple and Windows continue to use their native conversion APIs.
#include <iconv.h>
#include <filesystem>
#include <cstring>
#include <cerrno>

namespace miu_posix {
inline std::string convert(const char* data, size_t len, const char* from,
                           const char* to, bool* lossless = nullptr, bool repairUtf8 = false) {
    if (lossless) *lossless = true;
    iconv_t converter = iconv_open(to, from);
    if (converter == (iconv_t)-1) {
        if (lossless) *lossless = false;
        return {};
    }
    std::string output;
    char* input = const_cast<char*>(data);
    size_t remaining = len;
    bool flushing = false;
    while (true) {
        char buffer[4096];
        char* dest = buffer;
        size_t available = sizeof(buffer);
        size_t result = iconv(converter, flushing ? nullptr : &input,
                             flushing ? nullptr : &remaining, &dest, &available);
        output.append(buffer, sizeof(buffer) - available);
        if (result != (size_t)-1) {
            if (lossless && result != 0) *lossless = false;
            if (flushing) break;
            flushing = true; // emit the final shift sequence for ISO-2022-JP
        } else if (errno != E2BIG) {
            if (lossless) *lossless = false;
            if (repairUtf8 && !flushing && remaining && (errno == EILSEQ || errno == EINVAL)) {
                output += "\xEF\xBF\xBD";
                ++input;
                --remaining;
                continue;
            }
            output.clear();
            break;
        }
    }
    iconv_close(converter);
    return output;
}
inline std::string encodingName(uint32_t codePage) {
    switch (codePage) {
    case 0: case 65001: return "UTF-8";
    case 20932: return "EUC-JP";
    case 50220: return "ISO-2022-JP";
    case 54936: return "GB18030";
    case 20866: return "KOI8-R";
    case 21866: return "KOI8-U";
    case 10000: return "MACINTOSH";
    case 28603: return "ISO-8859-13";
    case 28605: return "ISO-8859-15";
    default:
        if (codePage >= 28591 && codePage <= 28599)
            return "ISO-8859-" + std::to_string(codePage - 28590);
        return "CP" + std::to_string(codePage);
    }
}
}

std::string WToUTF8(const std::wstring& text) {
    return miu_posix::convert(reinterpret_cast<const char*>(text.data()),
                             text.size() * sizeof(wchar_t), "WCHAR_T", "UTF-8");
}
std::wstring UTF8ToW(const std::string& text) {
    auto bytes = miu_posix::convert(text.data(), text.size(), "UTF-8", "WCHAR_T");
    std::wstring result(bytes.size() / sizeof(wchar_t), L'\0');
    std::memcpy(result.data(), bytes.data(), bytes.size());
    return result;
}
static std::string LocalToUtf8(const char* data, size_t len, uint32_t codePage) {
    bool lossless = true;
    auto result = miu_posix::convert(data, len, miu_posix::encodingName(codePage).c_str(),
                                   "UTF-8", &lossless, true);
    return lossless || !result.empty() ? MiuCore::SanitizeUtf8(result.data(), result.size()) :
                                        MiuCore::SanitizeUtf8(data, len);
}
static std::string Utf8ToLocal(const std::string& text, uint32_t codePage,
                               bool* lossless = nullptr) {
    return miu_posix::convert(text.data(), text.size(), "UTF-8",
                             miu_posix::encodingName(codePage).c_str(), lossless);
}
