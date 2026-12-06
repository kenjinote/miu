#pragma once

#include <windows.h>
#include <string>
#include <vector>

// Except for isActive() and getWriteTimeOnWorker(), calls are made on the UI thread.
namespace MiuAppContainer {
bool isActive() noexcept; // is the app currently running in an AppContainer sandbox?
HRESULT pickFile(HWND owner, bool save, const std::wstring& suggestedName, std::wstring& path) noexcept;
HRESULT openRead(const std::wstring& path, HANDLE& handle) noexcept;
HRESULT getWriteTimeOnWorker(const std::wstring& path, FILETIME& time) noexcept;
HRESULT commitFile(const std::wstring& path, const std::wstring& stagedPath) noexcept;
HRESULT temporaryDirectory(std::wstring& path) noexcept;
bool loadRecent(std::vector<std::wstring>& paths) noexcept;
bool saveRecent(const std::vector<std::wstring>& paths) noexcept;
}
