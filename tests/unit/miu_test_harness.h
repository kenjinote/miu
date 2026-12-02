#pragma once
#include <iostream>
#include <string>

namespace miu_test {
inline int passed = 0;
inline int failed = 0;
inline void check(bool ok, const std::string& message, const char* file, int line) {
    if (ok) ++passed;
    else {
        ++failed;
        std::cerr << file << ':' << line << ": " << message << '\n';
    }
}
inline int finish() {
    std::cout << passed << " assertions passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
}
#define CHECK(condition, message) miu_test::check(bool(condition), message, __FILE__, __LINE__)
