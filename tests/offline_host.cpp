#include "host/host_hooks.h"
#include <cstdlib>
#include <iostream>

namespace shared_engine {

[[noreturn]] static void UnexpectedHostCall(const char* function) {
    std::cerr << "Unexpected host call: " << function << '\n';
    std::exit(EXIT_FAILURE);
}

static HWND surface{};

void SetOfflineSurface(HWND window) { surface = window; }

const HostConfig& GetHostConfig() {
    static const HostConfig config = [] {
        HostConfig value{};
        value.secondaryWindowClass = L"SharedEngine.OfflineSecondary";
        return value;
    }();
    return config;
}

void OnHotAttachServerStarted() { UnexpectedHostCall(__func__); }
bool IsAuthorizedHotAttachClientExe(const wchar_t*, const wchar_t*) { UnexpectedHostCall(__func__); }
bool HasExtraSecondarySessionEnv() { UnexpectedHostCall(__func__); }
void ReadHostSecondarySessionsFromEnv() { UnexpectedHostCall(__func__); }

bool IsNeutralUnityHost() {
    if (!surface) UnexpectedHostCall(__func__);
    return true;
}
bool IsNeutralEngineValidation() { UnexpectedHostCall(__func__); }
void ObserveNeutralEngineStartup() { UnexpectedHostCall(__func__); }
HWND UnityHostSurface() {
    if (!surface) UnexpectedHostCall(__func__);
    return surface;
}
bool PrepareUnityHostSurface() { UnexpectedHostCall(__func__); }
void TickNeutralUnityHost() { UnexpectedHostCall(__func__); }
void NotifyNeutralUnityHostClosing(int) { UnexpectedHostCall(__func__); }
int ReadRequestedAccountRevision() { UnexpectedHostCall(__func__); }

bool BindAccountsApi(HMODULE) { UnexpectedHostCall(__func__); }
int AccountFromBus(void*) { UnexpectedHostCall(__func__); }
bool LoadAddedAccountProfile(int, const AddedAccountLaunch&) { UnexpectedHostCall(__func__); }
bool LoadAccountContexts() { UnexpectedHostCall(__func__); }
bool ReadPendingAccounts(std::uint16_t&, AddedAccountLaunch*) { UnexpectedHostCall(__func__); }
bool PrepareSecondaryNetwork() { UnexpectedHostCall(__func__); }
void OnSessionSlotClosed(int) { UnexpectedHostCall(__func__); }
void* CachedConfiguration(void*) { UnexpectedHostCall(__func__); }
void AttachChatNetwork(void*, int) { UnexpectedHostCall(__func__); }
void HandleSharedVideoUrl(void*, void*, const void*, const void*) { UnexpectedHostCall(__func__); }
std::uintptr_t HandleAccountHttpCall(void*, std::uintptr_t, void*, SessionCall, const void*, const void*, void*) {
    UnexpectedHostCall(__func__);
}
std::uintptr_t HandleSharedWebRequest(void*, const void*, const void*) { UnexpectedHostCall(__func__); }
std::uintptr_t HandleConfigurationCall(void*, void*, SessionCall, const void*, const void*) { UnexpectedHostCall(__func__); }
std::uintptr_t HandleAccountCall(void*, std::uintptr_t, void*, SessionCall, const void*, const void*, void*) {
    UnexpectedHostCall(__func__);
}

} // namespace shared_engine
