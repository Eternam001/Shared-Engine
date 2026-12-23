#pragma once

#include "runtime/runtime_state.h"
#include "runtime/retention.h"
#include "engine_types.h"
#include "session_abi.h"
#include "session_slots.h"
#include "urp_camera_fields.h"
#include <array>
#include <vector>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

struct MapServiceApi {
    void* clsPtr;
    void* busField;
};

struct MapZoneRender {
    void* clsPtr;
    void* mapField;
};

struct TuValueField {
    void* fieldPtr;
    std::size_t offset;
    std::size_t byteSize;
};

struct MapApi {
    MapServiceApi camera;
    MapServiceApi loading;
    MapServiceApi cells;
    MapServiceApi iterCursor;
    MapServiceApi interaction;
    MapServiceApi worldMask;
    MapServiceApi frustum;
    void* eowCameraServiceClass;
    void* eowCameraField;
    void* staticTilesParentField;
    void* tjCameraDragClass;
    void* staticCameraDragField;
    std::array<void*, 4> frustumShapeFields;
    void* frustumArrowField;
    void* frustumColliderField;
    void* combatPreviewClass;
    void* combatPreviewBusField;
    void* networkPlacementClass;
    void* placementServiceField;
    void* placementServiceClass;
    void* placementBusField;
    void* combatTurnClass;
    void* combatTurnBusField;
    void* combatResumeClass;
    void* combatResumeBusField;
    void* delegateClass;
    void* delegateTargetField;
    void* cellSelectionClass;
    void* selectionRenderField;
    void* dragAndDropClass;
    void* dragAndDropBusField;
    void* contextMenuClass;
    void* contextMenuCellsField;
    void* fhwUiMapClass;
    void* fhwUiMapElementField;
    void* fhwUiMapDragElementField;
    void* epaTransitionClass;
    void* epaTransitionCameraField;
    void* epaTransitionObjectField;
    void* eybTitleClass;
    void* eybTitleBusField;
    void* ueRenderedTuField;
    void* ueRenderedTtField;
    void* tuStagingTtField;
    void* tuMapIdField;
    void* ttMapIdField;
    void* tuClass;
    void* tuWindDictField;
    void* tuWavesDictField;
    void* tuNoiseTexField;
    void* tuPostProcessField;
    void* tuRefractionField;
    std::vector<TuValueField> tuValueFields;
    void* tuTexDictClass;
    void* tuTexDictCountField;
    const void* tuTexDictCtor;
    const void* applyUeGlobalsMethod;
    void* ueStagingField;
    void* eozStagingClass;
    void* eozStagingManagerField;
    void* stagingFreqManagerField;
    void* freqSyncOffsetField;
    void* syncTimeShaderIdField;
    void (*shaderSetGlobalFloat)(int, float, const void*);
    void* ttTexturesField;
    void* texListItemsField;
    void* texListSizeField;
    std::array<void*, 4> tuTextureFields;
    void* urpCameraDataClass;
    void* urpCameraDataType;
    UrpCameraFields urp;
    void* ewmEntityIconsClass;
    void* ewmIconsBusField;
    void* ewmIconsObjectField;
    void* ewmIconsPoolField;
    void* ewkPoolObjectField;
    void* exuTextsClass;
    void* exuTextsParentField;
    void* animator2DClass;
    void* animator2DType;
    void* animDefinitionField;
    void* animSkinField;
    void* animSkinsListField;
    void* skinsListItemsField;
    void* skinsListSizeField;
    void* uuClass;
    void* uuDglbField;
    void (*uuReleaseMap)(int, void*, const void*);
    void* dglbEntriesField;
    void* dglbCountField;
    void* uuMapEntriesField;
    void* uuMapCountField;
    void* uuMapFreeCountField;
    std::int32_t dglbEntryStride;
    std::size_t dglbHashOffset;
    std::size_t dglbKeyOffset;
    std::size_t dglbValueOffset;
    std::int32_t uuMapEntryStride;
    std::size_t uuMapHashOffset;
    std::size_t uuMapKeyOffset;
    void* mhyClass;
    void* mhyFhodField;
    void* mhyFhnyField;
    void* mhyFhodCountField;
    void* mhyFhodFreeCountField;
    void* mhyFhnyCountField;
    void* mhyFhnyFreeCountField;
    // Optional handles for periodic managed heap diagnostics.
    void* addrInstanceField;
    void* addrRes2HandleField;
    void* addrRes2HandleEntriesField;
    void* addrRes2HandleCountField;
    void* addrRes2HandleFreeField;
    std::int32_t res2HandleEntryStride;
    std::size_t res2HandleHashOffset;
    std::size_t res2HandleKeyOffset;
    std::size_t res2HandleValueOffset;
    std::int32_t res2HandleValueSize;
    std::size_t spriteOperationOffset;
    std::size_t spriteVersionOffset;
    const void* addrReleaseHandleMethod;
    void* addrSceneInstField;
    void* addrSceneInstCountField;
    void* addrRmField;
    void* rmOpCacheField;
    void* rmOpCacheCountField;
    void* rmOpCacheFreeField;
    void* rmInstOpsField;
    void* rmInstOpsCountField;
    void* rmDefCbField;
    void* rmDefCbSizeField;
    std::array<MapZoneRender, 6> zoneRenders;
    const void* getTransformPosition;
    const void* setTransformPosition;
    const void* getTransformRotation;
    const void* setTransformRotation;
    void (*copyCameraFrom)(void*, void*, const void*);
    void (*eventsMask)(void*, int, const void*);
    float (*getOrthoSize)(void*, const void*);
    void (*setOrthoSize)(void*, float, const void*);
    Vec3 (*screenToWorld)(void*, Vec3, const void*);
    Vec3 (*worldToLocal)(void*, Vec3, const void*);
    bool (*isBehaviourEnabled)(void*, const void*);
    bool (*isObjectActiveInHierarchy)(void*, const void*);
    void (*frustumOnMouseEnter)(void*, const void*);
    void (*frustumOnMouseOver)(void*, const void*);
    void (*frustumOnMouseExit)(void*, const void*);
    void (*frustumOnMouseDown)(void*, const void*);
    void (*frustumOnMouseUpAsButton)(void*, const void*);
};

struct UnityMapRaycast {
    Vec3 origin;
    Vec3 direction;
};
static_assert(sizeof(UnityMapRaycast) == 24);

inline MapApi mapApi{};
inline bool mapApiReady = false;
inline std::array<void*, MAX_SESSIONS> secondaryEowServices{};
inline std::array<bool, MAX_SESSIONS> unifiedEowCamera{};
inline std::array<void*, MAX_SESSIONS> secondaryFbeServices{};
inline std::array<void*, MAX_SESSIONS> secondaryGphServices{};
inline std::array<void*, MAX_SESSIONS> secondaryExuServices{};
inline std::array<void*, MAX_SESSIONS> hhHealthRegenSessions{};
inline std::array<void*, MAX_SESSIONS> tuGlobalsSnapshot{};
inline std::array<std::uint8_t, MAX_SESSIONS> tuRefractionFlag{};
inline int lastShaderGlobalsSession = -1;
inline bool replayingShaderGlobals = false;
inline bool secondaryFloatingTextsObserved = false;
inline bool isolatedShaderGlobalsObserved = false;
inline bool hostCameraVolumeIsolated = false;
inline std::array<void*, MAX_SESSIONS> hoveredFrustumElements{};
inline std::array<void*, MAX_SESSIONS> pressedFrustumElements{};
inline std::array<bool, MAX_SESSIONS> prevFrustumLeftButton{};
inline bool secondaryFrustumHoverObserved = false;
inline bool secondaryFrustumClickObserved = false;
inline bool secondaryCombatPreviewObserved = false;
inline bool secondaryMainThreadPreviewObserved = false;
inline bool secondaryQuantityPopupObserved = false;
inline bool secondaryCombatPlacementObserved = false;
inline bool secondaryCombatPathObserved = false;
inline bool secondaryCombatDelayObserved = false;
inline bool secondaryGphSequencerObserved = false;
inline bool secondaryCellSelectionObserved = false;
inline bool secondaryDragObjectObserved = false;
inline bool secondaryUiMapDragObserved = false;
inline bool secondaryContextMenuObserved = false;
inline bool secondaryEpaTransitionObserved = false;
inline bool secondaryCharacterHealthObserved = false;
inline bool secondaryPanelBlurIgnoredObserved = false;
inline bool secondaryWindowHwndObserved = false;
inline bool deferredUuBundlePurgeObserved = false;
inline bool selectiveUuPurgeObserved = false;
inline bool protectedUuMapPurgeObserved = false;
inline bool secondaryHealthRegenObserved = false;
inline bool secondaryEntitiesMachineObserved = false;
inline bool secondaryOptionsTabObserved = false;
struct DeferredAnimatedAsset {
    void* handle;
    const void* original;
    const void* methodInfo;
    int accountSlot;
    RetentionStamp retention{};
};
struct DeferredUuMap {
    int bundle;
    std::int64_t mapId;
    void* keyHandle;
    ULONGLONG deferredSinceMs;
    RetentionStamp retention{};
};
struct DeferredMapTexture {
    void* handle;
    const void* original;
    const void* methodInfo;
    bool allowAssets;
    std::int64_t mapId;
    RetentionStamp retention{};
};
inline bool protectedAnimatedAssetObserved = false;
inline bool mhyReleaseGuardActive = false;
inline std::vector<void*> liveAnimatedAssets;
inline int animatedAssetsCacheFrame = -1;
inline int animatedAssetsPurgeFrame = -1;
inline std::vector<DeferredAnimatedAsset> deferredAnimatedAssets;
inline std::vector<DeferredUuMap> deferredUuMaps;
inline std::vector<DeferredMapTexture> deferredMapTextures;
inline std::uint32_t totalDeferredMhyReleased = 0;
inline std::uint32_t totalExcessMhyReleased = 0;
inline std::uint32_t totalDeferredUuReleased = 0;
inline std::uint32_t totalPreloadD0UuReleased = 0;
inline std::uint32_t totalDeferredTexReleased = 0;
inline bool deferredMhyPurgeObserved = false;
inline bool deferredUuPurgeObserved = false;
inline bool preloadUuPurgeObserved = false;
inline bool deferredTexPurgeObserved = false;
inline ULONGLONG nextCloseAssetCleanupMs = 0;
inline ULONGLONG nextPeriodicAssetCleanupMs = 0;
inline ULONGLONG nextCloseMemoryTrimMs = 0;
inline thread_local int uePreloadingSession = UNKNOWN_SESSION;
inline bool secondaryUrpCameraCopied = false;
inline bool secondarySlotRefreshObserved = false;
inline bool secondaryEntityIconsObserved = false;
inline bool protectedMapTexObserved = false;

bool BindMapApi(HMODULE gameModule);
int SessionFromMapService(const MapServiceApi& service, void* owner);

void ReleaseStaticMapState();
bool PrepareStaticMapState(int s);
void SwitchStaticMapState(int accountSlot);

void HandleMapLoadingFpsErf(int rate, const void* original, const void* methodInfo);

void HandleEpaMapTransition(void* service, std::uintptr_t arg, SessionCall call, const void* original, const void* methodInfo);

void HandleUuReleaseBundle(int bundle, const void* original, const void* methodInfo);
void HandleUuReleaseMap(int bundle, void* mapIdString, const void* original, const void* methodInfo);
void PurgePendingDeferredUuMaps();
void PurgeAssetsAfterSessionClose();
void ScheduleCloseAssetCleanup(ULONGLONG delayMs = 1500ULL);
bool PurgeUnusedAssetsIfDue(ULONGLONG nowMs = 0);
bool PurgeUnusedAssetsPeriodicallyIfDue(ULONGLONG nowMs = 0);
bool TrimMemoryAfterCloseIfDue(ULONGLONG nowMs = 0);
std::uintptr_t HandleMhyCleanup(bool definitions, const void* original, const void* methodInfo);
void HandleMhyReleaseLiveAsset(void* asset, const void* original, const void* methodInfo);
void ReleaseDeferredAssetCaches(bool fullShutdown = false);
bool ParseIl2CppMapId(void* str, std::int64_t& outMapId);
void FormatAssetMemoryDiagnostic(char* buffer, std::size_t byteSize);
void FormatManagedHeapDiagnostic(char* buffer, std::size_t byteSize,
                                 char* spriteBuffer = nullptr, std::size_t spriteBytes = 0);
void FormatUiMemoryDiagnostic(char* buffer, std::size_t byteSize);

void HandleDestroyUeMapTexture(void* objPtr, bool allowAssets, const void* original, const void* methodInfo);

void TrackMapRender(void* loaderObj, int s);
bool IsolateMapRoot(int s, void* objPtr);
void AttachMapRoot(int s, void* objPtr);
bool HasSecondaryMapRender(int s);

bool SessionMapFocus(int s);
bool IsSecondaryMapVisible(int s);
void CancelMapPresses(int s);

void RouteMapInput(int s, void* panelObj, Vec2 panelPosition, const WindowEvent& entryItem);
bool SessionMapPosition(int s, Vec3& position);

void HandleMapUpdate(void* controller, const void* original, const void* methodInfo);

void HandleMapBackgroundMode(void* receiver, const void* original, const void* methodInfo);
void HandleMapStateMachine(void* stateMachine, SessionCall call, const void* original, const void* methodInfo);

UnityRect SessionRenderZone(int s);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
