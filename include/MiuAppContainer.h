#pragma once

#include <windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class MiuFileWatch;

// Except for isActive(), calls are made on the UI thread.
namespace MiuAppContainer {
bool isActive() noexcept; // is the app currently running in an AppContainer sandbox?
HRESULT rememberActivatedFile(std::wstring& path) noexcept;
HRESULT pickFile(HWND owner, bool save, const std::wstring& suggestedName, std::wstring& path) noexcept;
HRESULT openRead(const std::wstring& path, HANDLE& handle) noexcept;
void checkWriteTimeAsync(const std::shared_ptr<MiuFileWatch>& state, const std::wstring& path,
                         std::uint64_t baseline, HWND target, UINT completionMessage) noexcept;
HRESULT commitFile(const std::wstring& path, const std::wstring& stagedPath) noexcept;
HRESULT temporaryDirectory(std::wstring& path) noexcept;
bool loadRecent(std::vector<std::wstring>& paths) noexcept;
bool saveRecent(const std::vector<std::wstring>& paths) noexcept;
}
