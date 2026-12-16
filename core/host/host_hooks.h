#pragma once
// The host supplies these services at link time.
#include <cstdint>
#include <windows.h>

namespace shared_engine {

enum class SessionCall : unsigned;
struct AddedAccountLaunch;

struct HostConfig {
    const wchar_t* hotAttachPipeName;
    const wchar_t* hotAttachMutexName;
    const char* hotAttachEnvVarA;
    const wchar_t* hotAttachEnvVarW;
    const wchar_t* perfTelemetryEnvVarW;
    bool perfOptInByDefault;
    const wchar_t* secondaryWindowClass;
    const char* inputMouseLayoutName;
    const char* inputMouseLayoutJson;
    const char* inputKeyboardLayoutName;
    const char* inputKeyboardLayoutJson;
    const wchar_t* journalFilenameFmt;
    const wchar_t* perfFilenameFmt;
    HANDLE (*openProcessLog)(HMODULE, const wchar_t*) noexcept = nullptr;
    bool timestampLogEvents = false;
};

const HostConfig& GetHostConfig();

// Host lifetime and hot attach.
void OnHotAttachServerStarted();
bool IsAuthorizedHotAttachClientExe(const wchar_t* fullPath, const wchar_t* hostDirectory);
bool HasExtraSecondarySessionEnv();
void ReadHostSecondarySessionsFromEnv();

// Render host lifetime and windows.
bool IsNeutralUnityHost();
bool IsNeutralEngineValidation();
void ObserveNeutralEngineStartup();
HWND UnityHostSurface();
bool PrepareUnityHostSurface();
void TickNeutralUnityHost();
void NotifyNeutralUnityHostClosing(int s);
int ReadRequestedAccountRevision();

// Session and network services.
bool BindAccountsApi(HMODULE game);
int AccountFromBus(void* bus);
bool LoadAddedAccountProfile(int slot, const AddedAccountLaunch& account);
bool LoadAccountContexts();
bool ReadPendingAccounts(std::uint16_t& outSlotMask, AddedAccountLaunch* outAccounts);
bool PrepareSecondaryNetwork();
void OnSessionSlotClosed(int s);
void* CachedConfiguration(void* url);
void AttachChatNetwork(void* connObj, int accountSlot);
void HandleSharedVideoUrl(void* compPtr, void* url, const void* original, const void* methodInfo);
std::uintptr_t HandleAccountHttpCall(void* argument, std::uintptr_t next, void* owner, SessionCall call,
                               const void* original, const void* methodInfo, void* third);
std::uintptr_t HandleSharedWebRequest(void* url, const void* original, const void* methodInfo);
std::uintptr_t HandleConfigurationCall(void* argument, void* owner, SessionCall call,
                                  const void* original, const void* methodInfo);
std::uintptr_t HandleAccountCall(void* argument, std::uintptr_t next, void* owner, SessionCall call,
                           const void* original, const void* methodInfo, void* third);

} // namespace shared_engine
