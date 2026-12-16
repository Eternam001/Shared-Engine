#pragma once

#include "runtime/runtime_state.h"
#include "engine_types.h"
#include "session_abi.h"
#include "session_slots.h"
#include <array>
#include <vector>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

// Scene, PhysicsScene and ManagedSpanWrapper layouts for the target build.
using UnityScene = std::int32_t;
struct PhysicsScene { std::uint32_t index, version; };
struct UnitySceneName { const wchar_t* text; std::int32_t lenVal; };
static_assert(sizeof(PhysicsScene) == 8 && sizeof(UnitySceneName) == 16);

struct WorldApi {
    void* (*resolveIcall)(const char*);
    int (*getStringLength)(void*);
    std::uint32_t (*arrayLength)(void*);
    std::uint32_t (*arrayHeaderBytes)();
    void* renderClass;
    void* renderField;
    void* nativePtrField;
    void* rendererClass;
    bool (*isSceneValid)(UnityScene*, const void*);
    bool (*isSceneLoaded)(UnityScene*, const void*);
    UnityScene (*activeScene)(const void*);
    void* (*unloadScene)(UnityScene, int, const void*);
    void* (*unloadUnusedAssets)(const void*);
    void (*gcCollect)(int);
    void (*moveObjectToScene)(void*, UnityScene, const void*);
    UnityScene (*objectScene)(void*, const void*);
    int (*getObjectLayer)(void*, const void*);
    void (*setObjectLayer)(void*, int, const void*);
    void* objectListClass;
    const void* objectListCtor;
    const void* clearRootList;
    void* listItemsField;
    void* listSizeField;
    void (*getSceneRoots)(UnityScene*, void*, const void*);
    UnityScene (*getCameraScene)(void*, const void*);
    void (*setCameraScene)(void*, UnityScene, const void*);
    int (*getCameraCullingMask)(void*, const void*);
    void (*setCameraCullingMask)(void*, int, const void*);
    int (*cameraCount)(const void*);
    void* (*getAllCameras)(const void*);
    void* (*getFirstChildComponent)(void*, void*, bool, const void*);
    void* (*getRenderersInChildren)(void*, void*, bool, const void*);
    void* (*getRenderersInChildrenList)(void*, void*, bool, bool, bool, bool, void*, const void*);
    void* componentListClass;
    const void* componentListCtor;
    const void* clearComponentList;
    void* componentListItemsField;
    void* componentListSizeField;
    void* (*componentGameObject)(void*, const void*);
    PhysicsScene (*defaultPhysicsScene)(const void*);
    void* (*pointerCaptured)(void*, int, const void*);
    void* (*documentRootElement)(void*, const void*);
    void* (*panelRootElement)(void*, const void*);
    void* (*pickElement)(void*, Vec2, int, const void*);
    void* (*visualElementParent)(void*, const void*);
    UnityRect (*elementWorldBound)(void*, const void*);
    int (*selectionMode)(void*, const void*);
    void* visualClass;
    void (*createScene)(const UnitySceneName*, const int*, UnityScene*);
    void (*getPhysicsScene)(const UnityScene*, PhysicsScene*);
    bool (*isPhysicsSceneValid)(const PhysicsScene*);
    void (*simulatePhysics)(const PhysicsScene*, float, int, int);
    int (*frameCount)();
    double (*physicsAccumulator)();
    float (*physicsStep)();
    bool (*background)();
    void (*setRunInBackground)(bool);
    void* cameraSceneIcall;
    std::uint64_t (*getObjectSceneMask)(void*);
};

struct MapButtonPulse {
    int receivedFrame{-1};
    int readFrame{-1};

    constexpr bool Available(int frameCount) const {
        if (receivedFrame < 0) return false;
        if (readFrame >= 0) return readFrame == frameCount;
        return frameCount == receivedFrame || (frameCount > 0 && frameCount - 1 == receivedFrame);
    }

    constexpr bool Read(int frameCount) {
        if (!Available(frameCount)) return false;
        readFrame = frameCount;
        return true;
    }
};

struct MapButton {
    MapButtonPulse pressed;
    MapButtonPulse releaseFlag;
    Vec3 position;
    Vec3 releasePosition;
    bool isDown;

    void Pressed(int frameCount, Vec3 pressPosition) {
        isDown = true;
        pressed = {frameCount, -1};
        releaseFlag = {};
        position = pressPosition;
        releasePosition = pressPosition;
    }

    void Release(int frameCount) {
        Release(frameCount, position);
    }

    void Release(int frameCount, Vec3 releasePos) {
        if (!isDown) return;
        isDown = false;
        releaseFlag = {frameCount, -1};
        releasePosition = releasePos;
    }

    bool Held(int frameCount) const {
        return isDown || (releaseFlag.Available(frameCount) && pressed.Available(frameCount));
    }

    bool ReadRelease(int frameCount) {
        // The grid checks presses first. Deliver a quick release on a separate Update.
        if (pressed.Available(frameCount)) {
            if (releaseFlag.Available(frameCount)) releaseFlag.receivedFrame = frameCount;
            return false;
        }
        return releaseFlag.Read(frameCount);
    }

    bool PendingRead(int frameCount) const {
        const bool pressPending = pressed.receivedFrame >= 0 && pressed.readFrame < 0
            && pressed.Available(frameCount);
        const bool releasePending = releaseFlag.receivedFrame >= 0 && releaseFlag.readFrame < 0
            && releaseFlag.Available(frameCount);
        return pressPending || releasePending;
    }
};

struct SessionRender {
    UnityScene scene;
    UnityScene cameraSceneApplied;
    UnityScene initialCameraScene;
    UnityScene layerSweepScene;
    ULONGLONG nextLayerSweep;
    std::uint32_t nextLayerRoot;
    int initialCameraMask;
    void* camera;
    void* mapOwner;
    bool sceneAssigned;
    bool initialMaskKnown;
};

struct SecondaryWorld {
    PhysicsScene physicsScene;
    bool created;
    bool show;
    bool log;
    bool loggedLayerIsolation;
    bool layersToSync;
    bool restoreRunInBackground;
    void* rendererType;
    void* canvasType;
    void* documentType;
    void* sceneRootsList;
    std::array<void*, 64> rootsList;
    std::array<MapButton, 3> buttons;
    Vec2 wheel;
    bool pointerOverUi;
    double physicsAccumulator;
    ULONGLONG nextCheckMs;
    unsigned lastSecondaryRoots;
    unsigned lastSecondaryRenderers;
};

inline WorldApi worldApi{};
inline std::array<SecondaryWorld, MAX_SESSIONS> worlds{};
inline std::array<SessionRender, MAX_SESSIONS> sessionRenders{};
inline void* sharedRendererType = nullptr;
inline void* sharedCanvasType = nullptr;
inline void* sharedDocumentType = nullptr;
inline void* sharedSceneRootsList = nullptr;
inline bool sharedRestoreRunInBackground = false;
inline bool hostCombatTilesToSync = false;
inline std::uint64_t hostSceneCullingMask = 0;
inline bool secondaryTilesParentObserved = false;
inline bool secondaryMapContainersObserved = false;
inline bool worldApiReady = false;

inline bool IsSecondaryWorldActive() {
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (worlds[s].created) return true;
    }
    return false;
}

struct EntityFactoryApi {
    void* entitiesClass;
    void* solversClass;
    void* optionsClass;
    void* wsClass;
    void* yhClass;
    void* tnClass;
    void* looksClass;
    void* gwnClass;
    void* gwmClass;
    void* evsClass;
    void* objectClass;
    void* initBusField;
    void* populationServiceField;
    void* populationBusField;
    void* entityObjectField;
    void* looksPlayerField;
    void* populationContextField;
    void* evsRegistryField;
    void* compositorRegistryField;
    void* nullRefExceptionClass;
    const void* populateMethod;
    const void* playerIdMethod;
    const void* playerLookMethod;
    const void* infosRegistryMethod;
    const void* actorsRegistryMethod;
    const void* infoByIdMethod;
    const void* actorByIdMethod;
    const void* lookMethod;
    std::array<void*, 3> populationDependencies;
    // Per-session statics for entity factories, solvers, effects and appearances.
    std::array<void*, 19> references;
    // Slot 0 holds actor converters and slot 1 holds the associated factory registry.
    std::array<void*, 2> previousConverters;
    std::array<void*, 2> tileBounds;
    void (*writeStatic)(void*, void*);
    void (*initEntities)(void*, void*, void*, const void*);
    void (*initSolvers)(void*, void*, const void*);
    void (*originalPopulate)(void*, void*, const void*);
    void* (*cachedLook)(void*, std::int64_t, const void*);
    void* (*copyLook)(void*, const void*);
    std::int64_t (*entityId)(void*, const void*);
    const void* (*virtualMethod)(void*, const void*);
    void* (*unbox)(void*);
};

struct EntityFactoryState {
    void* references;
    std::array<std::int32_t, 2> tileBounds;
};

inline EntityFactoryApi entityFactoryApi{};
inline std::array<EntityFactoryState, MAX_SESSIONS> entityFactories{};
inline std::array<void*, MAX_SESSIONS> actorConverters{};
inline bool entityFactoryApiReady = false;
inline bool populationResumeReady = false;
inline int activeEntityFactorySession = 0;
inline int activeActorConvertersSession = 0;
inline std::array<bool, MAX_SESSIONS> factoryInitialized{};
inline bool secondaryConvertersObserved = false;
inline std::array<bool, MAX_SESSIONS> populationObserved{};
inline bool hostActorCreationObserved = false;
inline bool hostActorInSecondaryObserved = false;
inline bool hostMapPressObserved = false;
inline bool secondaryMapPressObserved = false;
inline bool secondaryGroundPressObserved = false;
inline bool secondaryPressBlockedByUiObserved = false;
inline bool foreignEntityObserved = false;
inline std::array<bool, MAX_SESSIONS> populationExceptionObserved{};
inline std::array<bool, MAX_SESSIONS> resumeWithoutLookObserved{};
inline bool localLookRecovered = false;

struct IsEntityPopulationInProgress {
    void* service;
    void* entity;
    void* lookSource;
    bool lookMissing;
};
inline thread_local IsEntityPopulationInProgress* entityPopulationInProgress = nullptr;

struct PendingEntity {
    void* population;
    void* entity;
    void* looks;
    std::int64_t id;
    ULONGLONG expiration;
    int session;
};
inline std::vector<PendingEntity> pendingEntities;
inline ULONGLONG nextPopulationResumeMs = 0;
inline std::array<bool, MAX_SESSIONS> populationWaitObserved{};
inline std::array<bool, MAX_SESSIONS> populationCatchupObserved{};

inline bool evhAggroResetObserved = false;
inline bool ewmIconsResetObserved = false;

inline void* sessionTileParents = nullptr;
inline std::array<std::uint8_t, MAX_SESSIONS> sessionCameraDrag{};
inline int activeStaticMapSession = 0;

template <typename T>
bool BindUnityCall(const char* nameStr, T& func) {
    void* address = worldApi.resolveIcall(nameStr);
    static_assert(sizeof(address) == sizeof(func));
    std::memcpy(&func, &address, sizeof(func));
    return address != nullptr;
}

inline bool BindBackgroundRenderApi() {
    return worldApi.resolveIcall
        && (worldApi.background || BindUnityCall("UnityEngine.Application::get_runInBackground", worldApi.background))
        && (worldApi.setRunInBackground || BindUnityCall("UnityEngine.Application::set_runInBackground", worldApi.setRunInBackground));
}

inline bool populationResumeInProgress = false;

void MaintainSecondaryCameraActive(int s);

bool BindWorldApi(HMODULE gameModule);

bool BindEntityFactoryApi(HMODULE gameModule);
bool BindPopulationResume();

int SessionFromScene(UnityScene scene);

void** FactoryReferenceSlots(void* arrObj);
void ReleasePendingEntity(const PendingEntity& entryItem);

void ReleaseActorConverters(int s = -1);
bool PrepareActorConverters(int s);
void SwitchActorConverters(int accountSlot);
void ReleaseEntityFactories(int s = -1);
bool PrepareEntityFactory(int s);
void SwitchEntityFactory(int accountSlot);

void HandleUpdateCombatInput(void* controller, const void* original, const void* methodInfo);

void HandleGroundElementActivation(void* element, const void* original, const void* methodInfo);
void HandleBorderArrowStateMachine(void* stateMachine, const void* original, const void* methodInfo);

void HandleCombatStateMachine(void* stateMachine, SessionCall call, const void* original, const void* methodInfo);
void HandleGphSequencerStateMachine(void* stateMachine, const void* original, const void* methodInfo);
int SessionFromCellSelection(void* selection);
void HandleCellSelection(void* selection, void* cells, SessionCall call, const void* original, const void* methodInfo);

void HandlePlayerSpawnStateMachineFdn(void* stateMachine, const void* original, const void* methodInfo);

std::uintptr_t HandleSpellEffectEal(void* parameters, void* context, const void* original, const void* methodInfo);
void HandleStartHealthRegenHh(void* service, std::uint32_t sampleRate, const void* original, const void* methodInfo);
void HandleHealthRegenStateMachineHh(void* stateMachine, const void* original, const void* methodInfo);
void HandleEntityStateMachine(void* stateMachine, SessionCall call, const void* original, const void* methodInfo);

void HandleResetEvhEntities(void* service, const void* original, const void* methodInfo);
void HandleResetEwmIcons(void* service, const void* original, const void* methodInfo);
std::uintptr_t HandleCreateEntityIconContainer(void* parent, const void* original, const void* methodInfo);

void SyncUrpCameraData(void* cameraSrc, void* cameraDst, int s);
void IsolateHostCameraVolume(void* hostCamera);
void ReplaySessionShaderGlobals(void* camera, int s);

void HandleStartEntityIcons(void* service, const void* original, const void* methodInfo);
std::uintptr_t HandleCreateEntityIcon(void* parent, void* fsm, void* fnx, const void* original, const void* methodInfo);

void HandleInitExuTextService(void* stateMachine, const void* original, const void* methodInfo);
void HandlePostProcessUpdate(void* parameters, const void* original, const void* methodInfo);
void HandleGuardTuGlobalTextures(void* dict, void* tu, const void* original, const void* methodInfo);
std::uintptr_t HandleAcquireExuFloatingText(void* service, const void* original, const void* methodInfo);
void HandleAddStyledTextComponent(void* element, const void* original, const void* methodInfo);

void ReleaseSecondaryFrustum(int s);
void UpdateFrustum(int s);

bool IsSceneAvailable(UnityScene scene);
bool MaintainCameraScene(SessionRender& render, void* camera);
void ReleaseSceneCamera(SessionRender& render, int s);

bool ExtractSceneCullingOffsets(std::uint32_t& cameraSceneOffset, std::uint32_t& sceneHandleOffset,
                                std::uint32_t& sceneMaskOffset);
bool IsolateSecondarySceneMask(int s, void* hostCamera, void* secondaryCamera, UnityScene hostScene, UnityScene secondaryScene);
bool VerifyDisjointObjectMasks(int s, void* hostCamera, void* secondarySceneObject);

bool OpenSecondaryWorld(int s, void* hostCamera);
void CloseSecondaryWorld(int s);
void ApplyLayerToHierarchy(void* rootNode, int layer,
                         unsigned* rendererCount = nullptr, unsigned* fixedCount = nullptr,
                         bool includeInactive = true);
bool ReadSceneRoots(UnityScene scene, void**& objList, std::uint32_t& itemCount);
unsigned RepairHostHierarchyLayers(void* rootNode);
void SyncSecondaryEntityLayers(int targetSession = UNKNOWN_SESSION);
void SyncSceneLayers(int firstReadyScene = UNKNOWN_SESSION);
void MaintainCameraMask(void* camera, int s);
void HandleCameraRender(void* context, void* camera, bool last, const void* original, const void* methodInfo);

void UpdateSecondaryWorld(int s);

std::uintptr_t HandleActorConverters(void* argument, std::uintptr_t next, void* progress,
                                          SessionCall call, const void* original, const void* methodInfo);

std::uintptr_t HandleWorldCall(void* argument, std::uintptr_t next, void* owner, SessionCall call,
                         const void* original, const void* methodInfo, void* third);

void AttachSessionEntityRoots(int s);
void* EntityGameObject(void* entity);
void* GuardSessionEntity(void* entity, void* service);
void AttachEntityToSession(void* entity, void* service);
std::uintptr_t HandleWithEntityFactory(void* entity, std::uintptr_t paramVal, SessionCall call,
                                       const void* original, const void* methodInfo);
void RecycleEntityWithFactory(void* entity, const void* original, const void* methodInfo);
bool InitializeFactoryFromPopulation(int s, void* service);
void* MatchingPlayerLook(void* source, std::int64_t id);
void* ResolveLookWithCache(void* source, void* entity, const void* original, const void* methodInfo);
void DeferPopulation(void* population, void* entity, void* looks, int s);
bool PopulateMapEntity(void* receiver, void* service, void* entity, int s, const void* original, const void* methodInfo);
bool HandleEntityRendering(void* receiver, void* entity, SessionCall call, const void* original, const void* methodInfo);

bool GuardPendingPopulation(const PendingEntity& entryItem, ULONGLONG nowTick, unsigned& budget);
void FlushPendingPopulation();
void* BuildWithFactory(void* service, std::uintptr_t entryItem, void* variant, void* valList,
                            SessionCall call, const void* original, const void* methodInfo);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
