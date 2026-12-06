#pragma once

#include <windows.h>
#include <string>
#include <vector>

// All calls other than isActive() are made on the editor's UI thread.
namespace MiuAppContainer {
bool isActive() noexcept; // is the app currently running in an AppContainer sandbox?
HRESULT pickFile(HWND owner, bool save, const std::wstring& suggestedName, std::wstring& path) noexcept;
HRESULT openRead(const std::wstring& path, HANDLE& handle) noexcept;
HRESULT commitFile(const std::wstring& path, const std::wstring& stagedPath) noexcept;
HRESULT temporaryDirectory(std::wstring& path) noexcept;
bool loadRecent(std::vector<std::wstring>& paths) noexcept;
bool saveRecent(const std::vector<std::wstring>& paths) noexcept;
}
