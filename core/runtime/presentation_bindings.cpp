#include "audio/audio_bindings.h"
#include "presentation/view_state.h"
#include "sessions/view_bindings.h"
#include "sessions/options_state.h"
#include "sessions/ui_state.h"
#include "world/world_state.h"
#include <client_symbols_generated.h>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

bool BindAudioApi(HMODULE gameModule) {
    viewBindings = {};
    auto& audio = audioApi;
    audio = {};
    void* (*getElemClass)(void*) = nullptr;
    std::int32_t (*arrayElemSize)(const void*) = nullptr;
    if (!Resolve(gameModule, "il2cpp_class_get_element_class", getElemClass)
        || !Resolve(gameModule, "il2cpp_class_array_element_size", arrayElemSize)) {
        return false;
    }

    auto findFieldByNameOrOffset = [](void* cls, const char* nameStr, size_t fallbackOffset) -> void* {
        if (!cls) return nullptr;
        if (nameStr) {
            if (void* f = api.classGetFieldFromName(cls, nameStr)) return f;
        }
        if (fallbackOffset && optionsStateApiReady && optionsStateApi.nextField && optionsStateApi.fieldOffset) {
            for (void* c = cls; c; c = api.classGetParent(c)) {
                void* iter = nullptr;
                while (void* f = optionsStateApi.nextField(c, &iter)) {
                    if ((optionsStateApi.fieldFlags(f) & 0x10) != 0) continue;
                    if (optionsStateApi.fieldOffset(f) == fallbackOffset) return f;
                }
            }
        }
        return nullptr;
    };

    auto findBusField = [](void* cls, void* busClass) -> void* {
        if (!cls || !busClass || !optionsStateApiReady || !optionsStateApi.nextField) return nullptr;
        for (void* c = cls; c; c = api.classGetParent(c)) {
            void* iter = nullptr;
            while (void* f = optionsStateApi.nextField(c, &iter)) {
                if ((optionsStateApi.fieldFlags(f) & 0x10) != 0) continue;
                const void* t = optionsStateApi.getFieldType(f);
                if (t && viewApi.classFromType(t) == busClass) return f;
            }
        }
        return nullptr;
    };

    void* busClass = (optionsStateApiReady && optionsStateApi.bus)
        ? viewApi.classFromType(optionsStateApi.getFieldType(optionsStateApi.bus))
        : FindClass("", symbols::Bus_FallbackClass);
    viewBindings.busClass = busClass;

    // Audio initialization and playback
    audio.audioManagerClass = FindClass("Ankama.AudioManagement", "AudioManager");
    audio.eznClass = FindClass("", symbols::Audio_ServiceClass);
    if (audio.audioManagerClass) {
        BindMethod(audio.audioManagerClass, "get_status", 0, audio.getStatus);
        BindMethod(audio.audioManagerClass, "get_autoMuteWhenInactive", 0, audio.getAutoMute);
        BindMethod(audio.audioManagerClass, "Mute", 1, audio.mute);
        BindMethod(audio.audioManagerClass, "Pause", 1, audio.pause);
        BindMethod(audio.audioManagerClass, "TryGetMute", 1, audio.tryGetMute);
        BindMethod(audio.audioManagerClass, "ReleaseMusicInstance", 1, audio.releaseMusicInstance);
    }
    if (void* arrayClass = FindClass("System", "Array")) {
        BindMethod(arrayClass, "GetEnumerator", 0, audio.arrayGetEnumerator);
    }
    if (viewCompositionApiReady && entityFactoryApiReady && entityFactoryApi.objectClass) {
        void* emptyArray = viewCompositionApi.allocArray(entityFactoryApi.objectClass, 0);
        if (emptyArray) audio.emptyArrayHandle = viewApi.keep(emptyArray, false);
    }
    if (audio.eznClass) {
        audio.eznBusField = findFieldByNameOrOffset(audio.eznClass, symbols::Audio_ServiceBusField, 0x10);
        audio.eznAmbienceField = findFieldByNameOrOffset(audio.eznClass, symbols::Audio_ServiceAmbianceField, 0x60);
        audio.eznMusicField = findFieldByNameOrOffset(audio.eznClass, symbols::Audio_ServiceMusicField, 0x68);
        audio.eznPlaylistField = findFieldByNameOrOffset(audio.eznClass, symbols::Audio_ServicePlaylistField, 0x80);
        audio.eznDguoField = findFieldByNameOrOffset(audio.eznClass, symbols::Audio_ServiceInGameFlagField, 0x99);
        audio.eznMusicGuidField = findFieldByNameOrOffset(audio.eznClass, symbols::Audio_ServiceMusicGuidField, 0xC0);
        audio.eznAmbienceGuidField = findFieldByNameOrOffset(audio.eznClass, symbols::Audio_ServiceAmbianceGuidField, 0xC8);
        BindMethod(audio.eznClass, symbols::Audio_ApplyVolumesMethod, 0, audio.applyEznVolumes);
        BindMethod(audio.eznClass, symbols::Audio_ApplyPlaylistMethod, 2, audio.applyEznPlaylist);
        audio.stopEznPositionalSounds = nullptr;
        if (audio.eznPlaylistField && optionsStateApiReady) {
            void* clsPlaylistSet = viewApi.classFromType(optionsStateApi.getFieldType(audio.eznPlaylistField));
            if (clsPlaylistSet) {
                audio.playlistMusicField = api.classGetFieldFromName(clsPlaylistSet, "musicPlaylist");
                audio.playlistAmbienceField = api.classGetFieldFromName(clsPlaylistSet, "ambiantPlaylist");
                audio.playlistSnapshotField = api.classGetFieldFromName(clsPlaylistSet, "snapshot");
                if (audio.playlistMusicField) {
                    void* clsPlaylist = viewApi.classFromType(optionsStateApi.getFieldType(audio.playlistMusicField));
                    if (clsPlaylist) {
                        audio.playlistGuidField = api.classGetFieldFromName(clsPlaylist, "fmodEventGuid");
                    }
                }
            }
        }
    }
    if (void* clsEyo = FindClass("", symbols::Audio_MasterServiceClass)) {
        audio.eyoIsMasterField = findFieldByNameOrOffset(clsEyo, symbols::Audio_MasterFlagBackingField, 0x50);
    }

    // Monster aggression and cancellation
    if (void* ctsClass = FindClass("System.Threading", "CancellationTokenSource")) {
        BindMethod(ctsClass, "Cancel", 0, viewBindings.cancelCts);
    }
    if (void* evhClass = FindClass("", symbols::Entities_AggroServiceClass)) {
        viewBindings.evhDqusField = findFieldByNameOrOffset(evhClass, symbols::Entities_AggroCtsDictField, 0x238);
        viewBindings.evhDqutField = findFieldByNameOrOffset(evhClass, symbols::Entities_AggroListField, 0x240);
        viewBindings.evhDquuField = findFieldByNameOrOffset(evhClass, symbols::Entities_AggroSingleCtsField, 0x248);
        if (viewBindings.evhDqusField && optionsStateApiReady) {
            void* clsDqus = viewApi.classFromType(optionsStateApi.getFieldType(viewBindings.evhDqusField));
            if (clsDqus) {
                viewBindings.dqusEntriesField = api.classGetFieldFromName(clsDqus, "_entries");
                viewBindings.dqusCountField = api.classGetFieldFromName(clsDqus, "_count");
                viewBindings.dqusClearMethod = viewApi.method(clsDqus, "Clear", 0);
                void* clsTab = viewBindings.dqusEntriesField
                    ? viewApi.classFromType(optionsStateApi.getFieldType(viewBindings.dqusEntriesField)) : nullptr;
                void* entryCls = clsTab ? getElemClass(clsTab) : nullptr;
                void* chH = entryCls ? api.classGetFieldFromName(entryCls, "hashCode") : nullptr;
                void* chV = entryCls ? api.classGetFieldFromName(entryCls, "value") : nullptr;
                if (entryCls && chH && chV) {
                    const size_t oH = optionsStateApi.fieldOffset(chH);
                    const size_t oV = optionsStateApi.fieldOffset(chV);
                    if (oH >= 16 && oV >= 16) {
                        viewBindings.dqusEntryStride = arrayElemSize(entryCls);
                        viewBindings.dqusHashOffset = oH - 16;
                        viewBindings.dqusValueOffset = oV - 16;
                    }
                }
            }
        }
        if (viewBindings.evhDqutField && optionsStateApiReady) {
            void* clsDqut = viewApi.classFromType(optionsStateApi.getFieldType(viewBindings.evhDqutField));
            if (clsDqut) viewBindings.dqutClearMethod = viewApi.method(clsDqut, "Clear", 0);
        }
    }

    // Entity icon registry
    if (void* ewmClass = FindClass("", symbols::Entities_IconServiceClass)) {
        viewBindings.ewmDraiField = findFieldByNameOrOffset(ewmClass, symbols::Entities_IconServiceDictField, 0x50);
        if (viewBindings.ewmDraiField && optionsStateApiReady) {
            void* clsDrai = viewApi.classFromType(optionsStateApi.getFieldType(viewBindings.ewmDraiField));
            if (clsDrai) {
                viewBindings.draiEntriesField = api.classGetFieldFromName(clsDrai, "_entries");
                viewBindings.draiCountField = api.classGetFieldFromName(clsDrai, "_count");
                void* clsTab = viewBindings.draiEntriesField
                    ? viewApi.classFromType(optionsStateApi.getFieldType(viewBindings.draiEntriesField)) : nullptr;
                void* entryCls = clsTab ? getElemClass(clsTab) : nullptr;
                void* chH = entryCls ? api.classGetFieldFromName(entryCls, "hashCode") : nullptr;
                void* chK = entryCls ? api.classGetFieldFromName(entryCls, "key") : nullptr;
                if (entryCls && chH && chK) {
                    const size_t oH = optionsStateApi.fieldOffset(chH);
                    const size_t oK = optionsStateApi.fieldOffset(chK);
                    if (oH >= 16 && oK >= 16) {
                        viewBindings.draiEntryStride = arrayElemSize(entryCls);
                        viewBindings.draiHashOffset = oH - 16;
                        viewBindings.draiKeyOffset = oK - 16;
                    }
                }
            }
        }
        void* int64Class = FindClass("System", "Int64");
        void* iter = nullptr;
        while (const void* m = viewApi.methods(ewmClass, &iter)) {
            if (std::strcmp(viewApi.methodName(m), "Remove") == 0 && viewApi.paramCount(m) == 1
                && int64Class && viewApi.classFromType(viewApi.parameter(m, 0)) == int64Class) {
                BindMethod(m, viewBindings.removeIconEntityEwm);
                break;
            }
        }
    }

    // Creature mode and combat tooltips
    if (void* clsExt = FindClass("", symbols::Fight_CreatureModeServiceClass)) {
        viewBindings.extClass = clsExt;
        viewBindings.extBusField = findBusField(clsExt, busClass);
    }
    if (void* clsFxw = FindClass("", symbols::Fight_TooltipBannerServiceClass)) {
        viewBindings.fxwBusField = findBusField(clsFxw, busClass);
    }
    if (void* clsFyu = FindClass("", symbols::Fight_TooltipBuilderServiceClass)) {
        viewBindings.fyuBusField = findBusField(clsFyu, busClass);
    }
    if (void* clsAuthPz = FindClass("", symbols::Network_ConnectionClass)) {
        viewBindings.authPzBusField = api.classGetFieldFromName(clsAuthPz, symbols::Network_ConnectionBusField);
        if (!viewBindings.authPzBusField) {
            viewBindings.authPzBusField = findBusField(clsAuthPz, busClass);
        }
    }
    if (void* clsManip = FindClass("UnityEngine.UIElements", "Manipulator")) {
        BindMethod(clsManip, "get_target", 0, viewBindings.manipulatorTarget);
    }

    const bool readyForCallbacks = audio.getStatus && audio.mute && audio.arrayGetEnumerator && audio.emptyArrayHandle
        && audio.eznBusField != nullptr;
    // The existing startup contract publishes the callback tables together.
    viewBindings.initialized = readyForCallbacks;
    return readyForCallbacks;
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
