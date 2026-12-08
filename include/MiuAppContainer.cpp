#define NOMINMAX
#include "MiuAppContainer.h"
#include "MiuFileWatch.h"
#include <windowsstoragecom.h>
#include <shobjidl_core.h>
#include <roapi.h>
#include <winrt/Windows.ApplicationModel.h>
#include <winrt/Windows.ApplicationModel.Activation.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Storage.h>
#include <winrt/Windows.Storage.AccessCache.h>
#include <winrt/Windows.Storage.Pickers.h>
#include <winrt/Windows.Storage.Streams.h>
#include <memory>
#include <type_traits>
#include <cstdint>

#pragma comment(lib, "windowsapp.lib")

namespace MiuAppContainer {
using namespace winrt;
using namespace winrt::Windows::Storage;
using namespace winrt::Windows::Storage::AccessCache;
using namespace winrt::Windows::Storage::Pickers;
using namespace winrt::Windows::Storage::Streams;

bool isActive() noexcept {
    static const bool active = [] {
        HANDLE token = nullptr;
        if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
        DWORD value = 0, size = 0;
        const BOOL ok = GetTokenInformation(token, TokenIsAppContainer, &value, sizeof(value), &size);
        CloseHandle(token);
        return ok && value != 0;
    }();
    return active;
}

// The editor's UI thread is STA. Initialize WinRT once on each caller thread.
static void ensureApartment() {
    struct Apartment {
        HRESULT result = RoInitialize(RO_INIT_SINGLETHREADED);
        ~Apartment() { if (SUCCEEDED(result)) RoUninitialize(); }
    };
    thread_local Apartment apartment;
    if (FAILED(apartment.result) && apartment.result != RPC_E_CHANGED_MODE) check_hresult(apartment.result);
}

// Complete WinRT operations while dispatching the UI thread's COM messages. The editor
// prevents reentrant file commands with its ModalScopeGuard while this is running.
template<typename Operation>
static auto waitFor(Operation const& operation) {
    struct Event { HANDLE h = CreateEventW(nullptr, TRUE, FALSE, nullptr); ~Event() { if (h) CloseHandle(h); } };
    auto event = std::make_shared<Event>();
    if (!event->h) throw hresult_error(HRESULT_FROM_WIN32(GetLastError()));
    operation.Completed([event](auto const&, auto) { SetEvent(event->h); });
    bool quit = false; int quitCode = 0;
    for (;;) {
        DWORD result = MsgWaitForMultipleObjectsEx(1, &event->h, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (result == WAIT_OBJECT_0) break;
        if (result == WAIT_FAILED) throw hresult_error(HRESULT_FROM_WIN32(GetLastError()));
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { quit = true; quitCode = static_cast<int>(msg.wParam); continue; }
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
    }
    if (quit) PostQuitMessage(quitCode);
    if constexpr (std::is_void_v<decltype(operation.GetResults())>) { operation.GetResults(); }
    else return operation.GetResults();
}

static hstring findToken(const std::wstring& path) {
    for (auto const& entry : StorageApplicationPermissions::FutureAccessList().Entries()) {
        if (_wcsicmp(entry.Metadata.c_str(), path.c_str()) == 0) return entry.Token;
    }
    return {};
}

// Remember a file in the future access list, replacing an existing entry if possible.
static void remember(StorageFile const& file) {
    auto path = file.Path();
    if (path.empty()) throw hresult_error(E_INVALIDARG);
    auto list = StorageApplicationPermissions::FutureAccessList();
    auto token = findToken(std::wstring(path));
    if (token.empty()) {
        // FutureAccessList has a fixed capacity. Prefer an entry that is no longer
        // in the recent menu, so reaching the limit doesn't break visible history.
        if (list.Entries().Size() >= list.MaximumItemsAllowed()) {
            std::vector<std::wstring> recent;
            loadRecent(recent);
            hstring removeToken;
            for (auto const& entry : list.Entries()) {
                bool visible = false;
                for (auto const& item : recent) {
                    if (_wcsicmp(item.c_str(), entry.Metadata.c_str()) == 0) { visible = true; break; }
                }
                if (!visible) { removeToken = entry.Token; break; }
            }
            if (removeToken.empty()) removeToken = list.Entries().GetAt(0).Token;
            list.Remove(removeToken);
        }
        list.Add(file, path);
    } else list.AddOrReplace(token, file, path);
}

static StorageFile resolve(const std::wstring& path) {
    auto token = findToken(path);
    if (!token.empty()) return waitFor(StorageApplicationPermissions::FutureAccessList().GetFileAsync(token));
    // File activation may grant access independently of the future access list.
    auto file = waitFor(StorageFile::GetFileFromPathAsync(path));
    remember(file);
    return file;
}

// Explorer file activation supplies a StorageFile with access to the selected file.
// A command-line path alone does not carry that grant into AppContainer.
HRESULT rememberActivatedFile(std::wstring& path) noexcept {
    path.clear();
    if (!isActive()) return S_FALSE;
    try {
        ensureApartment();
        auto args = winrt::Windows::ApplicationModel::AppInstance::GetActivatedEventArgs();
        if (!args || args.Kind() != winrt::Windows::ApplicationModel::Activation::ActivationKind::File)
            return S_FALSE;
        auto files = args.as<winrt::Windows::ApplicationModel::Activation::IFileActivatedEventArgs>().Files();
        if (files.Size() == 0) return E_INVALIDARG;
        auto file = files.GetAt(0).as<StorageFile>();
        remember(file);
        path = file.Path().c_str();
        return path.empty() ? E_INVALIDARG : S_OK;
    } catch (...) { return to_hresult(); }
}

HRESULT pickFile(HWND owner, bool save, const std::wstring& suggestedName, std::wstring& path) noexcept {
    path.clear();
    try {
        ensureApartment();
        StorageFile file{nullptr};
        if (save) {
            FileSavePicker picker;
            check_hresult(picker.as<IInitializeWithWindow>()->Initialize(owner));
            auto choices = single_threaded_vector<hstring>();
            // A lone dot permits extensionless names and avoids forcing .txt onto
            // source-code filenames supplied by the user.
            choices.Append(L".");
            picker.FileTypeChoices().Insert(L"Files", choices);
            if (!suggestedName.empty()) picker.SuggestedFileName(suggestedName);
            file = waitFor(picker.PickSaveFileAsync());
        } else {
            FileOpenPicker picker;
            check_hresult(picker.as<IInitializeWithWindow>()->Initialize(owner));
            picker.FileTypeFilter().Append(L"*");
            file = waitFor(picker.PickSingleFileAsync());
        }
        if (!file) return S_FALSE;
        remember(file);
        path = file.Path().c_str();
        return path.empty() ? E_INVALIDARG : S_OK;
    } catch (...) { return to_hresult(); }
}

HRESULT openRead(const std::wstring& path, HANDLE& handle) noexcept {
    handle = INVALID_HANDLE_VALUE;
    try {
        ensureApartment();
        auto file = resolve(path);
        auto access = file.as<IStorageItemHandleAccess>();
        check_hresult(access->Create(HAO_READ, HSO_SHARE_READ | HSO_SHARE_WRITE | HSO_SHARE_DELETE,
                                     HO_SEQUENTIAL_SCAN, nullptr, &handle));
        return S_OK;
    } catch (...) {
        // Win32 app isolation grants dropped files through its file-system broker.
        // Those grants can be used by CreateFile even without a StorageFile token.
        handle = CreateFileW(path.c_str(), GENERIC_READ,
                             FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                             nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
        if (handle != INVALID_HANDLE_VALUE) return S_OK;
        return to_hresult();
    }
}

static fire_and_forget readWriteTimeAsync(std::shared_ptr<MiuFileWatch> state, MiuFileWatch::Ticket ticket,
                                          HWND target, UINT completionMessage) {
    try {
        co_await resume_background();
        // A read-only lookup avoids changing FutureAccessList while a picker is active.
        auto token = findToken(ticket.path);
        auto file = co_await (token.empty()
            ? StorageFile::GetFileFromPathAsync(ticket.path)
            : StorageApplicationPermissions::FutureAccessList().GetFileAsync(token));
        auto access = file.as<IStorageItemHandleAccess>();
        winrt::handle handle;
        check_hresult(access->Create(HAO_READ, HSO_SHARE_READ | HSO_SHARE_WRITE | HSO_SHARE_DELETE,
                                     HO_SEQUENTIAL_SCAN, nullptr, handle.put()));
        FILETIME time{};
        check_bool(GetFileTime(handle.get(), nullptr, nullptr, &time));
        const auto observed = (std::uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
        state->complete(std::move(ticket), true, observed, [target, completionMessage] {
            PostMessageW(target, completionMessage, 0, 0);
        });
    } catch (...) {
        // The silo's file-system broker also grants access to files opened by drop.
        // Such files need not have a FutureAccessList entry.
        HANDLE raw = CreateFileW(ticket.path.c_str(), FILE_READ_ATTRIBUTES,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                 nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (raw == INVALID_HANDLE_VALUE) { state->cancel(ticket); co_return; }
        winrt::handle direct{raw};
        FILETIME time{};
        if (GetFileTime(direct.get(), nullptr, nullptr, &time)) {
            const auto observed = (std::uint64_t(time.dwHighDateTime) << 32) | time.dwLowDateTime;
            state->complete(std::move(ticket), true, observed, [target, completionMessage] {
                PostMessageW(target, completionMessage, 0, 0);
            });
        } else state->cancel(ticket);
    }
}

void checkWriteTimeAsync(const std::shared_ptr<MiuFileWatch>& state, const std::wstring& path,
                         std::uint64_t baseline, HWND target, UINT completionMessage) noexcept {
    MiuFileWatch::Ticket ticket;
    try {
        if (state->begin(path, baseline, ticket))
            readWriteTimeAsync(state, std::move(ticket), target, completionMessage);
    } catch (...) {
        state->cancel(ticket);
    }
}

HRESULT commitFile(const std::wstring& path, const std::wstring& stagedPath) noexcept {
    try {
        ensureApartment();
        auto file = resolve(path);
        auto staged = waitFor(StorageFile::GetFileFromPathAsync(stagedPath));
        auto input = waitFor(staged.OpenReadAsync());
        auto expected = input.Size();
        auto transaction = waitFor(file.OpenTransactedWriteAsync());
        auto output = transaction.Stream();
        output.Size(0);
        output.Seek(0);
        auto copied = waitFor(RandomAccessStream::CopyAsync(input, output));
        if (copied != expected) throw hresult_error(E_FAIL);
        if (!waitFor(output.FlushAsync())) throw hresult_error(E_FAIL);
        waitFor(transaction.CommitAsync());
        transaction.Close();
        input.Close();
        return S_OK;
    } catch (...) { return to_hresult(); }
}

HRESULT temporaryDirectory(std::wstring& path) noexcept {
    try {
        ensureApartment();
        path = ApplicationData::Current().TemporaryFolder().Path().c_str();
        if (path.empty()) return E_FAIL;
        if (path.back() != L'\\') path.push_back(L'\\');
        return S_OK;
    } catch (...) { return to_hresult(); }
}

static std::wstring recentFilePath() {
    std::wstring path = ApplicationData::Current().LocalFolder().Path().c_str();
    return path + L"\\miu-recent-files.dat";
}

bool loadRecent(std::vector<std::wstring>& paths) noexcept {
    paths.clear();
    try {
        ensureApartment();
        auto filePath = recentFilePath();
        HANDLE h = CreateFileW(filePath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
        DWORD got = 0; uint32_t count = 0;
        bool ok = ReadFile(h, &count, sizeof(count), &got, nullptr) && got == sizeof(count) && count <= 1000;
        for (uint32_t i = 0; ok && i < count; ++i) {
            uint32_t len = 0; got = 0;
            ok = ReadFile(h, &len, sizeof(len), &got, nullptr) && got == sizeof(len) && len > 0 && len <= 32767;
            if (!ok) break;
            std::wstring value(len, L'\0'); DWORD bytes = len * sizeof(wchar_t); got = 0;
            ok = ReadFile(h, value.data(), bytes, &got, nullptr) && got == bytes;
            if (ok) paths.push_back(std::move(value));
        }
        CloseHandle(h);
        if (!ok) paths.clear();
        return ok;
    } catch (...) { paths.clear(); return false; }
}

bool saveRecent(const std::vector<std::wstring>& paths) noexcept {
    try {
        ensureApartment();
        auto dest = recentFilePath();
        auto tmp = dest + L"." + std::to_wstring(GetCurrentProcessId()) + L"." + std::to_wstring(GetTickCount64()) + L".tmp";
        HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) return false;
        auto write = [h](const void* p, DWORD bytes) { DWORD written = 0; return WriteFile(h, p, bytes, &written, nullptr) && written == bytes; };
        uint32_t count = static_cast<uint32_t>(paths.size()); bool ok = count <= 1000 && write(&count, sizeof(count));
        for (auto const& path : paths) {
            if (path.empty() || path.size() > 32767) { ok = false; break; }
            uint32_t len = static_cast<uint32_t>(path.size());
            if (!write(&len, sizeof(len)) || !write(path.data(), len * sizeof(wchar_t))) { ok = false; break; }
        }
        if (ok) ok = FlushFileBuffers(h) != FALSE;
        CloseHandle(h);
        if (ok) ok = MoveFileExW(tmp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
        if (!ok) DeleteFileW(tmp.c_str());
        return ok;
    } catch (...) { return false; }
}
}
