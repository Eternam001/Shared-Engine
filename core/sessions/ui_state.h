#pragma once

#include "runtime/runtime_state.h"
#include "engine_types.h"
#include "input/input_state.h"
#include "layer_state.h"
#include "runtime/perf_telemetry.h"
#include "session_abi.h"
#include <array>
#include <vector>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

struct UiOwnerSession {
    void* clsPtr;
    void* busField;
};

struct UiApi {
    std::array<UiOwnerSession, 4> services;
    static constexpr auto viewportIndex = static_cast<unsigned>(SessionCall::TooltipsDocument)
                                        - static_cast<unsigned>(SessionCall::LayersRoot);
    void* viewportCameraField;
    const void* viewportApplyRect;
    const void* viewportLayoutBars;
    UnityRect (*viewportRect)(void*, const void*);
    void* visualLayerClass;
    void* layerOrderField;
    void* layerNameField;
    void* listField;
    const void* layerCtor;
    std::array<void*, LAYER_COUNT> layerFields;
    void* widgetsManagerClass;
    void* widgetsManagerField;
    void* busClass;
    void* busPauseCountField;
    void (*writeStatic)(void*, void*);
    void* (*visualElementPanel)(void*, const void*);
    void (*resumingNetworkBus)(void*, const void*);
};

inline UiApi uiApi{};
inline bool uiApiReady = false;
inline bool secondaryLayersRootObserved = false;
inline std::atomic<bool> secondaryDefaultLayerObserved{false};
inline bool secondaryExplicitLayerObserved = false;
inline bool secondaryWidgetsManagerObserved = false;

struct ViewInstancesApi {
    void* transformClass;
    void* (*objectTransform)(void*, const void*);
    bool (*isRootCanvas)(void*, const void*);
    int (*canvasRenderMode)(void*, const void*);
    void* (*canvasCamera)(void*, const void*);
    float (*canvasDistance)(void*, const void*);
    void (*setCanvasDistance)(void*, float, const void*);
    float (*nearClipPlane)(void*, const void*);
    float (*farClipPlane)(void*, const void*);
};

struct ViewCompositionApi {
    void* (*allocArray)(void*, size_t);
    void (*writeArrayElement)(void*, void**, void*);
    void (*parent)(void*, void*, bool, const void*);
};

inline ViewCompositionApi viewCompositionApi{};
inline bool viewCompositionApiReady = false;

// Slot 0 belongs to the host. Positive slots identify account views and -1 means unknown.
inline thread_local int visualSession = UNKNOWN_SESSION;

struct PreviousVisualContext {
    int session;
    int sessionLayers;
    bool switchedMouse;
    bool switchedFactory;
    bool switchedConverters;
    bool switchedStaticMap;
    bool switchedGenericStatics;
    int previousFactory;
    int previousConverters;
    int previousStaticMap;
    int previousGenericStatics;
    CurrentDevices previousDevices;
    CurrentDevices physicalDevices;
};

struct InstanceParameters {
    Vec3 position;
    std::array<float, 4> rotation;
    void* parent;
    bool world;
    bool place;
};
static_assert(offsetof(InstanceParameters, parent) == 0x20 && sizeof(InstanceParameters) == 0x30);

inline ViewInstancesApi viewInstancesApi{};
inline bool viewInstancesApiReady = false;
inline thread_local void* parentDuringActivation = nullptr;
// Parent identity survives scene removal while an Addressables request is pending.
inline std::array<void*, MAX_SESSIONS> viewsParentHandle{};
inline bool secondaryRootCanvasObserved = false;
inline bool secondaryPrefabDocumentObserved = false;
inline std::atomic<bool> secondaryPrefabActivationObserved{false};
inline std::atomic<bool> secondaryPrefabParentObserved{false};

inline bool secondaryManipulatorTooltipObserved = false;
inline bool secondaryBannerTooltipObserved = false;

struct StaticRefField {
    void* fieldPtr;
    void* typeClass;
    bool allocForSecondary;
    bool seedActionBarLines = false;
    void* countField = nullptr;
    void* freeCountField = nullptr;
    std::array<char, 48> label{};
};

struct ObservedStaticField {
    void* fieldPtr = nullptr;
    void* countField = nullptr;
    void* freeCountField = nullptr;
    std::array<char, 48> label{};
};

struct VisualElementDictInfo {
    void* fieldPtr = nullptr;
    void* entriesField = nullptr;
    void* countField = nullptr;
    std::int32_t entryStride = 0;
    std::size_t hashOffset = 0;
    std::size_t keyOffset = 0;
    const void* removeMethod = nullptr;
};

struct PvSpriteCacheInfo {
    void* fieldPtr = nullptr;
    void* entriesField = nullptr;
    void* countField = nullptr;
    void* freeCountField = nullptr;
    void* keyClass = nullptr;
    std::int32_t entryStride = 0;
    std::int32_t keySize = 0;
    std::size_t hashOffset = 0;
    std::size_t keyOffset = 0;
    std::size_t valueOffset = 0;
    std::size_t keyItem1Offset = 0;
    bool hasKeyItem1 = false;
    const void* removeMethod = nullptr;
};

struct PvInFlightKeysDictInfo {
    void* fieldPtr = nullptr;
    void* entriesField = nullptr;
    void* countField = nullptr;
    std::int32_t entryStride = 0;
    std::size_t hashOffset = 0;
    std::size_t keyOffset = 0;
};

struct UiSpriteInspector {
    void* veChildrenField = nullptr;
    void* childrenItemsField = nullptr;
    void* childrenSizeField = nullptr;
    std::size_t veVisualDataRefOffset = 0;
    std::size_t refVisualDataSpriteOffset = 0;
    bool directStyleReady = false;
    void* veInlineStyleField = nullptr;
    void* inlineValuesManagedField = nullptr;
    void* svmItemsField = nullptr;
    void* svmSizeField = nullptr;
    std::int32_t svmStride = 0;
    std::size_t svmValueOffset = 0;
    bool inlineStyleReady = false;
    void* uiImageClass = nullptr;
    void* uiImageSpriteField = nullptr;
    void* spriteRendererType = nullptr;
    void* (*spriteRendererSprite)(void*, const void*) = nullptr;
};

struct StaticValueField {
    void* fieldPtr;
    std::uint8_t byteSize;
    std::array<std::uint8_t, 8> defaultValue;
    std::array<std::array<std::uint8_t, 8>, MAX_SESSIONS> valList;
};

struct GenericStaticsApi {
    bool (*isValueType)(void*);
    std::int32_t (*valueSize)(void*, std::uint32_t*);
    std::vector<void*> classes;
    std::vector<StaticRefField> refs;
    void* activeElementField = nullptr;
    std::vector<StaticValueField> vals;
    std::vector<ObservedStaticField> observedGlobals;
    std::vector<VisualElementDictInfo> pvVisualElementDicts;
    std::array<VisualElementDictInfo, 2> dofusCursorMaps{};
    std::size_t dofusCursorMapCount = 0;
    PvSpriteCacheInfo pvSpriteCache;
    std::vector<PvInFlightKeysDictInfo> pvInFlightSpriteDicts;
    UiSpriteInspector spriteInspector;
};

inline GenericStaticsApi genericStaticsApi{};
// Main-thread totals only. Never keep a managed object for diagnostics.
struct UiCleanupTotals {
    std::uint64_t cursorKeys = 0;
    std::uint64_t fighterKeys = 0;
    std::uint64_t buffKeys = 0;
    std::uint64_t truncatedSnapshots = 0;
    std::uint64_t spriteKeys = 0;
    std::uint64_t spriteReleases = 0;
    std::uint64_t spriteBlocked = 0;
};
inline UiCleanupTotals uiCleanupTotals{};
inline bool genericStaticsApiReady = false;
inline std::array<void*, MAX_SESSIONS> genericStaticsRefs{};
inline int activeGenericStaticsSession = 0;

bool BindUiApi(HMODULE gameModule);

bool DistinctServices(void* first, void* second, void* klass);
bool IsSecondarySessionView(int s, void* compObj, void* hostPanel, void* secondaryPanel);

bool BindViewInstancesApi(HMODULE gameModule);

bool BindViewCompositionApi(HMODULE gameModule);

PreviousVisualContext EnterVisualContext(int requested, SwitchOrigin origin = SwitchOrigin::Other);
void LeaveVisualContext(const PreviousVisualContext& prevVal);

bool BindGenericStaticsApi(HMODULE gameModule);
void* FindTradeHubAuctionListField(void* clsTradeHub, void* clsAuctionItemsList, void* (*getElementClass)(void*));
bool PrepareGenericStatics(int s);
void SwitchGenericStatics(int accountSlot);
void ReleaseGenericStatics(int s = -1);
std::uint32_t PurgePanelVisualElementDicts(void* closedPanel);
std::uint32_t PurgeDofusCursorHandlerMaps(void* element);
struct CombatUiSnapshot;
void CaptureCombatBinding(void* owner, CombatUiSnapshot& snapshot, bool buffs);
void CaptureBuffChildren(void* container, CombatUiSnapshot& snapshot);
std::uint32_t PurgeDiscardedCombatElements(const CombatUiSnapshot& snapshot);
std::uint32_t PurgeVisualElementSubtreeFromDicts(void* rootNode, bool includeRoot);
std::uint32_t PurgePvSpriteCacheIfDue(std::uint64_t nowMs = 0, bool immediate = false);

void HandleQuantityPopupStateMachine(void* stateMachine, bool positioning, const void* original, const void* methodInfo);

std::uintptr_t HandleDragAndDropRoot(void* manipulator, const void* original, const void* methodInfo);
std::uintptr_t HandleContextMenuRoot(void* service, const void* original, const void* methodInfo);
void HandleUiMapDragStateMachine(void* stateMachine, const void* original, const void* methodInfo);
void HandleColorPickerStateMachine(void* stateMachine, const void* original, const void* methodInfo);
void HandleContextMenuFocusStateMachine(void* stateMachine, const void* original, const void* methodInfo);
void HandleViewStateMachine(void* stateMachine, SessionCall call, const void* original, const void* methodInfo);

void HandleBannerTooltipTimer(void* builder, const void* original, const void* methodInfo);

void HandleServiceBusStateMachine(void* stateMachine, SessionCall call, const void* original, const void* methodInfo);
void HandleCombatCarryStepStateMachine(void* stateMachine, const void* original, const void* methodInfo);
void HandleReloginTokenWaitStateMachine(void* stateMachine, const void* original, const void* methodInfo);
void HandleAuthScreenCtorBdc(void* evt, bool autoConnect, bool showLoginUi,
                                   const void* original, const void* methodInfo);
void HandleAddUiMapElement(void* parent, void* child, const void* original, const void* methodInfo);
void HandleRefreshUiMapMarkers(void* uiMap, bool rebuildTiles, const void* original, const void* methodInfo);
void DrainUiMapRefreshes();
void HandleShowUiMapMinimap(void* uiMap, bool flag, const void* original, const void* methodInfo);
void HandleShowMinimapBanner(void* uiMap, void* callback, const void* original, const void* methodInfo);
void DrainUiMapMinimapDisplays();
void HandleDofusCursorRemoveHandler(void* element, const void* original, const void* methodInfo);
void HandleTimelineFighterReset(void* fighterUi, const void* original, const void* methodInfo);
void HandleBuffSpellsClear(void* buffUi, const void* original, const void* methodInfo);
void HandlePrepareTooltipManipulator(void* manipulator, const void* original, const void* methodInfo);

void HandlePanelBlur(void* panelObj, const void* original, const void* methodInfo);

void HandleRefreshUiSlot(void* slot, const void* original, const void* methodInfo);

void HandleResetEobDebugConsole(void* service, const void* original, const void* methodInfo);

bool OpenSecondaryViewsRoot(int s);
void ConnectViewInstance(int s, void* objPtr);

bool IsVisualElement(void* destTarget);
bool UiConsumesPointer(int s, void* panelObj, Vec2 position);

void InvokeVisualCycle(void* argument, void* compObj, SessionCall call, const void* original,
                        const void* methodInfo);
void HandleVisualEvent(void* bus, std::uintptr_t next, void* message, SessionCall call,
                         const void* original, const void* methodInfo);

void* ScreenWithRoot(void* (*original)(const void*), const void* methodInfo, void* rootNode);
std::uintptr_t HandleUiCall(SessionCall call, void* argument, void* owner,
                             const void* original, const void* methodInfo);
void LoadViewWithLayer(void* loaderObj, void* asset, const void* original, const void* methodInfo);
int SessionFromViewParent(void* viewUi, void** outParent = nullptr);
void ActivateViewWithParent(void* instance, const void* original, const void* methodInfo);
void* PrefabParent(void* explicitLayer);
std::uintptr_t CreateViewPrefab(InstanceParameters* parameters, void* source, const void* original, const void* methodInfo);

void PrepareInteractionWithParent(void* stateMachine, const void* original, const void* methodInfo);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
