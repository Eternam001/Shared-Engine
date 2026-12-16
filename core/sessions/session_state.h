#pragma once

#include "runtime/runtime_state.h"
#include "session_abi.h"
#include "session_slots.h"
#include <array>
#include <string_view>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

inline std::atomic<int> targetSessionCount{2};

struct SessionApi {
    void* compositorClass;
    void* documentClass;
    void* linkClass;
    void* staticPrimaryLink;
    void* compositorBusField;
    void* connectionBusField;
    void* secondaryConnectionClass;
    void* chatServiceClass;
    void* chatProviderClass;
    void* chatBusField;
    void* chatProviderField;
    void* (*documentObject)(void*, const void*);
    void* (*documentPanelSettings)(void*, const void*);
    void (*setPanelSettings)(void*, void*, const void*);
    void* (*cloneObject)(void*, const void*);
    bool (*isLinkOpen)(void*, const void*);
    void (*closeLink)(void*, const void*);
    void* (*openLink)(void*, void*, const void*);
    void* (*token)(void*, void*, int, const void*);
    void* (*setting)(void*, void*, void*, const void*);
    void* (*identityObj)(void*, void*, const void*);
    void* (*language)(void*, void*, const void*);
    void* (*update)(void*, void*, const void*);
    void* (*changeLanguage)(void*, void*, void*, const void*);
};

struct SecondarySession {
    void* compObj;
    void* bus;
    void* link;
    void* rootNode;
    void* hostDocument;
    void* secondaryDocument;
    // Each session owns these references until shutdown because async calls can span Unity frames.
    std::array<void*, 6> references;
};

inline SessionApi sessionApi{};
inline bool sessionApiReady = false;
inline SecondaryOptions* secondaryOptions = nullptr; // Shared array of MAX_SECONDAIRES slots.
inline SecondaryOptions* SessionOptionsFor(int s) {
    return (secondaryOptions && IsSecondarySession(s)) ? &secondaryOptions[s - 1] : nullptr;
}
inline std::array<SecondarySession, MAX_SESSIONS> secondarySessions{};
inline std::array<std::atomic<const SecondarySession*>, MAX_SESSIONS> publishedSessions{};
inline thread_local void* currentLoadingRoot = nullptr;
struct SessionChatProvider { void* reference; int session; };
inline SRWLOCK chatLock = SRWLOCK_INIT;
inline std::array<SessionChatProvider, 64> chatProviders{};
inline std::atomic<bool> unownedChatCount{false};

// UniTask and Awaiter layouts from IL2CPP 3.7.14.18 metadata.
struct ZaapTaskState {
    void* source;
    std::int16_t token;
};
static_assert(sizeof(ZaapTaskState) == 16);

enum class BootstrapState { Available, Linking, WaitingForUi, Composing, Running, Stopping, Stopped };
enum class PreparingCompositor { Waiting, Refused, Started };

struct BootstrapApi {
    const void* (*classType)(void*);
    void* (*objectType)(const void*);
    void* (*str)(const char*);
    void (*throwException)(void*);
    void (*writeField)(void*, void*, void*);
    void (*writeRefField)(void*, void*, void*);
    const void* linkCtor;
    void* paramsClass;
    bool (*paramsValid)(void*, const void*);
    bool (*stringsEqual)(void*, void*, const void*);
    int (*taskState)(ZaapTaskState*, const void*);
    void (*taskResult)(ZaapTaskState*, const void*);
    void* objectClass;
    void* exceptionClass;
    void* canvasClass;
    const void* objectCtor;
    const void* exceptionCtor;
    void* (*primaryUiTag)(const void*);
    void* (*findObject)(void*, const void*);
    void* (*getComponent)(void*, void*, const void*);
    void* (*addComponent)(void*, void*, const void*);
    bool (*isObjectActive)(void*, const void*);
    void (*setObjectActive)(void*, bool, const void*);
    void (*keepObject)(void*, const void*);
    void* (*getVisualTreeAsset)(void*, const void*);
    void (*setVisualTreeAsset)(void*, void*, const void*);
    void* (*mainCamera)(const void*);
    void (*canvasRenderMode)(void*, int, const void*);
    void (*canvasCamera)(void*, void*, const void*);
};

struct SecondaryBootstrap {
    std::atomic<BootstrapState> stateObj{BootstrapState::Available};
    ULONGLONG deadlineMs;
    ULONGLONG nextUiRetryMs;
    void* link;
    void* linkHandle;
    ZaapTaskState task;
    void* taskHandle;
    void* uiObject;
    void* secondaryCameraObject;
    void* compositorObject;
    void* compObj;
    void* hostDocument;
    void* secondaryDocument;
    void* secondaryCamera;
    void* secondaryPanel;
    void* viewportHandle;
    void* texture;
    void* progress;
    void* errorHandle;
    const char* step;
};

struct SessionLauncherParams {
    bool isReady;
    bool attempted;
    std::array<std::array<char, 256>, 5> valList;
};

struct AddedAccountLaunch {
    std::array<std::array<char, 256>, 5> launchFields;
    std::array<char, 65> deviceHash;
    std::array<char, 41> unityId;
};
static_assert(sizeof(AddedAccountLaunch) == 5 * 256 + 65 + 41);

inline BootstrapApi bootstrapApi{};
inline std::array<SecondaryBootstrap, MAX_SESSIONS> bootstraps{}; // Unity thread only.
inline std::array<SessionLauncherParams, MAX_SESSIONS> sessionLauncherParams{};
inline std::array<std::atomic<void*>, MAX_SESSIONS> closedSessionErrors{};
inline bool bootstrapApiReady = false;
inline std::atomic<bool> hotAttachActive{false};
inline HANDLE hotAttachThread = nullptr;
inline SRWLOCK hotAttachLock = SRWLOCK_INIT;
constexpr ULONGLONG LINK_DELAY_MS = 45000;
constexpr ULONGLONG COMPOSITION_DELAY_MS = 120000;

inline SRWLOCK primaryBusLock = SRWLOCK_INIT;
inline void* primaryBusHandle = nullptr;
inline thread_local int buildingChatAccount = -1;
inline bool secondaryShopPageObserved = false;
inline bool requestedAccountContexts = false;
inline std::atomic<bool> accountsApiReady{false};

struct WorkerParameters {
    void* worker;
    void* parameters;
};

inline thread_local void** currentLinkParameters = nullptr;
inline SRWLOCK primaryParamsLock = SRWLOCK_INIT;
inline WorkerParameters primaryParameters{};

bool BindSessionApi();

bool RegisterSecondarySession(int s, void* compObj, void* hostDocument, void* secondaryDocument, void* link);

bool BindBootstrapApi(HMODULE gameModule);

int OwningSecondarySession(void* service, void* busField);

int SessionFromCompositor(void* compObj);
int SessionFromVisualBus(void* bus);

void HandleGzkNetworkStateMachine(void* destTarget, SessionCall call, const void* original, const void* methodInfo);
void DrainDeferredNetworkQueues();
void ReleaseDeferredNetworkQueue(int s);

void HandleNetworkEvent(void* bus, void* type, void* message, void* gyg, void* gyh, const void* original);

int AccountFromServiceRegistry(void* registry);

int IntParameter(void* parameters, const char* nameStr);
void ReleasePrimaryParameters();
std::uintptr_t HandleLinkParameters(void* argument, void* worker, SessionCall call,
                                     const void* original, const void* methodInfo);
void* PrimaryLinkParameters();
bool DistinctParameters(void* parameters);
bool StartSecondaryLink(int s, void* parameters);
void StartHotAttachServer();
bool StageFirstLauncherAccount(std::string_view request);
void StartFromLauncher();
bool HasPendingAccountRequest();

PreparingCompositor PrepareSecondaryCompositor(int s);
bool ConnectSecondaryCompositor(int s, void* compObj, void* progress);
void StopBootstrap(int s);
void AdvanceBootstrap(void* compObj);
void BindChatProvider(void* provider, int s);
int SessionFromChatProvider(void* provider);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
