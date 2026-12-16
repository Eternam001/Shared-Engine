#include "options_state.h"
#include "audio/audio_fmod.h"
#include "presentation/frame_rate_policy.h"
#include "presentation/view_state.h"
#include "presentation/win32_view.h"
#include "sessions/session_state.h"
#include "sessions/ui_state.h"
#include "world/world_state.h"
#include <algorithm>
#include <cstring>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

void TrackSecondaryOptionContainer(SecondaryOptionContainer& tracked, void* container) {
    if ((!tracked.reference && !container) || (container && tracked.reference && viewApi.target(tracked.reference) == container)) return;
    if (tracked.reference) viewApi.release(tracked.reference);
    for (const auto& option : tracked.options) viewApi.release(option.reference);
    tracked.options.clear();
    tracked.reference = container ? viewApi.keepWeak(container, false) : nullptr;
    if (!tracked.reference) return;

    // OptionJson has no bus. Its container identifies the owning session during async reads.
    constexpr int staticField = 0x10;
    void* iterCursor = nullptr;
    void* clsPtr = api.objectGetClass(container);
    while (void* fieldPtr = optionsStateApi.nextField(clsPtr, &iterCursor)) {
        if (optionsStateApi.fieldFlags(fieldPtr) & staticField) continue;
        void* type = viewApi.classFromType(optionsStateApi.getFieldType(fieldPtr));
        while (type && std::strcmp(api.classGetName(type), "OptionJson`1") != 0) type = api.classGetParent(type);
        if (!type) continue;
        // Instance offsets are available only on closed generic types.
        void* scope = api.classGetFieldFromName(type, "<dataStoreBinding>k__BackingField");
        if (!scope || optionsStateApi.fieldOffset(scope) != OPTION_SCOPE_OFFSET) continue;
        void* option = nullptr;
        api.fieldGetValue(container, fieldPtr, &option);
        if (!option) continue;
        tracked.options.push_back({reinterpret_cast<std::uintptr_t>(option), nullptr});
        tracked.options.back().reference = viewApi.keepWeak(option, false);
        if (!tracked.options.back().reference) tracked.options.pop_back();
    }
    std::sort(tracked.options.begin(), tracked.options.end(),
              [](const OptionReference& a, const OptionReference& b) { return a.address < b.address; });
}


void TrackSessionOptions(void* cache) {
    if (!optionsStateApiReady || !cache || !secondaryOptions || GetCurrentThreadId() != mainThread
        || api.objectGetClass(cache) != optionsStateApi.cache) return;
    void* bus = nullptr;
    api.fieldGetValue(cache, optionsStateApi.bus, &bus);
    if (!bus) return;
    int s = 0;
    for (int k = 1; k < MAX_SESSIONS; ++k) {
        if (bus == InterlockedCompareExchangePointer(&secondaryOptions[k - 1].bus, nullptr, nullptr)) {
            s = k;
            break;
        }
    }
    if (!s) return;
    if (!sessionOptionsCache[s] || viewApi.target(sessionOptionsCache[s]) != cache) {
        if (sessionOptionsCache[s]) viewApi.release(sessionOptionsCache[s]);
        sessionOptionsCache[s] = viewApi.keepWeak(cache, false);
    }
    for (size_t i = 0; i < sessionOptionContainers[s].size(); ++i) {
        void* container = nullptr;
        api.fieldGetValue(cache, optionsStateApi.containers[i], &container);
        TrackSecondaryOptionContainer(sessionOptionContainers[s][i], container);
    }
}


int SessionFromOptionContainer(void* container) {
    if (!optionsStateApiReady || !container || GetCurrentThreadId() != mainThread) return 0;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        for (const auto& tracked : sessionOptionContainers[s]) {
            if (tracked.reference && viewApi.target(tracked.reference) == container) return s;
        }
    }
    return 0;
}


void SaveClosedSessionOptions(int s) {
    if (GetCurrentThreadId() != mainThread || !IsSecondarySession(s)) return;
    void* refCache = sessionOptionsCache[s];
    sessionOptionsCache[s] = nullptr;
    void* cache = refCache ? viewApi.target(refCache) : nullptr;
    if (refCache) viewApi.release(refCache);
    if (!cache || !optionsStateApiReady || !optionsStateApi.saveAllMethod || !pointerApiReady) return;
    if (api.objectGetClass(cache) != optionsStateApi.cache) return;
    const auto prevVal = EnterVisualContext(s);
    void* exc = nullptr;
    __try {
        std::uint8_t createBackup = 0;
        void* args[]{&createBackup};
        pointerApi.invoke(optionsStateApi.saveAllMethod, cache, args, &exc);
        static bool loggedClose = false;
        if (!exc && !loggedClose) {
            loggedClose = true;
            LogVerbose("options=close_save_isolated");
        }
    } __finally {
        LeaveVisualContext(prevVal);
    }
}


int SessionFromOption(void* option) {
    if (!optionsStateApiReady || !option || GetCurrentThreadId() != mainThread) return 0;
    const auto address = reinterpret_cast<std::uintptr_t>(option);
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        for (const auto& container : sessionOptionContainers[s]) {
            const auto endPos = container.options.end();
            const auto foundObj = std::lower_bound(container.options.begin(), endPos, address,
                [](const OptionReference& entryItem, std::uintptr_t fieldVal) { return entryItem.address < fieldVal; });
            if (foundObj != endPos && foundObj->address == address && viewApi.target(foundObj->reference) == option) return s;
        }
    }
    return 0;
}

void SyncOptionMirrors(int destTarget) {
    if (!optionsStateApiReady || !uiApiReady || !secondaryOptions || !IsValidSession(destTarget)) return;
    if (!optionMirrorsSynced) {
        for (size_t i = 0; i < 3; ++i) {
            pointerApi.readStatic(optionsStateApi.mirrorFields[i], &hostOptionMirrors[i]);
        }
        lastWrittenOptionMirrors = hostOptionMirrors;
        activeOptionMirrors = 0;
        optionMirrorsSynced = true;
    }
    if (activeOptionMirrors == 0 && destTarget != 0) {
        for (size_t i = 0; i < 3; ++i) {
            pointerApi.readStatic(optionsStateApi.mirrorFields[i], &hostOptionMirrors[i]);
            lastWrittenOptionMirrors[i] = hostOptionMirrors[i];
        }
    }
    const std::uint8_t* source = destTarget == 0
        ? hostOptionMirrors.data()
        : secondaryOptions[destTarget - 1].loaded;
    for (size_t i = 0; i < 3; ++i) {
        std::uint8_t fieldVal = source[i] != 0 ? 1 : 0;
        if (lastWrittenOptionMirrors[i] != fieldVal) {
            uiApi.writeStatic(optionsStateApi.mirrorFields[i], &fieldVal);
            lastWrittenOptionMirrors[i] = fieldVal;
        }
    }
    activeOptionMirrors = destTarget;
}

void ResetSessionOptions(int s) {
    if (!IsSecondarySession(s) || !secondaryOptions) return;
    std::memset(secondaryOptions[s - 1].loaded, 0, sizeof(secondaryOptions[s - 1].loaded));
    if (activeOptionMirrors == s) {
        SyncOptionMirrors(0);
    }
}


namespace {

bool machineOptionSyncInProgress = false;
bool secondaryOptionsSaveObserved = false;

unsigned PropagateSharedOption(int sessionSrc, void* contSrc, const SharedOptionField& opt,
                                  bool optionDirectlyModified) {
    void* optSrc = nullptr;
    api.fieldGetValue(contSrc, opt.containerField, &optSrc);
    if (!optSrc) return 0;

    std::uint8_t boolSrc = 0;
    std::int32_t intSrc = 0;
    std::uint8_t sliderMuteSrc = 0;
    std::int32_t sliderValSrc = 0;
    int actualFps = 0;
    bool rememberedFps = false;
    if (opt.type == SharedOptionKind::Boolean) {
        api.fieldGetValue(optSrc, opt.valueField, &boolSrc);
        boolSrc = boolSrc ? 1u : 0u;
    } else if (opt.type == SharedOptionKind::Integer) {
        api.fieldGetValue(optSrc, opt.valueField, &intSrc);
        if (opt.isFps) {
            const bool unfocused = IsUnfocusedFrameRateCapActive();
            const bool sourceFocus = ForegroundWindowSession() == sessionSrc;
            actualFps = viewApi.targetFrameRate ? viewApi.targetFrameRate(nullptr) : intSrc;
            if (actualFps == 0 || actualFps == 8) actualFps = intSrc;
            rememberedFps = ShouldRecordFpsOption(
                actualFps, optionDirectlyModified, unfocused, sourceFocus);
            if (rememberedFps) {
                views[sessionSrc].activeFrameRate = actualFps;
                views[sessionSrc].activeFrameRateKnown = true;
                unityActiveFrameRate = actualFps;
                unityActiveFrameRateKnown = true;
            }
        }
    } else if (opt.type == SharedOptionKind::Slider) {
        void* svSrc = nullptr;
        api.fieldGetValue(optSrc, opt.valueField, &svSrc);
        if (!svSrc) return 0;
        api.fieldGetValue(svSrc, optionsStateApi.sliderMuteField, &sliderMuteSrc);
        api.fieldGetValue(svSrc, optionsStateApi.sliderValueField, &sliderValSrc);
        sliderMuteSrc = sliderMuteSrc ? 1u : 0u;
    }

    unsigned appliedCount = 0;
    for (int dst = 1; dst < MAX_SESSIONS; ++dst) {
        if (dst == sessionSrc || !worlds[dst].created || !views[dst].hasFrame) continue;
        void* refContDst = sessionOptionContainers[dst][0].reference;
        void* contDst = refContDst ? viewApi.target(refContDst) : nullptr;
        if (!contDst || contDst == contSrc) continue;

        void* optDst = nullptr;
        api.fieldGetValue(contDst, opt.containerField, &optDst);
        if (!optDst || optDst == optSrc) continue;

        bool different = false;
        if (opt.type == SharedOptionKind::Boolean) {
            std::uint8_t boolDst = 0;
            api.fieldGetValue(optDst, opt.valueField, &boolDst);
            different = boolSrc != (boolDst ? 1u : 0u);
        } else if (opt.type == SharedOptionKind::Integer) {
            std::int32_t intDst = 0;
            api.fieldGetValue(optDst, opt.valueField, &intDst);
            different = intSrc != intDst;
        } else if (opt.type == SharedOptionKind::Slider) {
            void* svDst = nullptr;
            api.fieldGetValue(optDst, opt.valueField, &svDst);
            if (!svDst) {
                different = true;
            } else {
                std::uint8_t sliderMuteDst = 0;
                std::int32_t sliderValDst = 0;
                api.fieldGetValue(svDst, optionsStateApi.sliderMuteField, &sliderMuteDst);
                api.fieldGetValue(svDst, optionsStateApi.sliderValueField, &sliderValDst);
                different = (sliderMuteSrc != (sliderMuteDst ? 1u : 0u)) || (sliderValSrc != sliderValDst);
            }
        }
        if (!different) continue;

        // Keep notifyChange so open option panels receive OptionData<T>.OnChanged.
        // enCoursSyncOptionsMachine prevents recursive updates.
        const auto prevVal = EnterVisualContext(dst, SwitchOrigin::Other);
        void* exception = nullptr;
        __try {
            if (opt.type == SharedOptionKind::Boolean) {
                void* args[]{&boolSrc};
                pointerApi.invoke(opt.setMethod, optDst, args, &exception);
            } else if (opt.type == SharedOptionKind::Integer) {
                void* args[]{&intSrc};
                pointerApi.invoke(opt.setMethod, optDst, args, &exception);
                if (!exception && opt.isFps && rememberedFps) {
                    views[dst].activeFrameRate = actualFps;
                    views[dst].activeFrameRateKnown = true;
                }
            } else if (opt.type == SharedOptionKind::Slider) {
                void* newSliderVal = pointerApi.allocObject(optionsStateApi.sliderValueClass);
                if (newSliderVal) {
                    std::memcpy(static_cast<char*>(newSliderVal) + optionsStateApi.sliderMuteOffset,
                                &sliderMuteSrc, sizeof(sliderMuteSrc));
                    std::memcpy(static_cast<char*>(newSliderVal) + optionsStateApi.sliderValueOffset,
                                &sliderValSrc, sizeof(sliderValSrc));
                    void* args[]{newSliderVal};
                    pointerApi.invoke(opt.setMethod, optDst, args, &exception);
                }
            }
        } __finally {
            LeaveVisualContext(prevVal);
        }
        if (!exception) ++appliedCount;
    }

    if (opt.isAudio) ReapplySessionAudioVolumes(sessionSrc);
    return appliedCount;
}

void SyncMachineOptions(int sessionSrc, void* cacheSrc) {
    if (machineOptionSyncInProgress || !IsSecondarySession(sessionSrc) || !cacheSrc
        || !optionsStateApiReady || !pointerApiReady || !bootstrapApiReady
        || optionsStateApi.sharedOptions.empty()) {
        return;
    }
    void* contSrc = nullptr;
    api.fieldGetValue(cacheSrc, optionsStateApi.containers[0], &contSrc);
    if (!contSrc) return;

    ScopedBoolFlag syncGuard(machineOptionSyncInProgress);
    unsigned appliedCount = 0;
    for (const auto& opt : optionsStateApi.sharedOptions) {
        appliedCount += PropagateSharedOption(sessionSrc, contSrc, opt, false);
    }
    if (appliedCount > 0 && !sharedOptionsSyncObserved) {
        sharedOptionsSyncObserved = true;
        LogVerbose("options=machine_sync_active");
    }
}

} // namespace


void HandleWriteJsonOption(void* option, std::uintptr_t fieldVal, const void* original, const void* methodInfo) {
    // OptionJson<T>.set_property can notify listeners without calling SaveAllOptionsManager.
    // Propagate computer-wide changes here so other windows see them immediately.
    reinterpret_cast<void (*)(void*, std::uintptr_t, const void*)>(original)(option, fieldVal, methodInfo);
    if (GetCurrentThreadId() != mainThread || machineOptionSyncInProgress || !IsSecondaryWorldActive()
        || !optionsStateApiReady || !pointerApiReady || !bootstrapApiReady
        || !option || optionsStateApi.sharedOptions.empty()) {
        return;
    }
    std::uint32_t scope = 0;
    std::memcpy(&scope, static_cast<const char*>(option) + OPTION_SCOPE_OFFSET, sizeof(scope));
    if (scope != 0) return;

    const int sessionSrc = SessionFromOption(option);
    if (!IsSecondarySession(sessionSrc) || !views[sessionSrc].hasFrame) return;
    void* refContSrc = sessionOptionContainers[sessionSrc][0].reference;
    void* contSrc = refContSrc ? viewApi.target(refContSrc) : nullptr;
    if (!contSrc) return;

    for (const auto& opt : optionsStateApi.sharedOptions) {
        void* optField = nullptr;
        api.fieldGetValue(contSrc, opt.containerField, &optField);
        if (optField != option) continue;

        unsigned nb = 0;
        {
            ScopedBoolFlag syncGuard(machineOptionSyncInProgress);
            nb = PropagateSharedOption(sessionSrc, contSrc, opt, true);
        }
        if (nb > 0 && !directOptionSyncObserved) {
            directOptionSyncObserved = true;
            LogVerbose("options=machine_direct_sync_active");
        }
        break;
    }
}


std::uintptr_t HandleLoadOptionContainers(void* cache, int scope, const void* original, const void* methodInfo) {
    int session = UNKNOWN_SESSION;
    if (GetCurrentThreadId() == mainThread && optionsStateApiReady && uiApiReady && cache
        && api.objectGetClass(cache) == optionsStateApi.cache) {
        void* bus = nullptr;
        api.fieldGetValue(cache, optionsStateApi.bus, &bus);
        session = SessionFromVisualBus(bus);
    }
    TrackSessionOptions(cache);
    const auto prevVal = EnterVisualContext(session);
    std::uintptr_t result = 0;
    __try {
        result = reinterpret_cast<std::uintptr_t (*)(void*, int, const void*)>(original)(cache, scope, methodInfo);
    } __finally {
        LeaveVisualContext(prevVal);
    }
    return result;
}


void HandleSaveOptionContainerJson(void* container, const void* original, const void* methodInfo) {
    // Direct saves can run outside the view context. The neutral host's unloaded flags
    // would silently skip account and character settings.
    int session = UNKNOWN_SESSION;
    if (GetCurrentThreadId() == mainThread && optionsStateApiReady && container) {
        session = SessionFromOptionContainer(container);
    }
    if (GetCurrentThreadId() == mainThread && IsNeutralUnityHost() && session == 0) {
        return;
    }
    const auto prevVal = EnterVisualContext(session);
    __try {
        if (IsSecondarySession(session) && !secondaryContainerSaveObserved) {
            secondaryContainerSaveObserved = true;
            LogVerbose("options=container_save_isolated");
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(container, methodInfo);
    } __finally {
        LeaveVisualContext(prevVal);
    }
}


void HandleSaveOptionContainers(void* cache, bool createBackup, const void* original, const void* methodInfo) {
    // SaveOptions resumes after UniTask.WaitForSeconds without the owning session's load flags.
    int session = UNKNOWN_SESSION;
    if (GetCurrentThreadId() == mainThread && optionsStateApiReady && uiApiReady && cache
        && api.objectGetClass(cache) == optionsStateApi.cache) {
        void* bus = nullptr;
        api.fieldGetValue(cache, optionsStateApi.bus, &bus);
        session = SessionFromVisualBus(bus);
    }
    // The neutral host still holds startup defaults. Saving them would overwrite account changes.
    if (GetCurrentThreadId() == mainThread && IsNeutralUnityHost() && session == 0) {
        static bool ignoreNeutralHost = false;
        if (!ignoreNeutralHost) {
            ignoreNeutralHost = true;
            LogVerbose("options=neutral_host_save_skipped");
        }
        return;
    }
    TrackSessionOptions(cache);
    const auto prevVal = EnterVisualContext(session);
    __try {
        if (IsSecondarySession(session) && !secondaryOptionsSaveObserved) {
            secondaryOptionsSaveObserved = true;
            LogVerbose("options=save_isolated");
        }
        reinterpret_cast<void (*)(void*, bool, const void*)>(original)(cache, createBackup, methodInfo);
    } __finally {
        LeaveVisualContext(prevVal);
    }
    if (GetCurrentThreadId() == mainThread && IsSecondarySession(session)) {
        SyncMachineOptions(session, cache);
    }
}


void HandleOptionsGameShutdown(void* cache, const void* original, const void* methodInfo) {
    // OnGameStopped also writes DofusOptionsContainer. Only account sessions have current settings.
    int session = UNKNOWN_SESSION;
    if (GetCurrentThreadId() == mainThread && optionsStateApiReady && uiApiReady && cache
        && api.objectGetClass(cache) == optionsStateApi.cache) {
        void* bus = nullptr;
        api.fieldGetValue(cache, optionsStateApi.bus, &bus);
        session = SessionFromVisualBus(bus);
    }
    if (GetCurrentThreadId() == mainThread && IsNeutralUnityHost() && session == 0) {
        static bool ignoreNeutralStop = false;
        if (!ignoreNeutralStop) {
            ignoreNeutralStop = true;
            LogVerbose("options=neutral_host_shutdown_skipped");
        }
        return;
    }
    const auto prevVal = EnterVisualContext(session);
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(cache, methodInfo);
    } __finally {
        LeaveVisualContext(prevVal);
    }
}


void HandleInitOptionsTab(void* tab, bool force, bool playerConnected, int category,
                            const void* original, const void* methodInfo) {
    // The Game category depends on _characterOptionsLoaded, which may still reflect the previous view.
    int session = UNKNOWN_SESSION;
    if (GetCurrentThreadId() == mainThread && IsSecondaryWorldActive() && tab) {
        session = SessionFromViewParent(tab);
        if (IsSecondarySession(session) && secondaryOptions) {
            const bool charLoaded = secondaryOptions[session - 1].loaded[2] != 0;
            if (charLoaded && !playerConnected) {
                playerConnected = true;
                static bool fixedFlag = false;
                if (!fixedFlag) {
                    fixedFlag = true;
                    LogVerbose("options=game_category_restored");
                }
            }
        }
    }
    const auto prevVal = EnterVisualContext(session);
    __try {
        reinterpret_cast<void (*)(void*, bool, bool, int, const void*)>(original)(
            tab, force, playerConnected, category, methodInfo);
    } __finally {
        LeaveVisualContext(prevVal);
    }
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
