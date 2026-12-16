// Forward the system version.dll exports. The first launch starts the Unity host,
// and all account windows join it through the same local channel.
#include "runtime/runtime_state.h"
#include "host/host_hooks.h"
#include "host/hot_attach_client.h"
#include "session_abi.h"
#include "session_slots.h"
#include "standalone/diagnostics/sentry_guard.h"
#include "standalone/host/background_host.h"
#include "standalone/loading/startup_loading.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <optional>
#include <utility>

extern "C" {
void SharedEngineStart(HMODULE game, shared_engine::SecondaryOptions* options);
}

namespace shared_engine {
bool CanStartStandaloneHost(std::wstring_view executable);
bool ApplyGameAssemblyMemoryPatch(HMODULE gameAssembly, SecondaryOptions*& outOptions);
void ReleaseGameAssemblyMemoryPatch();
}

namespace {

namespace hot_attach = shared_engine::hot_attach;
namespace background_host = shared_engine::background_host;

struct RealVersionApi {
    HMODULE mod = nullptr;
    BOOL (WINAPI* GetFileVersionInfoA)(LPCSTR, DWORD, DWORD, LPVOID) = nullptr;
    std::uintptr_t (WINAPI* GetFileVersionInfoByHandle)(std::uintptr_t, std::uintptr_t, std::uintptr_t, std::uintptr_t) = nullptr;
    BOOL (WINAPI* GetFileVersionInfoExA)(DWORD, LPCSTR, DWORD, DWORD, LPVOID) = nullptr;
    BOOL (WINAPI* GetFileVersionInfoExW)(DWORD, LPCWSTR, DWORD, DWORD, LPVOID) = nullptr;
    DWORD (WINAPI* GetFileVersionInfoSizeA)(LPCSTR, LPDWORD) = nullptr;
    DWORD (WINAPI* GetFileVersionInfoSizeExA)(DWORD, LPCSTR, LPDWORD) = nullptr;
    DWORD (WINAPI* GetFileVersionInfoSizeExW)(DWORD, LPCWSTR, LPDWORD) = nullptr;
    DWORD (WINAPI* GetFileVersionInfoSizeW)(LPCWSTR, LPDWORD) = nullptr;
    BOOL (WINAPI* GetFileVersionInfoW)(LPCWSTR, DWORD, DWORD, LPVOID) = nullptr;
    DWORD (WINAPI* VerFindFileA)(DWORD, LPCSTR, LPCSTR, LPCSTR, LPSTR, PUINT, LPSTR, PUINT) = nullptr;
    DWORD (WINAPI* VerFindFileW)(DWORD, LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, PUINT, LPWSTR, PUINT) = nullptr;
    DWORD (WINAPI* VerInstallFileA)(DWORD, LPCSTR, LPCSTR, LPCSTR, LPCSTR, LPCSTR, LPSTR, PUINT) = nullptr;
    DWORD (WINAPI* VerInstallFileW)(DWORD, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPCWSTR, LPWSTR, PUINT) = nullptr;
    DWORD (WINAPI* VerLanguageNameA)(DWORD, LPSTR, DWORD) = nullptr;
    DWORD (WINAPI* VerLanguageNameW)(DWORD, LPWSTR, DWORD) = nullptr;
    BOOL (WINAPI* VerQueryValueA)(LPCVOID, LPCSTR, LPVOID*, PUINT) = nullptr;
    BOOL (WINAPI* VerQueryValueW)(LPCVOID, LPCWSTR, LPVOID*, PUINT) = nullptr;
};

INIT_ONCE g_realVersionOnce = INIT_ONCE_STATIC_INIT;
RealVersionApi g_realVersion{};

template <typename Fn>
void LoadProc(HMODULE mod, const char* name, Fn& out) {
    if (!mod) return;
    FARPROC p = GetProcAddress(mod, name);
    if (p) std::memcpy(&out, &p, sizeof(out));
}

BOOL CALLBACK InitRealVersion(PINIT_ONCE, PVOID, PVOID*) {
    // A bare DLL name can resolve to this proxy and recurse. Use the absolute system path.
    wchar_t sysDir[MAX_PATH]{};
    const UINT dirLen = GetSystemDirectoryW(sysDir, MAX_PATH);
    HMODULE mod = nullptr;
    if (dirLen > 0 && dirLen < MAX_PATH - 16) {
        wchar_t fullPath[MAX_PATH]{};
        if (_snwprintf_s(fullPath, MAX_PATH, _TRUNCATE, L"%s\\version.dll", sysDir) > 0) {
            mod = LoadLibraryExW(fullPath, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        }
    }
    if (mod == reinterpret_cast<HMODULE>(shared_engine::moduleHandle)) {
        mod = nullptr;
    }
    g_realVersion.mod = mod;
    if (mod) {
        LoadProc(mod, "GetFileVersionInfoA", g_realVersion.GetFileVersionInfoA);
        LoadProc(mod, "GetFileVersionInfoByHandle", g_realVersion.GetFileVersionInfoByHandle);
        LoadProc(mod, "GetFileVersionInfoExA", g_realVersion.GetFileVersionInfoExA);
        LoadProc(mod, "GetFileVersionInfoExW", g_realVersion.GetFileVersionInfoExW);
        LoadProc(mod, "GetFileVersionInfoSizeA", g_realVersion.GetFileVersionInfoSizeA);
        LoadProc(mod, "GetFileVersionInfoSizeExA", g_realVersion.GetFileVersionInfoSizeExA);
        LoadProc(mod, "GetFileVersionInfoSizeExW", g_realVersion.GetFileVersionInfoSizeExW);
        LoadProc(mod, "GetFileVersionInfoSizeW", g_realVersion.GetFileVersionInfoSizeW);
        LoadProc(mod, "GetFileVersionInfoW", g_realVersion.GetFileVersionInfoW);
        LoadProc(mod, "VerFindFileA", g_realVersion.VerFindFileA);
        LoadProc(mod, "VerFindFileW", g_realVersion.VerFindFileW);
        LoadProc(mod, "VerInstallFileA", g_realVersion.VerInstallFileA);
        LoadProc(mod, "VerInstallFileW", g_realVersion.VerInstallFileW);
        LoadProc(mod, "VerLanguageNameA", g_realVersion.VerLanguageNameA);
        LoadProc(mod, "VerLanguageNameW", g_realVersion.VerLanguageNameW);
        LoadProc(mod, "VerQueryValueA", g_realVersion.VerQueryValueA);
        LoadProc(mod, "VerQueryValueW", g_realVersion.VerQueryValueW);
    }
    return TRUE;
}

const RealVersionApi& RealVersion() {
    InitOnceExecuteOnce(&g_realVersionOnce, InitRealVersion, nullptr, nullptr);
    return g_realVersion;
}

using FnUnityMain2 = int (WINAPI*)(HINSTANCE, LPCWSTR, LPWSTR, int);
using FnGetProcAddress = FARPROC (WINAPI*)(HMODULE, LPCSTR);
using FnCreateProcessW = BOOL (WINAPI*)(LPCWSTR, LPWSTR, LPSECURITY_ATTRIBUTES, LPSECURITY_ATTRIBUTES,
                                        BOOL, DWORD, LPVOID, LPCWSTR, LPSTARTUPINFOW, LPPROCESS_INFORMATION);
using FnIl2CppInit = int (*)(const char*);

FnUnityMain2 g_origUnityMain2 = nullptr;
FnGetProcAddress g_origGetProcAddress = nullptr;
FnCreateProcessW g_origCreateProcessW = nullptr;
FnIl2CppInit g_origIl2CppInit = nullptr;
HMODULE g_gameAssemblyMod = nullptr;
shared_engine::SecondaryOptions* g_standaloneOptions = nullptr;
std::atomic<bool> g_patchAttempted{false};
std::atomic<bool> g_crashHelperBlockedLogged{false};

bool IsDofusProcess() {
    wchar_t filePath[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, filePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return false;
    const wchar_t* base = std::wcsrchr(filePath, L'\\');
    const wchar_t* nameStr = base ? base + 1 : filePath;
    return _wcsicmp(nameStr, L"Dofus.exe") == 0 || _wcsicmp(nameStr, L"Dofus.original.exe") == 0;
}

bool PatchIatSlot(HMODULE mod, const char* importDll, const char* funcName, void* replacement, void** outOriginal) {
    if (!mod || !importDll || !funcName || !replacement) return false;
    auto* base = reinterpret_cast<std::uint8_t*>(mod);
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 0x1000) return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;
        const DWORD imageSize = nt->OptionalHeader.SizeOfImage;
        if (imageSize < 0x1000) return false;
        const auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (!dir.VirtualAddress || !dir.Size
            || dir.VirtualAddress >= imageSize
            || dir.Size > imageSize - dir.VirtualAddress) return false;

        const auto* desc = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress);
        const std::size_t maxDescs = dir.Size / sizeof(IMAGE_IMPORT_DESCRIPTOR);
        for (std::size_t d = 0; d < maxDescs && desc[d].Name; ++d) {
            const auto& entry = desc[d];
            if (entry.Name >= imageSize) return false;
            const char* dllName = reinterpret_cast<const char*>(base + entry.Name);
            const std::size_t maxDllNameLen = imageSize - entry.Name;
            if (strnlen(dllName, maxDllNameLen) >= maxDllNameLen) return false;
            if (_stricmp(dllName, importDll) != 0) continue;
            const DWORD origRva = entry.OriginalFirstThunk ? entry.OriginalFirstThunk : entry.FirstThunk;
            if (!origRva || !entry.FirstThunk
                || origRva > imageSize - sizeof(IMAGE_THUNK_DATA64)
                || entry.FirstThunk > imageSize - sizeof(IMAGE_THUNK_DATA64)) return false;
            const auto* origThunk = reinterpret_cast<const IMAGE_THUNK_DATA64*>(base + origRva);
            auto* firstThunk = reinterpret_cast<IMAGE_THUNK_DATA64*>(base + entry.FirstThunk);
            const std::size_t maxThunks = std::min<std::size_t>(
                (imageSize - origRva) / sizeof(IMAGE_THUNK_DATA64),
                (imageSize - entry.FirstThunk) / sizeof(IMAGE_THUNK_DATA64));
            for (std::size_t t = 0; t < maxThunks && origThunk[t].u1.AddressOfData; ++t) {
                if (IMAGE_SNAP_BY_ORDINAL64(origThunk[t].u1.Ordinal)) continue;
                const ULONGLONG nameRva = origThunk[t].u1.AddressOfData;
                if (nameRva >= imageSize - sizeof(WORD)) return false;
                const auto* imp = reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + nameRva);
                const char* impName = reinterpret_cast<const char*>(imp->Name);
                const std::size_t maxImpLen = imageSize - static_cast<std::size_t>(nameRva) - offsetof(IMAGE_IMPORT_BY_NAME, Name);
                if (strnlen(impName, maxImpLen) >= maxImpLen) return false;
                if (std::strcmp(impName, funcName) != 0) continue;
                DWORD oldProt = 0;
                if (!VirtualProtect(&firstThunk[t].u1.Function, sizeof(ULONGLONG), PAGE_READWRITE, &oldProt)) {
                    return false;
                }
                if (outOriginal) {
                    *outOriginal = reinterpret_cast<void*>(static_cast<std::uintptr_t>(firstThunk[t].u1.Function));
                }
                firstThunk[t].u1.Function = static_cast<ULONGLONG>(reinterpret_cast<std::uintptr_t>(replacement));
                DWORD ignored = 0;
                VirtualProtect(&firstThunk[t].u1.Function, sizeof(ULONGLONG), oldProt, &ignored);
                return true;
            }
        }
        return false;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

BOOL WINAPI HookCreateProcessW(
    LPCWSTR applicationName, LPWSTR commandLine, LPSECURITY_ATTRIBUTES processAttributes,
    LPSECURITY_ATTRIBUTES threadAttributes, BOOL inheritHandles, DWORD creationFlags,
    LPVOID environment, LPCWSTR currentDirectory, LPSTARTUPINFOW startupInfo,
    LPPROCESS_INFORMATION processInformation) {
    if (shared_engine::standalone::ShouldBlockCrashHelperProcess(applicationName, commandLine)) {
        if (!g_crashHelperBlockedLogged.exchange(true, std::memory_order_acq_rel)) {
            shared_engine::Log("crash_handler=blocked");
        }
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (!g_origCreateProcessW) {
        SetLastError(ERROR_PROC_NOT_FOUND);
        return FALSE;
    }
    return g_origCreateProcessW(applicationName, commandLine, processAttributes, threadAttributes,
                                inheritHandles, creationFlags, environment, currentDirectory,
                                startupInfo, processInformation);
}

int HookIl2CppInit(const char* domainName) {
    shared_engine::ConfigureBoehmMaxHeapExpansion(g_gameAssemblyMod);
    if (const auto* host = background_host::Current(); host && !host->ApplyManagedArguments(g_gameAssemblyMod)) {
        shared_engine::Log("host=managed_args_unavailable");
    }
    const int rc = g_origIl2CppInit ? g_origIl2CppInit(domainName) : 0;
    if (rc != 0 && g_gameAssemblyMod) {
        SharedEngineStart(g_gameAssemblyMod, g_standaloneOptions);
    }
    return rc;
}

FARPROC WINAPI HookGetProcAddress(HMODULE mod, LPCSTR procName) {
    FARPROC real = g_origGetProcAddress ? g_origGetProcAddress(mod, procName) : nullptr;
    if (real && mod && (reinterpret_cast<std::uintptr_t>(procName) >> 16) != 0
        && procName[0] == 'i' && std::strcmp(procName, "il2cpp_init") == 0) {
        if (!g_patchAttempted.exchange(true, std::memory_order_acq_rel)
            && mod == GetModuleHandleW(L"GameAssembly.dll")) {
            shared_engine::OpenJournal();
            shared_engine::SecondaryOptions* opts = nullptr;
            if (shared_engine::ApplyGameAssemblyMemoryPatch(mod, opts)) {
                g_gameAssemblyMod = mod;
                g_standaloneOptions = opts;
                std::memcpy(&g_origIl2CppInit, &real, sizeof(g_origIl2CppInit));
                return reinterpret_cast<FARPROC>(&HookIl2CppInit);
            }
        }
    }
    return real;
}

void ConfigureStandaloneGcEnvironment() noexcept {
    const auto setIfUnset = [](const wchar_t* name, const wchar_t* value) {
        SetLastError(ERROR_SUCCESS);
        if (GetEnvironmentVariableW(name, nullptr, 0) == 0 && GetLastError() == ERROR_ENVVAR_NOT_FOUND) {
            SetEnvironmentVariableW(name, value);
        }
    };

    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    const std::uint64_t totalMiB = GlobalMemoryStatusEx(&memory)
        ? (memory.ullTotalPhys / (1024ULL * 1024ULL))
        : 16384ULL;

    // Keep the initial Boehm heap lean (below a single account's live working set)
    // so startup RAM does not bloat, while letting the heap grow smoothly without STW
    // thrashing and decommit freed pages back to Windows when accounts close.
    // Never set GC_USE_ENTIRE_HEAP (bdwgc checks getenv != NULL even for "0").
    const std::uint64_t initialHeapMiB = totalMiB <= 12288ULL ? 192ULL : 256ULL;
    const wchar_t* divisor = totalMiB >= 24576ULL ? L"1" : (totalMiB > 12288ULL ? L"2" : L"3");

    wchar_t heapBytes[32]{};
    _snwprintf_s(heapBytes, std::size(heapBytes), _TRUNCATE, L"%llu",
                 static_cast<unsigned long long>(initialHeapMiB * 1024ULL * 1024ULL));
    setIfUnset(L"GC_INITIAL_HEAP_SIZE", heapBytes);
    setIfUnset(L"GC_FREE_SPACE_DIVISOR", divisor);
    setIfUnset(L"GC_UNMAP_THRESHOLD", L"3");
    setIfUnset(L"GC_FORCE_UNMAP_ON_GCOLLECT", L"1");

    char msg[96]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "gc=configured heap_mb=%llu divisor=%S unmap=3",
                static_cast<unsigned long long>(initialHeapMiB), divisor);
    shared_engine::Log(msg);
}

std::optional<int> RunFirstHost(HINSTANCE inst, LPCWSTR dataDir, LPCWSTR cmdLine, const wchar_t* executable,
                               hot_attach::LaunchPayload& payload, std::size_t hostIndex) {
    background_host::Bootstrap host;
    try {
        if (!shared_engine::CanStartStandaloneHost(executable)) {
            shared_engine::Log("host=client_version_incompatible");
            return std::nullopt;
        }
        if (!host.Prepare(executable, cmdLine, payload.View())) return std::nullopt;
    } catch (const std::exception&) {
        shared_engine::Log("host=prepare_failed");
        return std::nullopt;
    }
    struct WindowObserver {
        HWINEVENTHOOK hook = background_host::ObserveWindowCreation();
        ~WindowObserver() { if (hook) UnhookWinEvent(hook); }
    } observer;

    void* original = nullptr;
    const HMODULE unityPlayer = GetModuleHandleW(L"UnityPlayer.dll");
    if (!observer.hook || !unityPlayer
        || !PatchIatSlot(unityPlayer, "KERNEL32.dll", "GetProcAddress", reinterpret_cast<void*>(&HookGetProcAddress), &original)) {
        return std::nullopt;
    }
    std::memcpy(&g_origGetProcAddress, &original, sizeof(g_origGetProcAddress));
    void* origCreateProcess = nullptr;
    if (PatchIatSlot(unityPlayer, "KERNEL32.dll", "CreateProcessW",
                     reinterpret_cast<void*>(&HookCreateProcessW), &origCreateProcess)) {
        std::memcpy(&g_origCreateProcessW, &origCreateProcess, sizeof(g_origCreateProcessW));
    }
    ConfigureStandaloneGcEnvironment();
    host.Activate();
    payload.Clear();
    shared_engine::standalone::StartupLoadingWindow loading(shared_engine::moduleHandle, executable);
    loading.ObserveLocalView(shared_engine::GetHostConfig().secondaryWindowClass, shared_engine::FIRST_SECONDARY_SESSION);
    char startedMsg[96]{};
    _snprintf_s(startedMsg, sizeof(startedMsg), _TRUNCATE,
                "host=started mode=launcher_process slot=%zu", hostIndex + 1);
    shared_engine::Log(startedMsg);
    return g_origUnityMain2(inst, dataDir, host.CommandLine(), SW_HIDE);
}

int WINAPI HookUnityMain2(HINSTANCE inst, LPCWSTR dataDir, LPWSTR cmdLine, int showCmd) {
    if (!g_origUnityMain2) return ERROR_PROC_NOT_FOUND;
    hot_attach::LaunchPayload payload;
    wchar_t executable[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    if (length && length < MAX_PATH && payload.ReadFromEnvironment()) {
        const auto& config = shared_engine::GetHostConfig();
        auto target = background_host::ConnectOrClaim(executable, payload.View(), config.hotAttachPipeName,
                                                      config.hotAttachMutexName, shared_engine::moduleHandle);
        const auto journalDecision = background_host::DecideLaunchJournal(
            static_cast<bool>(target.claim), static_cast<bool>(target.attached.serverProcess));
        if (journalDecision == background_host::LaunchJournalDecision::OpenForHost) {
            background_host::SelectActiveHostIndex(target.hostIndex);
            shared_engine::OpenJournal();
            if (const auto code = RunFirstHost(inst, dataDir, cmdLine, executable, payload, target.hostIndex)) return *code;
            target.claim.reset();
        }
        payload.Clear();
        if (journalDecision == background_host::LaunchJournalDecision::SkipForRelay) {
            // Relay-only launcher processes hand off their account to the active host and wait;
            // keep the diagnostic directory clean by avoiding empty per-relay log files.
            SetEnvironmentVariableA("ZAAP_HASH", nullptr);
            hot_attach::WaitForServerExit(target.attached);
            return 0;
        }
        shared_engine::OpenJournal();
        if (target.attached.unconfirmed) {
            shared_engine::Log("hot_attach=unconfirmed");
            return ERROR_TIMEOUT;
        }
        shared_engine::Log("host=fallback_classic");
    }
    return g_origUnityMain2(inst, dataDir, cmdLine, showCmd);
}

} // namespace

// version_proxy.def maps these C entry points to the system export names.

extern "C" {

BOOL WINAPI Proxy_GetFileVersionInfoA(LPCSTR a, DWORD b, DWORD c, LPVOID d) {
    const auto& v = RealVersion();
    return v.GetFileVersionInfoA ? v.GetFileVersionInfoA(a, b, c, d) : FALSE;
}
std::uintptr_t WINAPI Proxy_GetFileVersionInfoByHandle(std::uintptr_t a, std::uintptr_t b, std::uintptr_t c, std::uintptr_t d) {
    const auto& v = RealVersion();
    return v.GetFileVersionInfoByHandle ? v.GetFileVersionInfoByHandle(a, b, c, d) : 0;
}
BOOL WINAPI Proxy_GetFileVersionInfoExA(DWORD a, LPCSTR b, DWORD c, DWORD d, LPVOID e) {
    const auto& v = RealVersion();
    return v.GetFileVersionInfoExA ? v.GetFileVersionInfoExA(a, b, c, d, e) : FALSE;
}
BOOL WINAPI Proxy_GetFileVersionInfoExW(DWORD a, LPCWSTR b, DWORD c, DWORD d, LPVOID e) {
    const auto& v = RealVersion();
    return v.GetFileVersionInfoExW ? v.GetFileVersionInfoExW(a, b, c, d, e) : FALSE;
}
DWORD WINAPI Proxy_GetFileVersionInfoSizeA(LPCSTR a, LPDWORD b) {
    const auto& v = RealVersion();
    return v.GetFileVersionInfoSizeA ? v.GetFileVersionInfoSizeA(a, b) : 0;
}
DWORD WINAPI Proxy_GetFileVersionInfoSizeExA(DWORD a, LPCSTR b, LPDWORD c) {
    const auto& v = RealVersion();
    return v.GetFileVersionInfoSizeExA ? v.GetFileVersionInfoSizeExA(a, b, c) : 0;
}
DWORD WINAPI Proxy_GetFileVersionInfoSizeExW(DWORD a, LPCWSTR b, LPDWORD c) {
    const auto& v = RealVersion();
    return v.GetFileVersionInfoSizeExW ? v.GetFileVersionInfoSizeExW(a, b, c) : 0;
}
DWORD WINAPI Proxy_GetFileVersionInfoSizeW(LPCWSTR a, LPDWORD b) {
    const auto& v = RealVersion();
    return v.GetFileVersionInfoSizeW ? v.GetFileVersionInfoSizeW(a, b) : 0;
}
BOOL WINAPI Proxy_GetFileVersionInfoW(LPCWSTR a, DWORD b, DWORD c, LPVOID d) {
    const auto& v = RealVersion();
    return v.GetFileVersionInfoW ? v.GetFileVersionInfoW(a, b, c, d) : FALSE;
}
DWORD WINAPI Proxy_VerFindFileA(DWORD a, LPCSTR b, LPCSTR c, LPCSTR d, LPSTR e, PUINT f, LPSTR g, PUINT h) {
    const auto& v = RealVersion();
    return v.VerFindFileA ? v.VerFindFileA(a, b, c, d, e, f, g, h) : 0;
}
DWORD WINAPI Proxy_VerFindFileW(DWORD a, LPCWSTR b, LPCWSTR c, LPCWSTR d, LPWSTR e, PUINT f, LPWSTR g, PUINT h) {
    const auto& v = RealVersion();
    return v.VerFindFileW ? v.VerFindFileW(a, b, c, d, e, f, g, h) : 0;
}
DWORD WINAPI Proxy_VerInstallFileA(DWORD a, LPCSTR b, LPCSTR c, LPCSTR d, LPCSTR e, LPCSTR f, LPSTR g, PUINT h) {
    const auto& v = RealVersion();
    return v.VerInstallFileA ? v.VerInstallFileA(a, b, c, d, e, f, g, h) : 0;
}
DWORD WINAPI Proxy_VerInstallFileW(DWORD a, LPCWSTR b, LPCWSTR c, LPCWSTR d, LPCWSTR e, LPCWSTR f, LPWSTR g, PUINT h) {
    const auto& v = RealVersion();
    return v.VerInstallFileW ? v.VerInstallFileW(a, b, c, d, e, f, g, h) : 0;
}
DWORD WINAPI Proxy_VerLanguageNameA(DWORD a, LPSTR b, DWORD c) {
    const auto& v = RealVersion();
    return v.VerLanguageNameA ? v.VerLanguageNameA(a, b, c) : 0;
}
DWORD WINAPI Proxy_VerLanguageNameW(DWORD a, LPWSTR b, DWORD c) {
    const auto& v = RealVersion();
    return v.VerLanguageNameW ? v.VerLanguageNameW(a, b, c) : 0;
}
BOOL WINAPI Proxy_VerQueryValueA(LPCVOID a, LPCSTR b, LPVOID* c, PUINT d) {
    const auto& v = RealVersion();
    return v.VerQueryValueA ? v.VerQueryValueA(a, b, c, d) : FALSE;
}
BOOL WINAPI Proxy_VerQueryValueW(LPCVOID a, LPCWSTR b, LPVOID* c, PUINT d) {
    const auto& v = RealVersion();
    return v.VerQueryValueW ? v.VerQueryValueW(a, b, c, d) : FALSE;
}

} // extern "C"

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID lpvReserved) {
    if (reason == DLL_PROCESS_ATTACH) {
        shared_engine::moduleHandle = instance;
        DisableThreadLibraryCalls(instance);
        // Only the game executable owns Unity startup.
        if (IsDofusProcess()) {
            void* orig = nullptr;
            if (PatchIatSlot(GetModuleHandleW(nullptr), "UnityPlayer.dll", "UnityMain2",
                             reinterpret_cast<void*>(&HookUnityMain2), &orig)) {
                std::memcpy(&g_origUnityMain2, &orig, sizeof(g_origUnityMain2));
            }
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        // During process termination, other threads may still reference this memory.
        // Let Windows reclaim the address space.
        if (lpvReserved != nullptr) return TRUE;
        if (shared_engine::vehHandle) {
            RemoveVectoredExceptionHandler(shared_engine::vehHandle);
            shared_engine::vehHandle = nullptr;
        }
        shared_engine::ReleaseGameAssemblyMemoryPatch();
    }
    return TRUE;
}
