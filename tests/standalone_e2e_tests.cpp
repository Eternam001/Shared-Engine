#include "presentation/view_state.h"
#include "presentation/renderers/gdi_presenter.h"
#include "presentation/window_reveal.h"
#include "standalone/host/host_idle_timer.h"
#include "standalone/loading/startup_loading.h"

#include <tlhelp32.h>
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cwchar>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using shared_engine::hot_attach::Handle;
using shared_engine::standalone::StartupLoadingWindow;

constexpr wchar_t viewClass[] = L"SharedEngine.Test.AccountWindow";
constexpr wchar_t loaderExecutable[] = L"SharedLoading.exe";
unsigned occlusionInvalidations = 0;
std::atomic<bool> reportedTempFailure{false};

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

class Module {
public:
    explicit Module(HMODULE handle) : handle_(handle) { Require(handle_ != nullptr, "Unable to load the DLL"); }
    ~Module() { FreeLibrary(handle_); }
    Module(const Module&) = delete;
    Module& operator=(const Module&) = delete;

    HMODULE Get() const { return handle_; }

private:
    HMODULE handle_;
};

class AccountWindow {
public:
    explicit AccountWindow(int slot) : slot_(slot) {
        shared_engine::views[slot_].window = CreateWindowExW(
            WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, viewClass, L"Shared engine test window",
            WS_POPUP, -28000, -28000, 50, 50, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        Require(Window() != nullptr, "Unable to create the account window");
        SetWindowLongPtrW(Window(), GWLP_USERDATA, slot_);
    }
    ~AccountWindow() { Close(); }
    AccountWindow(const AccountWindow&) = delete;
    AccountWindow& operator=(const AccountWindow&) = delete;

    HWND Window() const { return shared_engine::views[slot_].window; }
    void SetFrameReady() { shared_engine::views[slot_].hasFrame = true; }
    bool Visible() const { return Window() && IsWindowVisible(Window()); }
    void Close() {
        if (Window()) DestroyWindow(Window());
        shared_engine::ReleaseViewDibBuffers(slot_);
        shared_engine::views[slot_] = {};
    }

private:
    int slot_;
};

struct SplashProcess {
    Handle handle;
    std::wstring path;
};

SplashProcess FindOwnSplash() {
    HANDLE raw = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (raw == INVALID_HANDLE_VALUE) return {};
    Handle snapshot(raw);
    PROCESSENTRY32W process{sizeof(process)};
    if (!Process32FirstW(snapshot.get(), &process)) return {};
    do {
        if (process.th32ParentProcessID != GetCurrentProcessId()
            || _wcsicmp(process.szExeFile, loaderExecutable) != 0) continue;
        Handle handle(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, process.th32ProcessID));
        wchar_t path[MAX_PATH]{};
        DWORD length = MAX_PATH;
        if (handle && QueryFullProcessImageNameW(handle.get(), 0, path, &length)) {
            return {std::move(handle), std::wstring(path, length)};
        }
    } while (Process32NextW(snapshot.get(), &process));
    return {};
}

bool ChildWindowVisible(DWORD pid) {
    HWND window = nullptr;
    while ((window = FindWindowExW(nullptr, window, nullptr, nullptr)) != nullptr) {
        DWORD owner = 0;
        if (GetWindowThreadProcessId(window, &owner) && owner == pid && IsWindowVisible(window)) return true;
    }
    return false;
}

SplashProcess WaitForSplash() {
    const ULONGLONG deadline = GetTickCount64() + 8000;
    do {
        auto splash = FindOwnSplash();
        if (splash.handle && ChildWindowVisible(GetProcessId(splash.handle.get()))) return splash;
        Sleep(25);
    } while (GetTickCount64() < deadline);
    throw std::runtime_error("The packaged WPF loader did not display a window");
}

void CheckLoaderCleanup(const SplashProcess& splash) {
    DWORD status = 0;
    Require(GetExitCodeProcess(splash.handle.get(), &status) && status == 0, "The loader did not exit normally");
    const auto directory = splash.path.substr(0, splash.path.find_last_of(L'\\'));
    Require(GetFileAttributesW(splash.path.c_str()) == INVALID_FILE_ATTRIBUTES, "The loader executable was left on disk");
    Require(GetFileAttributesW(directory.c_str()) == INVALID_FILE_ATTRIBUTES, "The loader directory was left on disk");
}

void CheckVersionForwarding(HMODULE standalone) {
    wchar_t systemDirectory[MAX_PATH]{};
    const UINT systemLength = GetSystemDirectoryW(systemDirectory, MAX_PATH);
    Require(systemLength && systemLength < MAX_PATH, "Unable to resolve System32");
    const auto systemPath = std::wstring(systemDirectory, systemLength) + L"\\version.dll";
    Module system(LoadLibraryExW(systemPath.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32));
    using Size = DWORD (WINAPI*)(LPCWSTR, LPDWORD);
    using Read = BOOL (WINAPI*)(LPCWSTR, DWORD, DWORD, LPVOID);
    Size sizeSystem = nullptr, sizeStandalone = nullptr;
    Read readSystem = nullptr, readStandalone = nullptr;
    Require(shared_engine::Resolve(system.Get(), "GetFileVersionInfoSizeW", sizeSystem)
                && shared_engine::Resolve(standalone, "GetFileVersionInfoSizeW", sizeStandalone)
                && shared_engine::Resolve(system.Get(), "GetFileVersionInfoW", readSystem)
                && shared_engine::Resolve(standalone, "GetFileVersionInfoW", readStandalone),
            "Required Windows exports are missing");
    wchar_t file[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(GetModuleHandleW(L"kernel32.dll"), file, MAX_PATH);
    Require(length && length < MAX_PATH, "Unable to resolve the test PE");
    DWORD unused = 0;
    const DWORD size = sizeSystem(file, &unused);
    Require(size && sizeStandalone(file, &unused) == size, "The forwarded version size differs");
    std::vector<std::uint8_t> expected(size), actual(size);
    Require(readSystem(file, 0, size, expected.data()) && readStandalone(file, 0, size, actual.data())
                && expected == actual, "The forwarded version information differs");
}

void CheckColdAndWarmPresentation(HMODULE module, const wchar_t* fixturePath) {
    using shared_engine::RevealGroupedViews;
    std::bitset<shared_engine::MAX_SESSIONS> accounts;
    accounts.set(1).set(2);
    AccountWindow first(1);
    AccountWindow second(2);
    StartupLoadingWindow loading(module, fixturePath);
    const auto splash = WaitForSplash();
    loading.ObserveLocalView(viewClass, 1);

    first.SetFrameReady();
    Require(!RevealGroupedViews(accounts) && !first.Visible() && !second.Visible(),
            "A window appeared before the other requested view was ready");
    Require(WaitForSingleObject(splash.handle.get(), 200) == WAIT_TIMEOUT,
            "The cold loader stopped before either account was presented");
    second.SetFrameReady();
    Require(RevealGroupedViews(accounts) && first.Visible() && second.Visible(), "The cold group did not appear together");
    Require(WaitForSingleObject(splash.handle.get(), 5000) == WAIT_OBJECT_0, "The cold loader did not stop");
    loading.Close();
    CheckLoaderCleanup(splash);

    AccountWindow third(3);
    accounts.set(3);
    Require(!RevealGroupedViews(accounts) && first.Visible() && second.Visible(), "Existing views changed during a warm add");
    third.SetFrameReady();
    Require(RevealGroupedViews(accounts) && third.Visible() && occlusionInvalidations == 2,
            "The additional view did not appear directly");

    shared_engine::HostIdleTimer idle;
    Require(!idle.ShutdownDue(100, accounts.any()), "The host timed out with three accounts");
    first.Close();
    second.Close();
    accounts.reset(1).reset(2);
    Require(third.Visible() && !idle.ShutdownDue(1000, accounts.any()), "Closing the first account stopped the last view");
    third.Close();
    accounts.reset(3);
    Require(!idle.ShutdownDue(1001, accounts.any()) && idle.ShutdownDue(1251, accounts.any()),
            "The last close did not trigger the shutdown grace period");
}

void CheckCancelledPresentation(HMODULE module, const wchar_t* fixturePath) {
    StartupLoadingWindow loading(module, fixturePath);
    const auto splash = WaitForSplash();
    loading.ObserveLocalView(viewClass, 1);
    loading.Close();
    CheckLoaderCleanup(splash);
}

void CheckLoaderTempFailure(HMODULE module, const wchar_t* fixturePath) {
    wchar_t previous[MAX_PATH]{};
    const DWORD size = GetEnvironmentVariableW(L"TMP", previous, MAX_PATH);
    Require(size < MAX_PATH, "Unable to preserve TMP for the loader test");
    // Using an existing file as the parent causes CreateDirectoryW to fail safely.
    Require(SetEnvironmentVariableW(L"TMP", fixturePath), "Unable to set an invalid temporary directory");
    {
        StartupLoadingWindow loading(module, fixturePath);
    }
    Require(SetEnvironmentVariableW(L"TMP", size ? previous : nullptr), "Unable to restore TMP after the loader test");
    Require(reportedTempFailure.load(), "The loader did not log its temporary directory failure");
    Require(!FindOwnSplash().handle, "A loader process exists after a failed startup");
}

void CheckSoftwarePresentation() {
    AccountWindow source(1);
    AccountWindow destination(2);
    const auto setBitmap = [](int s, LONG width) {
        auto& bitmap = shared_engine::views[s].bitmap.bmiHeader;
        bitmap.biSize = sizeof(bitmap);
        bitmap.biWidth = width;
        bitmap.biHeight = -2;
        bitmap.biPlanes = 1;
        bitmap.biBitCount = 32;
        bitmap.biCompression = BI_RGB;
        Require(shared_engine::EnsureViewDibBuffers(s), "Unable to allocate software surfaces");
    };
    setBitmap(1, 2);
    setBitmap(2, 4);
    auto& sourceBuffer = shared_engine::views[1].dibBuffers[0];
    auto& outputBuffer = shared_engine::views[2].dibBuffers[0];
    std::fill_n(static_cast<std::uint32_t*>(sourceBuffer.pixels), 4, 0x0000ff00u);
    std::fill_n(static_cast<std::uint32_t*>(outputBuffer.pixels), 8, 0x00ffffffu);
    source.SetFrameReady();
    shared_engine::PaintViewImage(1, outputBuffer.draw, {0, 0, 4, 2}, true);
    SelectClipRgn(outputBuffer.draw, nullptr);
    Require(GetPixel(outputBuffer.draw, 1, 0) == RGB(0, 255, 0), "The software presenter did not copy pixels");
    Require(GetPixel(outputBuffer.draw, 0, 0) == RGB(0, 0, 0)
                && GetPixel(outputBuffer.draw, 3, 0) == RGB(0, 0, 0), "The software presenter did not clear the margins");
}

} // namespace

namespace shared_engine {
void Log(const char* message) {
    if (std::string_view(message).find("loader=unavailable stage=temp_directory code=") == 0) {
        reportedTempFailure.store(true);
    }
}
bool IsNeutralUnityHost() { return false; }
void InvalidateWindowOcclusion() { ++occlusionInvalidations; }
} // namespace shared_engine

int wmain(int argc, wchar_t** argv) {
    try {
        Require(argc == 2, "Expected the path to the standalone DLL");
        Module standalone(LoadLibraryExW(argv[1], nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32));
        CheckVersionForwarding(standalone.Get());

        wchar_t fixturePath[MAX_PATH]{};
        const DWORD length = GetModuleFileNameW(nullptr, fixturePath, MAX_PATH);
        Require(length && length < MAX_PATH, "Unable to resolve the test executable");
        WNDCLASSW fixtureClass{};
        fixtureClass.hInstance = GetModuleHandleW(nullptr);
        fixtureClass.lpfnWndProc = DefWindowProcW;
        fixtureClass.lpszClassName = viewClass;
        Require(RegisterClassW(&fixtureClass) != 0, "Unable to register the test window class");

        CheckColdAndWarmPresentation(standalone.Get(), fixturePath);
        CheckCancelledPresentation(standalone.Get(), fixturePath);
        CheckLoaderTempFailure(standalone.Get(), fixturePath);
        CheckSoftwarePresentation();
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
