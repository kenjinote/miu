#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size);

namespace fs = std::filesystem;

static void collectInputFiles(const fs::path& target, std::vector<fs::path>& outFiles) {
    std::error_code ec;
    if (fs::is_regular_file(target, ec)) {
        outFiles.push_back(target);
        return;
    }
    if (!fs::is_directory(target, ec)) {
        return;
    }
    for (auto it = fs::recursive_directory_iterator(target, ec);
         !ec && it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        if (it->is_regular_file(ec)) {
            const std::string fname = it->path().filename().string();
            if (!fname.empty() && fname[0] == '.') continue;
            outFiles.push_back(it->path());
        }
    }
}

int main(int argc, char** argv) {
    // Always exercise the empty input (0 bytes) first, matching libFuzzer startup behavior.
    const uint8_t emptyByte = 0;
    LLVMFuzzerTestOneInput(&emptyByte, 0);

    std::vector<fs::path> files;
    for (int i = 1; i < argc; ++i) {
        std::string arg(argv[i]);
        if (!arg.empty() && arg[0] == '-') {
            continue; // Ignore libFuzzer-style flags when invoked as standalone runner.
        }
        collectInputFiles(fs::path(arg), files);
    }

    std::sort(files.begin(), files.end());
    size_t executed = 0;
    std::vector<uint8_t> buffer;

    for (const auto& filePath : files) {
        std::ifstream in(filePath, std::ios::binary | std::ios::ate);
        if (!in) {
            std::fprintf(stderr, "[fuzz_corpus_runner] Failed to open: %s\n", filePath.string().c_str());
            return 1;
        }
        const std::streamsize sz = in.tellg();
        if (sz < 0) continue;
        in.seekg(0, std::ios::beg);
        buffer.resize(static_cast<size_t>(sz));
        if (sz > 0 && !in.read(reinterpret_cast<char*>(buffer.data()), sz)) {
            std::fprintf(stderr, "[fuzz_corpus_runner] Failed to read: %s\n", filePath.string().c_str());
            return 1;
        }
        const uint8_t* ptr = buffer.empty() ? &emptyByte : buffer.data();
        LLVMFuzzerTestOneInput(ptr, buffer.size());
        ++executed;
    }

    std::printf("[fuzz_corpus_runner] Executed %zu corpus inputs (+ empty input) cleanly.\n", executed);
    return 0;
}
