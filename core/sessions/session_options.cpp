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

void SuitConteneurOptionsB(ConteneurOptionsB& suivi, void* conteneur) {
    if ((!suivi.reference && !conteneur) || (conteneur && suivi.reference && vueApi.target(suivi.reference) == conteneur)) return;
    if (suivi.reference) vueApi.release(suivi.reference);
    for (const auto& option : suivi.options) vueApi.release(option.reference);
    suivi.options.clear();
    suivi.reference = conteneur ? vueApi.keepWeak(conteneur, false) : nullptr;
    if (!suivi.reference) return;

    // OptionJson has no bus. Its container identifies the owning session during async reads.
    constexpr int champStatique = 0x10;
    void* curseur = nullptr;
    void* classe = api.objectGetClass(conteneur);
    while (void* champ = apiEtatOptions.champSuivant(classe, &curseur)) {
        if (apiEtatOptions.drapeauxChamp(champ) & champStatique) continue;
        void* type = vueApi.classFromType(apiEtatOptions.typeChamp(champ));
        while (type && std::strcmp(api.classGetName(type), "OptionJson`1") != 0) type = api.classGetParent(type);
        if (!type) continue;
        // Instance offsets are available only on closed generic types.
        void* portee = api.classGetFieldFromName(type, "<dataStoreBinding>k__BackingField");
        if (!portee || apiEtatOptions.offsetChamp(portee) != OFFSET_PORTEE_OPTION) continue;
        void* option = nullptr;
        api.fieldGetValue(conteneur, champ, &option);
        if (!option) continue;
        suivi.options.push_back({reinterpret_cast<std::uintptr_t>(option), nullptr});
        suivi.options.back().reference = vueApi.keepWeak(option, false);
        if (!suivi.options.back().reference) suivi.options.pop_back();
    }
    std::sort(suivi.options.begin(), suivi.options.end(),
              [](const ReferenceOption& a, const ReferenceOption& b) { return a.adresse < b.adresse; });
}


void SuitOptionsDeSession(void* cache) {
    if (!apiEtatOptionsPrete || !cache || !optionsSecondaires || GetCurrentThreadId() != mainThread
        || api.objectGetClass(cache) != apiEtatOptions.cache) return;
    void* bus = nullptr;
    api.fieldGetValue(cache, apiEtatOptions.bus, &bus);
    if (!bus) return;
    int s = 0;
    for (int k = 1; k < MAX_SESSIONS; ++k) {
        if (bus == InterlockedCompareExchangePointer(&optionsSecondaires[k - 1].bus, nullptr, nullptr)) {
            s = k;
            break;
        }
    }
    if (!s) return;
    if (!cacheOptionsSessions[s] || vueApi.target(cacheOptionsSessions[s]) != cache) {
        if (cacheOptionsSessions[s]) vueApi.release(cacheOptionsSessions[s]);
        cacheOptionsSessions[s] = vueApi.keepWeak(cache, false);
    }
    for (size_t i = 0; i < conteneursOptionsSessions[s].size(); ++i) {
        void* conteneur = nullptr;
        api.fieldGetValue(cache, apiEtatOptions.conteneurs[i], &conteneur);
        SuitConteneurOptionsB(conteneursOptionsSessions[s][i], conteneur);
    }
}


int SessionDeConteneurOptions(void* conteneur) {
    if (!apiEtatOptionsPrete || !conteneur || GetCurrentThreadId() != mainThread) return 0;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        for (const auto& suivi : conteneursOptionsSessions[s]) {
            if (suivi.reference && vueApi.target(suivi.reference) == conteneur) return s;
        }
    }
    return 0;
}


void SauvegardeOptionsSessionFermee(int s) {
    if (GetCurrentThreadId() != mainThread || !EstSessionSecondaire(s)) return;
    void* refCache = cacheOptionsSessions[s];
    cacheOptionsSessions[s] = nullptr;
    void* cache = refCache ? vueApi.target(refCache) : nullptr;
    if (refCache) vueApi.release(refCache);
    if (!cache || !apiEtatOptionsPrete || !apiEtatOptions.methodeSaveAll || !pointeurApiPret) return;
    if (api.objectGetClass(cache) != apiEtatOptions.cache) return;
    const auto avant = EntreContexteVisuel(s);
    void* exc = nullptr;
    __try {
        std::uint8_t createBackup = 0;
        void* args[]{&createBackup};
        pointeurApi.appelle(apiEtatOptions.methodeSaveAll, cache, args, &exc);
        static bool journaliseFermeture = false;
        if (!exc && !journaliseFermeture) {
            journaliseFermeture = true;
            LogVerbose("options=close_save_isolated");
        }
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


int SessionDeOption(void* option) {
    if (!apiEtatOptionsPrete || !option || GetCurrentThreadId() != mainThread) return 0;
    const auto adresse = reinterpret_cast<std::uintptr_t>(option);
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        for (const auto& conteneur : conteneursOptionsSessions[s]) {
            const auto fin = conteneur.options.end();
            const auto trouve = std::lower_bound(conteneur.options.begin(), fin, adresse,
                [](const ReferenceOption& entree, std::uintptr_t valeur) { return entree.adresse < valeur; });
            if (trouve != fin && trouve->adresse == adresse && vueApi.target(trouve->reference) == option) return s;
        }
    }
    return 0;
}

void SynchroniseTemoinsOptions(int cible) {
    if (!apiEtatOptionsPrete || !apiInterfacePrete || !optionsSecondaires || !EstSessionValide(cible)) return;
    if (!temoinsOptionsSynchronises) {
        for (size_t i = 0; i < 3; ++i) {
            pointeurApi.litStatique(apiEtatOptions.champsTemoins[i], &temoinsOptionsA[i]);
        }
        derniersTemoinsOptionsEcrits = temoinsOptionsA;
        temoinsOptionsActifs = 0;
        temoinsOptionsSynchronises = true;
    }
    if (temoinsOptionsActifs == 0 && cible != 0) {
        for (size_t i = 0; i < 3; ++i) {
            pointeurApi.litStatique(apiEtatOptions.champsTemoins[i], &temoinsOptionsA[i]);
            derniersTemoinsOptionsEcrits[i] = temoinsOptionsA[i];
        }
    }
    const std::uint8_t* source = cible == 0
        ? temoinsOptionsA.data()
        : optionsSecondaires[cible - 1].chargees;
    for (size_t i = 0; i < 3; ++i) {
        std::uint8_t valeur = source[i] != 0 ? 1 : 0;
        if (derniersTemoinsOptionsEcrits[i] != valeur) {
            apiInterface.ecritStatique(apiEtatOptions.champsTemoins[i], &valeur);
            derniersTemoinsOptionsEcrits[i] = valeur;
        }
    }
    temoinsOptionsActifs = cible;
}

void ReinitialiseOptionsSession(int s) {
    if (!EstSessionSecondaire(s) || !optionsSecondaires) return;
    std::memset(optionsSecondaires[s - 1].chargees, 0, sizeof(optionsSecondaires[s - 1].chargees));
    if (temoinsOptionsActifs == s) {
        SynchroniseTemoinsOptions(0);
    }
}


namespace {

bool enCoursSyncOptionsMachine = false;
bool sauvegardeOptionsBObservee = false;

unsigned PropageUneOptionPartagee(int sessionSrc, void* contSrc, const ChampOptionPartagee& opt,
                                  bool optionModifieeDirectement) {
    void* optSrc = nullptr;
    api.fieldGetValue(contSrc, opt.champConteneur, &optSrc);
    if (!optSrc) return 0;

    std::uint8_t boolSrc = 0;
    std::int32_t intSrc = 0;
    std::uint8_t sliderMuteSrc = 0;
    std::int32_t sliderValSrc = 0;
    int cadenceReelle = 0;
    bool memoriseCadence = false;
    if (opt.type == TypeOptionPartagee::Booleen) {
        api.fieldGetValue(optSrc, opt.champValeur, &boolSrc);
        boolSrc = boolSrc ? 1u : 0u;
    } else if (opt.type == TypeOptionPartagee::Entier) {
        api.fieldGetValue(optSrc, opt.champValeur, &intSrc);
        if (opt.estFps) {
            const bool horsFocus = EstCadenceHorsFocusActive();
            const bool sourceFocus = SessionFenetrePremierPlan() == sessionSrc;
            cadenceReelle = vueApi.cadenceCible ? vueApi.cadenceCible(nullptr) : intSrc;
            if (cadenceReelle == 0 || cadenceReelle == 8) cadenceReelle = intSrc;
            memoriseCadence = ShouldRecordFpsOption(
                cadenceReelle, optionModifieeDirectement, horsFocus, sourceFocus);
            if (memoriseCadence) {
                vues[sessionSrc].cadenceActive = cadenceReelle;
                vues[sessionSrc].cadenceActiveConnue = true;
                cadenceActiveUnity = cadenceReelle;
                cadenceActiveUnityConnue = true;
            }
        }
    } else if (opt.type == TypeOptionPartagee::Slider) {
        void* svSrc = nullptr;
        api.fieldGetValue(optSrc, opt.champValeur, &svSrc);
        if (!svSrc) return 0;
        api.fieldGetValue(svSrc, apiEtatOptions.champSliderMute, &sliderMuteSrc);
        api.fieldGetValue(svSrc, apiEtatOptions.champSliderValue, &sliderValSrc);
        sliderMuteSrc = sliderMuteSrc ? 1u : 0u;
    }

    unsigned nbAppliquees = 0;
    for (int dst = 1; dst < MAX_SESSIONS; ++dst) {
        if (dst == sessionSrc || !mondes[dst].cree || !vues[dst].hasFrame) continue;
        void* refContDst = conteneursOptionsSessions[dst][0].reference;
        void* contDst = refContDst ? vueApi.target(refContDst) : nullptr;
        if (!contDst || contDst == contSrc) continue;

        void* optDst = nullptr;
        api.fieldGetValue(contDst, opt.champConteneur, &optDst);
        if (!optDst || optDst == optSrc) continue;

        bool different = false;
        if (opt.type == TypeOptionPartagee::Booleen) {
            std::uint8_t boolDst = 0;
            api.fieldGetValue(optDst, opt.champValeur, &boolDst);
            different = boolSrc != (boolDst ? 1u : 0u);
        } else if (opt.type == TypeOptionPartagee::Entier) {
            std::int32_t intDst = 0;
            api.fieldGetValue(optDst, opt.champValeur, &intDst);
            different = intSrc != intDst;
        } else if (opt.type == TypeOptionPartagee::Slider) {
            void* svDst = nullptr;
            api.fieldGetValue(optDst, opt.champValeur, &svDst);
            if (!svDst) {
                different = true;
            } else {
                std::uint8_t sliderMuteDst = 0;
                std::int32_t sliderValDst = 0;
                api.fieldGetValue(svDst, apiEtatOptions.champSliderMute, &sliderMuteDst);
                api.fieldGetValue(svDst, apiEtatOptions.champSliderValue, &sliderValDst);
                different = (sliderMuteSrc != (sliderMuteDst ? 1u : 0u)) || (sliderValSrc != sliderValDst);
            }
        }
        if (!different) continue;

        // Keep notifyChange so open option panels receive OptionData<T>.OnChanged.
        // enCoursSyncOptionsMachine prevents recursive updates.
        const auto avant = EntreContexteVisuel(dst, OrigineBascule::Autres);
        void* exception = nullptr;
        __try {
            if (opt.type == TypeOptionPartagee::Booleen) {
                void* args[]{&boolSrc};
                pointeurApi.appelle(opt.methodeSet, optDst, args, &exception);
            } else if (opt.type == TypeOptionPartagee::Entier) {
                void* args[]{&intSrc};
                pointeurApi.appelle(opt.methodeSet, optDst, args, &exception);
                if (!exception && opt.estFps && memoriseCadence) {
                    vues[dst].cadenceActive = cadenceReelle;
                    vues[dst].cadenceActiveConnue = true;
                }
            } else if (opt.type == TypeOptionPartagee::Slider) {
                void* nouveauSv = pointeurApi.alloueObjet(apiEtatOptions.classeSliderValue);
                if (nouveauSv) {
                    std::memcpy(static_cast<char*>(nouveauSv) + apiEtatOptions.offsetSliderMute,
                                &sliderMuteSrc, sizeof(sliderMuteSrc));
                    std::memcpy(static_cast<char*>(nouveauSv) + apiEtatOptions.offsetSliderValue,
                                &sliderValSrc, sizeof(sliderValSrc));
                    void* args[]{nouveauSv};
                    pointeurApi.appelle(opt.methodeSet, optDst, args, &exception);
                }
            }
        } __finally {
            QuitteContexteVisuel(avant);
        }
        if (!exception) ++nbAppliquees;
    }

    if (opt.estAudio) ReappliqueVolumesAudioSession(sessionSrc);
    return nbAppliquees;
}

void SynchroniseOptionsMachine(int sessionSrc, void* cacheSrc) {
    if (enCoursSyncOptionsMachine || !EstSessionSecondaire(sessionSrc) || !cacheSrc
        || !apiEtatOptionsPrete || !pointeurApiPret || !apiAmorcagePrete
        || apiEtatOptions.optionsPartagees.empty()) {
        return;
    }
    void* contSrc = nullptr;
    api.fieldGetValue(cacheSrc, apiEtatOptions.conteneurs[0], &contSrc);
    if (!contSrc) return;

    ScopedBoolFlag gardeSync(enCoursSyncOptionsMachine);
    unsigned nbAppliquees = 0;
    for (const auto& opt : apiEtatOptions.optionsPartagees) {
        nbAppliquees += PropageUneOptionPartagee(sessionSrc, contSrc, opt, false);
    }
    if (nbAppliquees > 0 && !synchroOptionsPartageesObservee) {
        synchroOptionsPartageesObservee = true;
        LogVerbose("options=machine_sync_active");
    }
}

} // namespace


void AppelEcritOptionJson(void* option, std::uintptr_t valeur, const void* original, const void* methode) {
    // OptionJson<T>.set_property can notify listeners without calling SaveAllOptionsManager.
    // Propagate computer-wide changes here so other windows see them immediately.
    reinterpret_cast<void (*)(void*, std::uintptr_t, const void*)>(original)(option, valeur, methode);
    if (GetCurrentThreadId() != mainThread || enCoursSyncOptionsMachine || !MondeSecondaireActif()
        || !apiEtatOptionsPrete || !pointeurApiPret || !apiAmorcagePrete
        || !option || apiEtatOptions.optionsPartagees.empty()) {
        return;
    }
    std::uint32_t portee = 0;
    std::memcpy(&portee, static_cast<const char*>(option) + OFFSET_PORTEE_OPTION, sizeof(portee));
    if (portee != 0) return;

    const int sessionSrc = SessionDeOption(option);
    if (!EstSessionSecondaire(sessionSrc) || !vues[sessionSrc].hasFrame) return;
    void* refContSrc = conteneursOptionsSessions[sessionSrc][0].reference;
    void* contSrc = refContSrc ? vueApi.target(refContSrc) : nullptr;
    if (!contSrc) return;

    for (const auto& opt : apiEtatOptions.optionsPartagees) {
        void* optChamp = nullptr;
        api.fieldGetValue(contSrc, opt.champConteneur, &optChamp);
        if (optChamp != option) continue;

        unsigned nb = 0;
        {
            ScopedBoolFlag gardeSync(enCoursSyncOptionsMachine);
            nb = PropageUneOptionPartagee(sessionSrc, contSrc, opt, true);
        }
        if (nb > 0 && !synchroOptionDirecteObservee) {
            synchroOptionDirecteObservee = true;
            LogVerbose("options=machine_direct_sync_active");
        }
        break;
    }
}


std::uintptr_t AppelChargeConteneursOptions(void* cache, int portee, const void* original, const void* methode) {
    int session = SESSION_INDETERMINEE;
    if (GetCurrentThreadId() == mainThread && apiEtatOptionsPrete && apiInterfacePrete && cache
        && api.objectGetClass(cache) == apiEtatOptions.cache) {
        void* bus = nullptr;
        api.fieldGetValue(cache, apiEtatOptions.bus, &bus);
        session = SessionDuBusVisuel(bus);
    }
    SuitOptionsDeSession(cache);
    const auto avant = EntreContexteVisuel(session);
    std::uintptr_t resultat = 0;
    __try {
        resultat = reinterpret_cast<std::uintptr_t (*)(void*, int, const void*)>(original)(cache, portee, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
    return resultat;
}


void AppelSauvegardeConteneurOptionsJson(void* conteneur, const void* original, const void* methode) {
    // Direct saves can run outside the view context. The neutral host's unloaded flags
    // would silently skip account and character settings.
    int session = SESSION_INDETERMINEE;
    if (GetCurrentThreadId() == mainThread && apiEtatOptionsPrete && conteneur) {
        session = SessionDeConteneurOptions(conteneur);
    }
    if (GetCurrentThreadId() == mainThread && HoteUnityNeutre() && session == 0) {
        return;
    }
    const auto avant = EntreContexteVisuel(session);
    __try {
        if (EstSessionSecondaire(session) && !sauvegardeConteneurBObservee) {
            sauvegardeConteneurBObservee = true;
            LogVerbose("options=container_save_isolated");
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(conteneur, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelSauvegardeOptions(void* cache, bool createBackup, const void* original, const void* methode) {
    // SaveOptions resumes after UniTask.WaitForSeconds without the owning session's load flags.
    int session = SESSION_INDETERMINEE;
    if (GetCurrentThreadId() == mainThread && apiEtatOptionsPrete && apiInterfacePrete && cache
        && api.objectGetClass(cache) == apiEtatOptions.cache) {
        void* bus = nullptr;
        api.fieldGetValue(cache, apiEtatOptions.bus, &bus);
        session = SessionDuBusVisuel(bus);
    }
    // The neutral host still holds startup defaults. Saving them would overwrite account changes.
    if (GetCurrentThreadId() == mainThread && HoteUnityNeutre() && session == 0) {
        static bool ignoreHoteNeutre = false;
        if (!ignoreHoteNeutre) {
            ignoreHoteNeutre = true;
            LogVerbose("options=neutral_host_save_skipped");
        }
        return;
    }
    SuitOptionsDeSession(cache);
    const auto avant = EntreContexteVisuel(session);
    __try {
        if (EstSessionSecondaire(session) && !sauvegardeOptionsBObservee) {
            sauvegardeOptionsBObservee = true;
            LogVerbose("options=save_isolated");
        }
        reinterpret_cast<void (*)(void*, bool, const void*)>(original)(cache, createBackup, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
    if (GetCurrentThreadId() == mainThread && EstSessionSecondaire(session)) {
        SynchroniseOptionsMachine(session, cache);
    }
}


void AppelArretJeuOptions(void* cache, const void* original, const void* methode) {
    // OnGameStopped also writes DofusOptionsContainer. Only account sessions have current settings.
    int session = SESSION_INDETERMINEE;
    if (GetCurrentThreadId() == mainThread && apiEtatOptionsPrete && apiInterfacePrete && cache
        && api.objectGetClass(cache) == apiEtatOptions.cache) {
        void* bus = nullptr;
        api.fieldGetValue(cache, apiEtatOptions.bus, &bus);
        session = SessionDuBusVisuel(bus);
    }
    if (GetCurrentThreadId() == mainThread && HoteUnityNeutre() && session == 0) {
        static bool ignoreArretNeutre = false;
        if (!ignoreArretNeutre) {
            ignoreArretNeutre = true;
            LogVerbose("options=neutral_host_shutdown_skipped");
        }
        return;
    }
    const auto avant = EntreContexteVisuel(session);
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(cache, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelInitOngletOptions(void* onglet, bool force, bool joueurConnecte, int categorie,
                            const void* original, const void* methode) {
    // The Game category depends on _characterOptionsLoaded, which may still reflect the previous view.
    int session = SESSION_INDETERMINEE;
    if (GetCurrentThreadId() == mainThread && MondeSecondaireActif() && onglet) {
        session = SessionParentDeVue(onglet);
        if (EstSessionSecondaire(session) && optionsSecondaires) {
            const bool persoCharge = optionsSecondaires[session - 1].chargees[2] != 0;
            if (persoCharge && !joueurConnecte) {
                joueurConnecte = true;
                static bool corrige = false;
                if (!corrige) {
                    corrige = true;
                    LogVerbose("options=game_category_restored");
                }
            }
        }
    }
    const auto avant = EntreContexteVisuel(session);
    __try {
        reinterpret_cast<void (*)(void*, bool, bool, int, const void*)>(original)(
            onglet, force, joueurConnecte, categorie, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
