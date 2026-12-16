#include "audio/audio_bindings.h"
#include "presentation/view_state.h"
#include "sessions/view_bindings.h"
#include "sessions/options_state.h"
#include "sessions/ui_state.h"
#include "world/world_state.h"
#include <client_symbols_generated.h>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

bool LieApiAudio(HMODULE jeu) {
    viewBindings = {};
    auto& audio = apiAudio;
    audio = {};
    void* (*elementClasse)(void*) = nullptr;
    std::int32_t (*tailleElemTableau)(const void*) = nullptr;
    if (!Resolve(jeu, "il2cpp_class_get_element_class", elementClasse)
        || !Resolve(jeu, "il2cpp_class_array_element_size", tailleElemTableau)) {
        return false;
    }

    auto trouveChampParNomOuOffset = [](void* cls, const char* nom, size_t offsetSecours) -> void* {
        if (!cls) return nullptr;
        if (nom) {
            if (void* f = api.classGetFieldFromName(cls, nom)) return f;
        }
        if (offsetSecours && apiEtatOptionsPrete && apiEtatOptions.champSuivant && apiEtatOptions.offsetChamp) {
            for (void* c = cls; c; c = api.classGetParent(c)) {
                void* iter = nullptr;
                while (void* f = apiEtatOptions.champSuivant(c, &iter)) {
                    if ((apiEtatOptions.drapeauxChamp(f) & 0x10) != 0) continue;
                    if (apiEtatOptions.offsetChamp(f) == offsetSecours) return f;
                }
            }
        }
        return nullptr;
    };

    auto trouveChampBus = [](void* cls, void* classeBus) -> void* {
        if (!cls || !classeBus || !apiEtatOptionsPrete || !apiEtatOptions.champSuivant) return nullptr;
        for (void* c = cls; c; c = api.classGetParent(c)) {
            void* iter = nullptr;
            while (void* f = apiEtatOptions.champSuivant(c, &iter)) {
                if ((apiEtatOptions.drapeauxChamp(f) & 0x10) != 0) continue;
                const void* t = apiEtatOptions.typeChamp(f);
                if (t && vueApi.classFromType(t) == classeBus) return f;
            }
        }
        return nullptr;
    };

    void* classeBus = (apiEtatOptionsPrete && apiEtatOptions.bus)
        ? vueApi.classFromType(apiEtatOptions.typeChamp(apiEtatOptions.bus))
        : FindClass("", symbols::Bus_FallbackClass);
    viewBindings.classeBus = classeBus;

    // Audio initialization and playback
    audio.classeAudioManager = FindClass("Ankama.AudioManagement", "AudioManager");
    audio.classeEzn = FindClass("", symbols::Audio_ServiceClass);
    if (audio.classeAudioManager) {
        BindMethod(audio.classeAudioManager, "get_status", 0, audio.getStatus);
        BindMethod(audio.classeAudioManager, "get_autoMuteWhenInactive", 0, audio.getAutoMute);
        BindMethod(audio.classeAudioManager, "Mute", 1, audio.mute);
        BindMethod(audio.classeAudioManager, "Pause", 1, audio.pause);
        BindMethod(audio.classeAudioManager, "TryGetMute", 1, audio.tryGetMute);
        BindMethod(audio.classeAudioManager, "ReleaseMusicInstance", 1, audio.releaseMusicInstance);
    }
    if (void* classeArray = FindClass("System", "Array")) {
        BindMethod(classeArray, "GetEnumerator", 0, audio.arrayGetEnumerator);
    }
    if (apiCompositionVuePrete && apiFabriqueEntitesPrete && apiFabriqueEntites.classeObjet) {
        void* tabVide = apiCompositionVue.alloueTableau(apiFabriqueEntites.classeObjet, 0);
        if (tabVide) audio.tableauVideHandle = vueApi.keep(tabVide, false);
    }
    if (audio.classeEzn) {
        audio.champBusEzn = trouveChampParNomOuOffset(audio.classeEzn, symbols::Audio_ServiceBusField, 0x10);
        audio.champAmbianceEzn = trouveChampParNomOuOffset(audio.classeEzn, symbols::Audio_ServiceAmbianceField, 0x60);
        audio.champMusiqueEzn = trouveChampParNomOuOffset(audio.classeEzn, symbols::Audio_ServiceMusicField, 0x68);
        audio.champPlaylistEzn = trouveChampParNomOuOffset(audio.classeEzn, symbols::Audio_ServicePlaylistField, 0x80);
        audio.champDguoEzn = trouveChampParNomOuOffset(audio.classeEzn, symbols::Audio_ServiceInGameFlagField, 0x99);
        audio.champGuidMusiqueEzn = trouveChampParNomOuOffset(audio.classeEzn, symbols::Audio_ServiceMusicGuidField, 0xC0);
        audio.champGuidAmbianceEzn = trouveChampParNomOuOffset(audio.classeEzn, symbols::Audio_ServiceAmbianceGuidField, 0xC8);
        BindMethod(audio.classeEzn, symbols::Audio_ApplyVolumesMethod, 0, audio.appliqueVolumesEzn);
        BindMethod(audio.classeEzn, symbols::Audio_ApplyPlaylistMethod, 2, audio.appliquePlaylistEzn);
        audio.stopSonsLocalisesEzn = nullptr;
        if (audio.champPlaylistEzn && apiEtatOptionsPrete) {
            void* clsPlaylistSet = vueApi.classFromType(apiEtatOptions.typeChamp(audio.champPlaylistEzn));
            if (clsPlaylistSet) {
                audio.champPlaylistMusique = api.classGetFieldFromName(clsPlaylistSet, "musicPlaylist");
                audio.champPlaylistAmbiance = api.classGetFieldFromName(clsPlaylistSet, "ambiantPlaylist");
                audio.champPlaylistSnapshot = api.classGetFieldFromName(clsPlaylistSet, "snapshot");
                if (audio.champPlaylistMusique) {
                    void* clsPlaylist = vueApi.classFromType(apiEtatOptions.typeChamp(audio.champPlaylistMusique));
                    if (clsPlaylist) {
                        audio.champPlaylistGuid = api.classGetFieldFromName(clsPlaylist, "fmodEventGuid");
                    }
                }
            }
        }
    }
    if (void* clsEyo = FindClass("", symbols::Audio_MasterServiceClass)) {
        audio.champIsMasterEyo = trouveChampParNomOuOffset(clsEyo, symbols::Audio_MasterFlagBackingField, 0x50);
    }

    // Monster aggression and cancellation
    if (void* classeCts = FindClass("System.Threading", "CancellationTokenSource")) {
        BindMethod(classeCts, "Cancel", 0, viewBindings.cancelCts);
    }
    if (void* classeEvh = FindClass("", symbols::Entities_AggroServiceClass)) {
        viewBindings.champDqusEvh = trouveChampParNomOuOffset(classeEvh, symbols::Entities_AggroCtsDictField, 0x238);
        viewBindings.champDqutEvh = trouveChampParNomOuOffset(classeEvh, symbols::Entities_AggroListField, 0x240);
        viewBindings.champDquuEvh = trouveChampParNomOuOffset(classeEvh, symbols::Entities_AggroSingleCtsField, 0x248);
        if (viewBindings.champDqusEvh && apiEtatOptionsPrete) {
            void* clsDqus = vueApi.classFromType(apiEtatOptions.typeChamp(viewBindings.champDqusEvh));
            if (clsDqus) {
                viewBindings.champDqusEntries = api.classGetFieldFromName(clsDqus, "_entries");
                viewBindings.champDqusCount = api.classGetFieldFromName(clsDqus, "_count");
                viewBindings.methodeDqusClear = vueApi.method(clsDqus, "Clear", 0);
                void* clsTab = viewBindings.champDqusEntries
                    ? vueApi.classFromType(apiEtatOptions.typeChamp(viewBindings.champDqusEntries)) : nullptr;
                void* clsEntree = clsTab ? elementClasse(clsTab) : nullptr;
                void* chH = clsEntree ? api.classGetFieldFromName(clsEntree, "hashCode") : nullptr;
                void* chV = clsEntree ? api.classGetFieldFromName(clsEntree, "value") : nullptr;
                if (clsEntree && chH && chV) {
                    const size_t oH = apiEtatOptions.offsetChamp(chH);
                    const size_t oV = apiEtatOptions.offsetChamp(chV);
                    if (oH >= 16 && oV >= 16) {
                        viewBindings.tailleEntreeDqus = tailleElemTableau(clsEntree);
                        viewBindings.offsetHashDqus = oH - 16;
                        viewBindings.offsetValueDqus = oV - 16;
                    }
                }
            }
        }
        if (viewBindings.champDqutEvh && apiEtatOptionsPrete) {
            void* clsDqut = vueApi.classFromType(apiEtatOptions.typeChamp(viewBindings.champDqutEvh));
            if (clsDqut) viewBindings.methodeDqutClear = vueApi.method(clsDqut, "Clear", 0);
        }
    }

    // Entity icon registry
    if (void* classeEwm = FindClass("", symbols::Entities_IconServiceClass)) {
        viewBindings.champDraiEwm = trouveChampParNomOuOffset(classeEwm, symbols::Entities_IconServiceDictField, 0x50);
        if (viewBindings.champDraiEwm && apiEtatOptionsPrete) {
            void* clsDrai = vueApi.classFromType(apiEtatOptions.typeChamp(viewBindings.champDraiEwm));
            if (clsDrai) {
                viewBindings.champDraiEntries = api.classGetFieldFromName(clsDrai, "_entries");
                viewBindings.champDraiCount = api.classGetFieldFromName(clsDrai, "_count");
                void* clsTab = viewBindings.champDraiEntries
                    ? vueApi.classFromType(apiEtatOptions.typeChamp(viewBindings.champDraiEntries)) : nullptr;
                void* clsEntree = clsTab ? elementClasse(clsTab) : nullptr;
                void* chH = clsEntree ? api.classGetFieldFromName(clsEntree, "hashCode") : nullptr;
                void* chK = clsEntree ? api.classGetFieldFromName(clsEntree, "key") : nullptr;
                if (clsEntree && chH && chK) {
                    const size_t oH = apiEtatOptions.offsetChamp(chH);
                    const size_t oK = apiEtatOptions.offsetChamp(chK);
                    if (oH >= 16 && oK >= 16) {
                        viewBindings.tailleEntreeDrai = tailleElemTableau(clsEntree);
                        viewBindings.offsetHashDrai = oH - 16;
                        viewBindings.offsetKeyDrai = oK - 16;
                    }
                }
            }
        }
        void* classeInt64 = FindClass("System", "Int64");
        void* iter = nullptr;
        while (const void* m = vueApi.methods(classeEwm, &iter)) {
            if (std::strcmp(vueApi.methodName(m), "Remove") == 0 && vueApi.paramCount(m) == 1
                && classeInt64 && vueApi.classFromType(vueApi.parameter(m, 0)) == classeInt64) {
                BindMethod(m, viewBindings.removeIconEntityEwm);
                break;
            }
        }
    }

    // Creature mode and combat tooltips
    if (void* clsExt = FindClass("", symbols::Fight_CreatureModeServiceClass)) {
        viewBindings.classeExt = clsExt;
        viewBindings.champBusExt = trouveChampBus(clsExt, classeBus);
    }
    if (void* clsFxw = FindClass("", symbols::Fight_TooltipBannerServiceClass)) {
        viewBindings.champBusFxw = trouveChampBus(clsFxw, classeBus);
    }
    if (void* clsFyu = FindClass("", symbols::Fight_TooltipBuilderServiceClass)) {
        viewBindings.champBusFyu = trouveChampBus(clsFyu, classeBus);
    }
    if (void* clsAuthPz = FindClass("", symbols::Network_ConnectionClass)) {
        viewBindings.champBusAuthPz = api.classGetFieldFromName(clsAuthPz, symbols::Network_ConnectionBusField);
        if (!viewBindings.champBusAuthPz) {
            viewBindings.champBusAuthPz = trouveChampBus(clsAuthPz, classeBus);
        }
    }
    if (void* clsManip = FindClass("UnityEngine.UIElements", "Manipulator")) {
        BindMethod(clsManip, "get_target", 0, viewBindings.manipulateurTarget);
    }

    const bool readyForCallbacks = audio.getStatus && audio.mute && audio.arrayGetEnumerator && audio.tableauVideHandle
        && audio.champBusEzn != nullptr;
    // The existing startup contract publishes the callback tables together.
    viewBindings.initialized = readyForCallbacks;
    return readyForCallbacks;
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
