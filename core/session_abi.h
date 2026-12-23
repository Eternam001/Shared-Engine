#pragma once

#include "runtime/runtime_state.h"

namespace shared_engine {

// Shared layout read by the options and UI bridges.
struct SecondaryOptions {
    void* volatile bus;
    std::uint8_t loaded[3];
    void* volatile layout;
    void* volatile viewsParent;
};
static_assert(offsetof(SecondaryOptions, loaded) == 8 && offsetof(SecondaryOptions, layout) == 16
              && offsetof(SecondaryOptions, viewsParent) == 24 && sizeof(SecondaryOptions) == 32);

#ifdef DOFUS_SHARED_ENGINE

// Ordinals must match the opcodes in scripts/patch_profiles.py.
enum class SessionCall : unsigned {
    Connect, Exists, IsOpen, Token, Setting, Identity, Language, Update,
    ChangeLanguage, Disconnect, LoadingScreen, LoadingRoot,
    ChatToken, BuildChat, ChatProvider, CreateLoadingScreen, CompositionFailed,
    InitializeLocalization, LoadDefinitions, StartDefinitionsLoad,
    MapServiceCamera, MapLoadingCamera, MapPress, MapRaycast,
    MapRenderOwner, CreateMapRoot, MapRightPress,
    AccountId, AccountGameConnect, AccountChatConnect, AccountChatId,
    CreatePublicConfig, SendPublicConfig, ReadPublicConfig,
    OpenLinkFromSource, ValidateLinkParameters, CompositorInitFailed,
    LayersRoot, ThemeDocument, ScreenDocument, TooltipsDocument, ViewRootLayer,
    ActivateView, DrawOffscreenPanel, PrefabParameters, CreatePrefabInstance, PrefabPositionParameters,
    NativePanelRaycast, LoadOptionContainers, CheckOptionLoaded,
    InitializeEntityRendering, PopulateMap, PrepareMapInteraction, AddMapEntity, RecycleEntity,
    ExistingMapEntity, EntityPopulationException, KeepMap, MapRelease, PlayerShortcuts, PlayerInputRoot,
    BuildEntity, BuildEntityLook, LoadView, ResolveEntityLook, ValidateInventory,
    ReadGridMouse, ReadCursorMouse,
    CompositorCycle, InitializeVisualSession, LocalEvent, TypedLocalEvent,
    SessionCamera, SessionUiObject, SessionFocus, SessionScreenRect,
    SessionScreenWidth, SessionScreenHeight, RenderCameraStack,
    SessionActiveScene, MapTilesParent, SessionWorldMask, SessionMapFrustum,
    CreateEowCameraService, EowPrefabCamera,
    MapRightRelease, EntityVisibility, EntityMove, NetworkEvent,
    UpdateMap, InitializeActorConverters, CreateTypedActorInfo, ConvertMapActor,
    RegisterConverterRegistry, CompositorAppFocus, MapBackgroundMode,
    CaptureMouseDispatch, PanelMouseDispatch,
    StaticUiDocument, StaticUiRoot,
    MapStateMachineEpf18, MapStateMachineEpf10, MapStateMachineUe18, MapStateMachineUe28,
    UpdateCombatInput, AudioAppFocus, DontDestroyPoolContainer, UnityExceptionProbe,
    LegacyMousePosition, ActivateGroundElement, BorderArrowStateMachine,
    QuantityPopupPositionStateMachine, CombatPreviewStateMachine, CombatPreviewMainThread,
    QuantityPopupFocusStateMachine, NetworkStateMachineGzk10, NetworkStateMachineGzk18, ProcessGzkNetworkQueue,
    CombatPlacementStateMachine, CombatPathStateMachine, CombatDelayStateMachine,
    CreateGphSequencer, GphSequencerStateMachine, CombatPreviewStateMachine18, CombatResumeStateMachine,
    UpdateCellSelection, ClearCellSelection,
    DragAndDropRoot, ContextMenuRoot, UiMapDragStateMachine,
    ContextMenuFocusStateMachine, CharacterHealthStateMachine,
    MapTransitionEpa1, MapTransitionEpa2, PanelBlur,
    SessionWindowHwnd, WindowTitleEyb, WindowIconStateMachineEyb,
    UuReleaseBundle, UuReleaseMap,
    MhyCleanDefinitions, MhyCleanSkins, MhyReleaseLiveAsset,
    RefreshUiSlot, StartEntityIcons, CreateEntityIcon, DestroyUeMapTexture,
    CreateExuTextService, InitializeExuTextService, UpdatePostProcess,
    GuardTuGlobalTextures, AcquireExuFloatingText, AddStyledTextComponent,
    ResetEobDebugConsole, TooltipLoopStateMachine,
    BuildEubHandler, BuildHttpHandler, BuildEouAccountApi,
    SharedWebRequest, ShopPageStateMachine, StorageFooterCursor,
    SaveOptionContainers, OptionsTabStateMachine10, OptionsTabStateMachine18,
    StartHealthRegenHh, HealthRegenStateMachineHh,
    EntityStateMachineEuz10, EntityStateMachineEuz20, EntityStateMachineEvh20,
    InitAudioManager, AudioInitStateMachineEzn, AudioMenuStateMachineEzn,
    ApplyAudioVolumesEzn, PlayAudioMusicEzn, AudioMapSoundsEzn,
    AudioPositionalSoundsEzn, SoundEventStateMachineEzn, PlaySoundEventBbsz,
    EntityStateMachineEvh10, EntityStateMachineEvh28, ResetEvhEntities,
    ResetEwmIcons, CreateEntityIconContainer,
    CreatureModeStateMachineExt, CombatCacheStateMachineFxw10, CombatCacheStateMachineFxw18,
    PrepareTooltipManipulator, CombatTooltipStateMachineFyu,
    WriteJsonOption, BannerTooltipTimer, AudioInitStateMachineEzn10,
    AudioAppPause, AudioAutoMuteInactive, AudioGlobalVolumeEzn,
    AudioMasterEyo, AnimatedSoundStateMachineEzn,
    PlayerSpawnStateMachineFdn, SharedVideoUrl, OptionsGameShutdown,
    InitOptionsTab, SpellEffectEal, PlayAudioAmbienceEzn,
    PlayMusicInnerEzn, PlayAmbInnerEzn, ReleaseMusicInstanceAudio,
    SaveOptionContainerJson,
    GuardDofusCursor0, GuardDofusCursor1, GuardDofusCursor2,
    MapLoadingFpsErf, FileCheckFileExists,
    ReloginTokenWaitStateMachine, AuthScreenCtorBdc,
    AddUiMapElement, RefreshUiMapMarkers,
    IgnoreLruCacheReorder, NotifyInputDeviceChange,
    ShowUiMapMinimap, ShowMinimapBanner, ColorPickerStateMachine,
    SpellListUpdateStateMachine,
    CombatCarryStepStateMachine, CreatureModeStateMachineExt18,
    CreatureZoomStateMachineExq, CombatMoveZoneStateMachine,
    ApplyAnimatedSkins, ApplySkinListStateMachine, AddAnimator2DSkin,
    CleanupDofusCursorHandler, CleanupTimelineFighterReset,
    CleanupBuffSpellsClear, EntityStateUpdateStateMachine
};

std::uintptr_t OriginalCall(SessionCall call, void* argument, std::uintptr_t next,
                             const void* original, const void* methodInfo);
std::uintptr_t ScopedCallFn(void* argument, std::uintptr_t next, void* owner, SessionCall call,
                                const void* original, const void* methodInfo, void* progress = nullptr);

void SafeStart(HMODULE game, SecondaryOptions* options);
void SafeTick(void* compositor);
std::uintptr_t SafeScopedCall(
    void* argument, std::uintptr_t next, void* owner, unsigned call,
    const void* original, const void* methodInfo, void* progress);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
