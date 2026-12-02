#pragma once
#include "EditorCore.h"
#include <filesystem>
#include <random>
#include <stdexcept>

namespace miu_test {
class TempDirectory {
public:
    std::filesystem::path path;
    TempDirectory() {
        const auto root = std::filesystem::temp_directory_path();
        std::random_device random;
        for (int attempt = 0; attempt < 100; ++attempt) {
            auto candidate = root / ("miu-tests-" + std::to_string(random()) + "-" + std::to_string(random()));
            if (std::filesystem::create_directory(candidate)) { path = candidate; return; }
        }
        throw std::runtime_error("Cannot create isolated test directory");
    }
    ~TempDirectory() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    TempDirectory(const TempDirectory&) = delete;
    TempDirectory& operator=(const TempDirectory&) = delete;
};
inline const std::filesystem::path& tempRoot() {
    static TempDirectory directory;
    return directory.path;
}
inline std::string utf8Path(const std::filesystem::path& path) {
    auto bytes = path.u8string();
    return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}
}

class TestEditor : public Editor {
public:
    TestEditor() {
        const auto dir = miu_test::tempRoot() / "app-support";
        std::filesystem::create_directories(dir);
        customAppSupportDir = miu_test::utf8Path(dir);
    }
};
