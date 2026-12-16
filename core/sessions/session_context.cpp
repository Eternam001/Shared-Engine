#include "options_state.h"
#include "session_state.h"
#include "ui_state.h"
#include "view_bindings.h"
#include "input/input_state.h"
#include "presentation/frame_rate_policy.h"
#include "presentation/view_state.h"
#include "presentation/win32_view.h"
#include "world/map_state.h"
#include "world/scene_layers.h"
#include "world/world_state.h"
#include <client_symbols_generated.h>
#include <cstdio>
#include <cstring>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

int SessionDuCompositeur(void* compositeur) {
    if (!apiInterfacePrete || !compositeur || GetCurrentThreadId() != mainThread) {
        return SESSION_INDETERMINEE;
    }
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (compositeur == amorcages[s].compositeur && amorcages[s].etat != EtatAmorcage::Termine) {
            return s;
        }
        if (const auto* sess = sessionsPubliees[s].load(std::memory_order_acquire);
            sess && sess->compositeur == compositeur) {
            return s;
        }
    }
    return primaryHandle && vueApi.target(primaryHandle) == compositeur ? 0 : SESSION_INDETERMINEE;
}


int SessionDuBusVisuel(void* bus) {
    if (!apiInterfacePrete || !bus || GetCurrentThreadId() != mainThread) {
        return SESSION_INDETERMINEE;
    }
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        auto* opt = OptionsDeSession(s);
        if (!opt) continue;
        void* busS = InterlockedCompareExchangePointer(&opt->bus, nullptr, nullptr);
        if (bus == busS && amorcages[s].etat != EtatAmorcage::Termine) {
            return s;
        }
    }
    if (primaryHandle) {
        void* compositeur = vueApi.target(primaryHandle);
        void* busA = nullptr;
        if (compositeur) api.fieldGetValue(compositeur, apiSession.champBusCompositeur, &busA);
        if (bus == busA) return 0;
    }
    return SESSION_INDETERMINEE;
}


ContexteVisuelAnterieur EntreContexteVisuel(int demande, OrigineBascule origine) {
    ContexteVisuelAnterieur avant{sessionVisuelle, ActiveLayerSlot(), false, false, false, false, false,
                                  fabriqueEntitesActive, convertisseursActeursActif, etatCarteStatiqueActif,
                                  statiquesGeneriquesActif, {}, peripheriquesHorsContexte};
    if (!EstSessionValide(demande)) return avant;
    if (demande == sessionVisuelle) {
        // The options bridges update chargees directly. Mirror changes in CachedDataService's static flags.
        if (EstSessionSecondaire(demande)) SynchroniseTemoinsOptions(demande);
        return avant;
    }
    const int courant = EstSessionSecondaire(sessionVisuelle) ? sessionVisuelle : 0;
    const int cible = EstSessionSecondaire(demande) ? demande : 0;
    if (cible != courant) {
        PerfCompteBascule(origine);
        const std::uint64_t tTot = PerfHorloge();
        const std::uint64_t tFab = tTot;
        BasculeCalquesVisuels(cible);
        SynchroniseTemoinsOptions(cible);

        if (EstSessionSecondaire(cible) && !convertisseursActeurs[cible] && apiFabriqueEntitesPrete
            && amorcages[cible].etat != EtatAmorcage::Termine) {
            PrepareConvertisseursActeurs(cible);
        }
        if (convertisseursActeurs[0]) {
            const int convCible = convertisseursActeurs[cible] ? cible : 0;
            if (convCible != convertisseursActeursActif) {
                avant.convertisseurs = convertisseursActeursActif;
                avant.aBasculeConvertisseurs = true;
                ChangeConvertisseursActeurs(convCible);
            }
        }

        if (EstSessionSecondaire(cible) && !parentsTuilesSessions && mondes[cible].cree
            && amorcages[cible].etat != EtatAmorcage::Termine) {
            PrepareEtatCarteStatique(cible);
        }
        if (parentsTuilesSessions && etatCarteStatiqueActif != cible) {
            avant.etatCarteStatique = etatCarteStatiqueActif;
            avant.aBasculeCarteStatique = true;
            ChangeEtatCarteStatique(cible);
        }
        PerfAjouteSection(SectionPerf::BasculeFabrique, tFab);

        if (EstSessionSecondaire(cible) && !statiquesGeneriquesRefs[cible] && apiStatiquesGeneriquesPrete
            && amorcages[cible].etat != EtatAmorcage::Termine) {
            PrepareStatiquesGeneriques(cible);
        }
        if (statiquesGeneriquesRefs[0]) {
            const int statCible = statiquesGeneriquesRefs[cible] ? cible : 0;
            if (statCible != statiquesGeneriquesActif) {
                const std::uint64_t tStat = PerfHorloge();
                avant.statiquesGeneriques = statiquesGeneriquesActif;
                avant.aBasculeStatiquesGeneriques = true;
                ChangeStatiquesGeneriques(statCible);
                PerfAjouteSection(SectionPerf::BasculeStatiques, tStat);
            }
        }

        if (fabriquesEntites[0].references) {
            const int fabCible = (cible == 0 || (fabriqueInitialisee[cible] && fabriquesEntites[cible].references)) ? cible : 0;
            if (fabCible != fabriqueEntitesActive) {
                const std::uint64_t tFab2 = PerfHorloge();
                avant.fabrique = fabriqueEntitesActive;
                avant.aBasculeFabrique = true;
                ChangeFabriqueEntites(fabCible);
                PerfAjouteSection(SectionPerf::BasculeFabrique, tFab2);
            }
        }

        if (apiSourisPrete) {
            void* sourisS = (EstSessionSecondaire(cible) && claviers[cible].souris)
                ? vueApi.target(claviers[cible].souris) : nullptr;
            if (sourisS) {
                const std::uint64_t tSou = PerfHorloge();
                avant.peripheriques = LitPeripheriquesCourants();
                avant.aBasculeSouris = true;
                if (courant == 0) {
                    peripheriquesHorsContexte = avant.peripheriques;
                }
                FixePeripheriquesCourants({sourisS, sourisS});
                PerfAjouteSection(SectionPerf::BasculeSouris, tSou);
            } else if (EstSessionSecondaire(courant)
                       && (peripheriquesHorsContexte.souris || peripheriquesHorsContexte.pointeur)) {
                const std::uint64_t tSou = PerfHorloge();
                avant.peripheriques = LitPeripheriquesCourants();
                avant.aBasculeSouris = true;
                FixePeripheriquesCourants(peripheriquesHorsContexte);
                PerfAjouteSection(SectionPerf::BasculeSouris, tSou);
            }
        }
        PerfAjouteSection(SectionPerf::BasculeTotale, tTot);
    }
    sessionVisuelle = demande;
    return avant;
}


void QuitteContexteVisuel(const ContexteVisuelAnterieur& avant) {
    const bool changeCalques = ActiveLayerSlot() != avant.calquesSession;
    const bool basculeReelle = avant.aBasculeFabrique || avant.aBasculeStatiquesGeneriques
        || avant.aBasculeCarteStatique || avant.aBasculeConvertisseurs || changeCalques || avant.aBasculeSouris;
    const std::uint64_t tTot = basculeReelle ? PerfHorloge() : 0;
    if (avant.aBasculeFabrique && fabriquesEntites[0].references && EstSessionValide(avant.fabrique)
        && fabriquesEntites[avant.fabrique].references) {
        const std::uint64_t t0 = PerfHorloge();
        ChangeFabriqueEntites(avant.fabrique);
        PerfAjouteSection(SectionPerf::BasculeFabrique, t0);
    }
    if (avant.aBasculeStatiquesGeneriques && statiquesGeneriquesRefs[0] && EstSessionValide(avant.statiquesGeneriques)
        && statiquesGeneriquesRefs[avant.statiquesGeneriques]) {
        const std::uint64_t t0 = PerfHorloge();
        ChangeStatiquesGeneriques(avant.statiquesGeneriques);
        PerfAjouteSection(SectionPerf::BasculeStatiques, t0);
    }
    if (avant.aBasculeCarteStatique && parentsTuilesSessions) {
        const std::uint64_t t0 = PerfHorloge();
        ChangeEtatCarteStatique(avant.etatCarteStatique);
        PerfAjouteSection(SectionPerf::BasculeFabrique, t0);
    }
    if (avant.aBasculeConvertisseurs && convertisseursActeurs[0] && EstSessionValide(avant.convertisseurs)
        && convertisseursActeurs[avant.convertisseurs]) {
        const std::uint64_t t0 = PerfHorloge();
        ChangeConvertisseursActeurs(avant.convertisseurs);
        PerfAjouteSection(SectionPerf::BasculeFabrique, t0);
    }
    if (changeCalques) {
        const std::uint64_t t0 = PerfHorloge();
        BasculeCalquesVisuels(avant.calquesSession);
        PerfAjouteSection(SectionPerf::BasculeFabrique, t0);
    }
    const int cibleOptions = EstSessionSecondaire(avant.session) ? avant.session : 0;
    if (temoinsOptionsSynchronises && temoinsOptionsActifs != cibleOptions) {
        SynchroniseTemoinsOptions(cibleOptions);
    }
    if (avant.aBasculeSouris) {
        const std::uint64_t t0 = PerfHorloge();
        FixePeripheriquesCourants(avant.peripheriques);
        peripheriquesHorsContexte = avant.peripheriquesPhysiques;
        PerfAjouteSection(SectionPerf::BasculeSouris, t0);
    }
    if (tTot) PerfAjouteSection(SectionPerf::BasculeTotale, tTot);
    sessionVisuelle = avant.session;
}


void AppelleCycleVisuel(void* argument, void* compositeur, AppelSession appel, const void* original,
                        const void* methode) {
    const int session = SessionDuCompositeur(compositeur);
    const auto avant = EntreContexteVisuel(session, OrigineBascule::CycleCompositeur);
    const std::uint64_t tComp = (appel == AppelSession::CycleCompositeur && EstSessionValide(session)) ? PerfHorloge() : 0;
    __try {
        if (appel == AppelSession::CycleCompositeur) {
            Tick(compositeur);
            static bool journaliseB = false;
            if (EstSessionSecondaire(session) && !journaliseB) {
                journaliseB = true;
                LogVerbose("session=compositor_tick_active");
            }
        } else if (EstSessionSecondaire(session)) {
            static bool journaliseInit = false;
            if (!journaliseInit) {
                journaliseInit = true;
                LogVerbose("session=services_init_isolated");
            }
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(argument, methode);
    } __finally {
        if (tComp) {
            PerfAjouteSection(EstSessionSecondaire(session) ? SectionPerf::CompositeurB : SectionPerf::CompositeurA, tComp);
        }
        QuitteContexteVisuel(avant);
    }
}


void AppelEvenementVisuel(void* bus, std::uintptr_t suivant, void* message, AppelSession appel,
                         const void* original, const void* methode) {
    int session = SessionDuBusVisuel(bus);
    if (session != SESSION_INDETERMINEE && api.objectGetClass(bus) != apiInterface.classeBus) {
        session = SESSION_INDETERMINEE;
    }
    const std::uint64_t tLoc = (GetCurrentThreadId() == mainThread && PerfActif()) ? PerfHorloge() : 0;
    const auto avant = EntreContexteVisuel(session, OrigineBascule::EvenementLocal);
    __try {
        static bool journaliseB = false;
        if (EstSessionSecondaire(session) && !journaliseB) {
            journaliseB = true;
            LogVerbose("session=local_event_isolated");
        }
        if (appel == AppelSession::EvenementLocalType) {
            reinterpret_cast<void (*)(void*, std::uintptr_t, void*, const void*)>(original)(bus, suivant, message, methode);
        } else {
            reinterpret_cast<void (*)(void*, std::uintptr_t, const void*)>(original)(bus, suivant, methode);
        }
    } __finally {
        QuitteContexteVisuel(avant);
        if (tLoc) {
            void* evtObj = appel == AppelSession::EvenementLocalType ? message : reinterpret_cast<void*>(suivant);
            const char* nomEvt = evtObj ? api.classGetName(api.objectGetClass(evtObj)) : "?";
            PerfNoteOperationLente("local_evt", session, nomEvt, tLoc, 15);
        }
    }
}


void AppelMiseAJourCarte(void* controleur, const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !MondeSecondaireActif() || !apiMondePrete || !controleur) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(controleur, methode);
        return;
    }
    void* objet = apiMonde.objetComposant(controleur, nullptr);
    if (!vueApi.isAlive(objet, nullptr)) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(controleur, methode);
        return;
    }
    const int sScene = SessionDeScene(apiMonde.sceneObjet(objet, nullptr));
    const auto avant = EntreContexteVisuel(EstSessionSecondaire(sScene) ? sScene : 0, OrigineBascule::MiseAJourCarte);
    __try {
        static bool journaliseB = false;
        if (EstSessionSecondaire(sScene) && !journaliseB) {
            journaliseB = true;
            LogVerbose("entities=map_update_isolated");
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(controleur, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelModeArrierePlanCarte(void* receveur, const void* original, const void* methode) {
    // PreLoadMap waits for fadeComplete (+0x10). Complete the fade locally and preserve
    // the frame rate at +0x108. The original callbacks disable a process-wide renderer
    // feature and throttle every view.
    if (GetCurrentThreadId() == mainThread && MondeSecondaireActif() && receveur) {
        *reinterpret_cast<std::uint8_t*>(static_cast<char*>(receveur) + 0x10) = 1;
        void* chargeur = nullptr;
        std::memcpy(&chargeur, static_cast<const char*>(receveur) + 0x18, sizeof(chargeur));
        if (chargeur && apiCartePrete && api.objectGetClass(chargeur) == apiCarte.chargement.classe) {
            const int actuelle = vueApi.cadenceCible(nullptr);
            const int focus = SessionFenetrePremierPlan();
            if (EstSessionSecondaire(focus) && focus == dernierFocusCadence
                && !EstCadenceHorsFocusActive() && FrameRatePolicy::CanLearn(actuelle)) {
                vues[focus].cadenceActive = actuelle;
                vues[focus].cadenceActiveConnue = true;
                cadenceActiveUnity = actuelle;
                cadenceActiveUnityConnue = true;
            }
            const bool aCadenceVue = EstSessionSecondaire(focus) && vues[focus].cadenceActiveConnue;
            int cadence = aCadenceVue
                ? vues[focus].cadenceActive
                : (cadenceActiveUnityConnue ? cadenceActiveUnity : actuelle);
            if ((!aCadenceVue && !FrameRatePolicy::CanLearn(cadence)) || cadence == 0) cadence = -1;
            std::memcpy(static_cast<char*>(chargeur) + 0x108, &cadence, sizeof(cadence));
        }
        static bool journalise = false;
        if (!journalise) {
            journalise = true;
            LogVerbose("world=map_transition_non_blocking");
        }
        return;
    }
    reinterpret_cast<void (*)(void*, const void*)>(original)(receveur, methode);
}


void AppelAutomateCarte(void* automate, AppelSession appel, const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !MondeSecondaireActif() || !apiCartePrete || !apiMondePrete || !automate) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        return;
    }
    size_t offset = 0x18;
    if (appel == AppelSession::AutomateCarteEpf10) offset = 0x10;
    else if (appel == AppelSession::AutomateCarteUe28) offset = 0x28;
    void* proprietaire = nullptr;
    std::memcpy(&proprietaire, static_cast<const char*>(automate) + offset, sizeof(proprietaire));
    int session = SESSION_INDETERMINEE;
    if (proprietaire) {
        if (appel == AppelSession::AutomateCarteEpf18 || appel == AppelSession::AutomateCarteEpf10) {
            if (api.objectGetClass(proprietaire) == apiCarte.chargement.classe) {
                void* bus = nullptr;
                api.fieldGetValue(proprietaire, apiCarte.chargement.champBus, &bus);
                session = SessionDuBusVisuel(bus);
            }
        } else {
            for (int s = 0; s < MAX_SESSIONS; ++s) {
                if (rendusSessions[s].proprietaireCarte
                    && proprietaire == vueApi.target(rendusSessions[s].proprietaireCarte)) {
                    session = s;
                    break;
                }
            }
        }
    }
    const auto avant = EntreContexteVisuel(session);
    const int avantPreloadUe = sessionEnPreloadUe;
    if (appel == AppelSession::AutomateCarteUe28 && EstSessionValide(session)) {
        sessionEnPreloadUe = session;
    }
    // The map loader calls the map engine internally. Count only the outer MapLoad.
    static thread_local int profondeurMapLoad = 0;
    const bool compteMapLoad = EstSessionSecondaire(session) && profondeurMapLoad == 0;
    const auto mapLoadStart = compteMapLoad ? PerfHorloge() : 0;
    if (EstSessionSecondaire(session)) ++profondeurMapLoad;
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        if (EstSessionValide(session) && proprietaire
            && appel == AppelSession::AutomateCarteEpf18
            && api.objectGetClass(proprietaire) == apiCarte.chargement.classe
            && rendusSessions[session].proprietaireCarte) {
            void* rendu = nullptr;
            api.fieldGetValue(proprietaire, apiMonde.champRendu, &rendu);
            if (!rendu) {
                vueApi.release(rendusSessions[session].proprietaireCarte);
                rendusSessions[session].proprietaireCarte = nullptr;
                if (EstSessionSecondaire(session)) {
                    mondes[session].affiche = false;
                }
            }
        }
        if (EstSessionSecondaire(session)) {
            static bool journaliseB = false;
            if (!journaliseB) {
                journaliseB = true;
                LogVerbose("world=map_loader_isolated");
            }
            if (appel == AppelSession::AutomateCarteEpf18 || appel == AppelSession::AutomateCarteUe18) {
                mondes[session].couchesASynchroniser = true;
                PerfCompteSynchroCouches(OrigineSynchroCouches::AutomateCarte);
                mondes[session].prochainControle = 0;
            }
        }
        if (appel == AppelSession::AutomateCarteUe18 && !cartesUuDifferees.empty()) {
            PurgeCartesUuDiffereesEnAttente();
        }
    } __finally {
        sessionEnPreloadUe = avantPreloadUe;
        if (EstSessionSecondaire(session) && profondeurMapLoad > 0) --profondeurMapLoad;
        if (compteMapLoad) PerfAjouteSection(SectionPerf::MapLoad, mapLoadStart);
        QuitteContexteVisuel(avant);
    }
}


void AppelDistributionSouris(void* evenement, void* panneau, int identifiantPointeur, std::uintptr_t position,
                             AppelSession appel, const void* original, const void* methode) {
    const int sPanneau = (GetCurrentThreadId() == mainThread && panneau) ? SessionDuPanneau(panneau) : 0;
    const bool estSec = EstSessionSecondaire(sPanneau) && vues[sPanneau].window != nullptr;
    if (estSec && vues[sPanneau].identifiantPointeur > 0 && identifiantPointeur == 0) {
        const bool captureSouris = appel == AppelSession::DistributionSourisCapture
            && apiMondePrete && apiMonde.capturePointeur(panneau, 0, nullptr) != nullptr;
        if (!captureSouris) {
            identifiantPointeur = vues[sPanneau].identifiantPointeur;
            static bool journalise = false;
            if (!journalise) {
                journalise = true;
                LogVerbose("input=panel_pointer_routed");
            }
        }
    }
    const auto avant = estSec
        ? EntreContexteVisuel(sPanneau, OrigineBascule::PointeurUi)
        : ContexteVisuelAnterieur{sessionVisuelle, ActiveLayerSlot()};
    __try {
        reinterpret_cast<void (*)(void*, void*, int, std::uintptr_t, const void*)>(original)(
            evenement, panneau, identifiantPointeur, position, methode);
    } __finally {
        if (estSec) QuitteContexteVisuel(avant);
    }
}


void AppelActivationElementSol(void* element, const void* original, const void* methode) {
    reinterpret_cast<void (*)(void*, const void*)>(original)(element, methode);
    if (GetCurrentThreadId() != mainThread || !MondeSecondaireActif() || !apiMondePrete || !element) return;
    ApplyGroundLayer(apiMonde.objetComposant(element, nullptr));
}


void AppelAutomateFlecheBordure(void* automate, const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !MondeSecondaireActif() || !apiCartePrete || !automate) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        return;
    }
    void* frustum = nullptr;
    // Unboxed fbe.<LoadArrow>d__25 stores <>4__this at +0x10.
    std::memcpy(&frustum, static_cast<const char*>(automate) + 0x10, sizeof(frustum));
    int session = SESSION_INDETERMINEE;
    if (frustum && api.objectGetClass(frustum) == apiCarte.frustum.classe) {
        void* bus = nullptr;
        api.fieldGetValue(frustum, apiCarte.frustum.champBus, &bus);
        session = SessionDuBusVisuel(bus);
    }
    const auto avant = EntreContexteVisuel(session);
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        if (EstSessionSecondaire(session) && frustum && apiCarte.champFrustumFleche) {
            void* fleche = nullptr;
            api.fieldGetValue(frustum, apiCarte.champFrustumFleche, &fleche);
            if (vueApi.isAlive(fleche, nullptr)) {
                PlaceSceneVisual(session, apiMonde.objetComposant(fleche, nullptr));
            }
            mondes[session].couchesASynchroniser = true;
        }
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


int SessionDeSelectionCellules(void* selection) {
    if (!selection || !apiCartePrete || !apiInterfacePrete) return SESSION_INDETERMINEE;
    bool estSelection = false;
    for (void* typeSel = api.objectGetClass(selection); typeSel; typeSel = api.classGetParent(typeSel)) {
        if (typeSel == apiCarte.classeSelectionCellules) {
            estSelection = true;
            break;
        }
    }
    if (!estSelection) return SESSION_INDETERMINEE;
    void* rendu = nullptr;
    api.fieldGetValue(selection, apiCarte.champRenduSelection, &rendu);
    if (!rendu) return SESSION_INDETERMINEE;
    void* classe = api.objectGetClass(rendu);
    void* champCarte = nullptr;
    for (int profondeur = 0; classe && !champCarte && profondeur < 3; ++profondeur) {
        for (const auto& entree : apiCarte.rendusZones) {
            if (classe == entree.classe) {
                champCarte = entree.champCarte;
                break;
            }
        }
        if (!champCarte) classe = api.classGetParent(classe);
    }
    if (!champCarte) return SESSION_INDETERMINEE;
    void* carte = nullptr;
    api.fieldGetValue(rendu, champCarte, &carte);
    if (!carte || api.objectGetClass(carte) != apiCarte.chargement.classe) return SESSION_INDETERMINEE;
    void* bus = nullptr;
    api.fieldGetValue(carte, apiCarte.chargement.champBus, &bus);
    return SessionDuBusVisuel(bus);
}


void AppelAutomateCombat(void* automate, AppelSession appel, const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !MondeSecondaireActif() || !apiCartePrete || !automate) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        return;
    }
    int session = SESSION_INDETERMINEE;
    void* bus = nullptr;
    if (appel == AppelSession::AutomatePlacementCombat) {
        // fxp.<DelayPlacementDisplay>d__9 stores fxp at +0x10, then dwdp leads to fxq and dwdt to fmz.
        void* recepteur = nullptr;
        std::memcpy(&recepteur, static_cast<const char*>(automate) + 0x10, sizeof(recepteur));
        if (recepteur && api.objectGetClass(recepteur) == apiCarte.classePlacementReseau) {
            void* service = nullptr;
            api.fieldGetValue(recepteur, apiCarte.champServicePlacement, &service);
            if (service && api.objectGetClass(service) == apiCarte.classeServicePlacement) {
                api.fieldGetValue(service, apiCarte.champBusPlacement, &bus);
                session = SessionDuBusVisuel(bus);
            }
        }
    } else if (appel == AppelSession::AutomateCheminCombat) {
        // fwp.<RefreshPathNextFrame>d__111 stores fwp at +0x10. Its dvxa field points to fmz.
        void* service = nullptr;
        std::memcpy(&service, static_cast<const char*>(automate) + 0x10, sizeof(service));
        if (service && api.objectGetClass(service) == apiCarte.classeTourCombat) {
            api.fieldGetValue(service, apiCarte.champBusTourCombat, &bus);
            session = SessionDuBusVisuel(bus);
        }
    } else if (appel == AppelSession::AutomateDelaiCombat) {
        // fwu.fwt.<SetTimeout>b__0 stores its receiver at +0x18 and the dvyz action at +0x20.
        void* minuteur = nullptr;
        std::memcpy(&minuteur, static_cast<const char*>(automate) + 0x18, sizeof(minuteur));
        void* action = nullptr;
        if (minuteur) std::memcpy(&action, static_cast<const char*>(minuteur) + 0x20, sizeof(action));
        void* cible = nullptr;
        if (action) api.fieldGetValue(action, apiCarte.champCibleDelegue, &cible);
        if (cible) {
            void* classeCible = api.objectGetClass(cible);
            if (classeCible == apiCarte.classeTourCombat) {
                api.fieldGetValue(cible, apiCarte.champBusTourCombat, &bus);
            } else if (classeCible == apiCarte.classePrevisuCombat) {
                api.fieldGetValue(cible, apiCarte.champBusPrevisuCombat, &bus);
            } else if (classeCible == apiCarte.classeServicePlacement) {
                api.fieldGetValue(cible, apiCarte.champBusPlacement, &bus);
            } else if (classeCible == apiCarte.classeRepriseCombat) {
                api.fieldGetValue(cible, apiCarte.champBusRepriseCombat, &bus);
            }
            if (bus) session = SessionDuBusVisuel(bus);
        }
    } else if (appel == AppelSession::AutomateRepriseCombat) {
        // fxy.<>c.<<HandleFightResume>b__49_0>d stores fxy in Item1 of the tuple at +0x18.
        void* service = nullptr;
        std::memcpy(&service, static_cast<const char*>(automate) + 0x18, sizeof(service));
        if (service && api.objectGetClass(service) == apiCarte.classeRepriseCombat) {
            api.fieldGetValue(service, apiCarte.champBusRepriseCombat, &bus);
            session = SessionDuBusVisuel(bus);
        }
    } else {
        // The fzq listener and delayed stats update store the receiver at +0x10.
        // The OnEnable and OnDisable closures use +0x18.
        const size_t offset = appel == AppelSession::AutomatePrevisuCombat18 ? 0x18 : 0x10;
        void* service = nullptr;
        std::memcpy(&service, static_cast<const char*>(automate) + offset, sizeof(service));
        if (service && api.objectGetClass(service) == apiCarte.classePrevisuCombat) {
            api.fieldGetValue(service, apiCarte.champBusPrevisuCombat, &bus);
            session = SessionDuBusVisuel(bus);
        }
    }
    const auto avant = EntreContexteVisuel(session, OrigineBascule::Combat);
    __try {
        if (EstSessionSecondaire(session)) {
            if (appel == AppelSession::AutomatePlacementCombat && !placementCombatBObserve) {
                placementCombatBObserve = true;
                LogVerbose("combat=placement_isolated");
            } else if (appel == AppelSession::AutomateCheminCombat && !cheminCombatBObserve) {
                cheminCombatBObserve = true;
                LogVerbose("combat=path_isolated");
            } else if (appel == AppelSession::AutomateDelaiCombat && !delaiCombatBObserve) {
                delaiCombatBObserve = true;
                LogVerbose("combat=delay_isolated");
            } else if ((appel == AppelSession::AutomatePrevisuCombat || appel == AppelSession::AutomatePrevisuCombat18)
                       && !previsuCombatBObservee) {
                previsuCombatBObservee = true;
                LogVerbose("combat=spell_preview_isolated");
            }
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelAutomateSequenceurGph(void* automate, const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !MondeSecondaireActif() || !automate) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        return;
    }
    // Unboxed gph.<Run>d__5 stores <>4__this at +0x10.
    void* sequenceur = nullptr;
    std::memcpy(&sequenceur, static_cast<const char*>(automate) + 0x10, sizeof(sequenceur));
    int session = SESSION_INDETERMINEE;
    if (sequenceur) {
        bool auMoinsUn = false;
        for (int s = 1; s < MAX_SESSIONS; ++s) {
            if (!gphSecondaires[s]) continue;
            void* cibleS = vueApi.target(gphSecondaires[s]);
            if (!cibleS) continue;
            auMoinsUn = true;
            if (sequenceur == cibleS) {
                session = s;
                break;
            }
        }
        if (session == SESSION_INDETERMINEE && auMoinsUn) {
            session = 0;
        }
    }
    const auto avant = EntreContexteVisuel(session);
    __try {
        if (EstSessionSecondaire(session) && !sequenceurGphBObserve) {
            sequenceurGphBObserve = true;
            LogVerbose("combat=sequencer_isolated");
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelSelectionCellules(void* selection, void* cellules, AppelSession appel,
                            const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !MondeSecondaireActif() || !apiCartePrete || !apiMondePrete || !selection) {
        if (appel == AppelSession::RetraitSelectionCellules) {
            reinterpret_cast<void (*)(void*, void*, const void*)>(original)(selection, cellules, methode);
        } else {
            reinterpret_cast<void (*)(void*, const void*)>(original)(selection, methode);
        }
        return;
    }
    const std::uint64_t tSel = PerfHorloge();
    const auto avant = EntreContexteVisuel(SessionDeSelectionCellules(selection), OrigineBascule::SelectionCellules);
    // Area rendering inherits the callback's view context and defaults to the host outside it.
    const int session = EstSessionValide(sessionVisuelle) ? sessionVisuelle : 0;
    __try {
        if (appel == AppelSession::RetraitSelectionCellules) {
            reinterpret_cast<void (*)(void*, void*, const void*)>(original)(selection, cellules, methode);
        } else {
            reinterpret_cast<void (*)(void*, const void*)>(original)(selection, methode);
            if (session == 0) {
                // Batch placement and range changes until the host renders.
                tuilesCombatAASynchroniser = true;
            } else if (etatCarteStatiqueActif == session) {
                if (!selectionCellulesBObservee) {
                    selectionCellulesBObservee = true;
                    LogVerbose("combat=cell_selection_isolated");
                }
                void* parentTuiles = nullptr;
                pointeurApi.litStatique(apiCarte.champParentTuilesStatique, &parentTuiles);
                if (vueApi.isAlive(parentTuiles, nullptr)
                    && apiMonde.sceneObjet(parentTuiles, nullptr) != rendusSessions[session].scene) {
                    // ActivationElementSol already assigns each tile's layer. Only the root needs reparenting.
                    RattacheRacineCarte(session, parentTuiles);
                }
            }
        }
    } __finally {
        QuitteContexteVisuel(avant);
        PerfAjouteSection(SectionPerf::SelectionCellules, tSel);
    }
}


void AppelMiseAJourCombatInput(void* controleur, const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !MondeSecondaireActif() || !apiMondePrete || !controleur) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(controleur, methode);
        return;
    }
    void* objet = apiMonde.objetComposant(controleur, nullptr);
    if (!vueApi.isAlive(objet, nullptr)) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(controleur, methode);
        return;
    }
    const int sScene = SessionDeScene(apiMonde.sceneObjet(objet, nullptr));
    const auto avant = EntreContexteVisuel(EstSessionSecondaire(sScene) ? sScene : 0);
    __try {
        static bool journaliseB = false;
        if (EstSessionSecondaire(sScene) && !journaliseB) {
            journaliseB = true;
            LogVerbose("combat=input_checker_isolated");
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(controleur, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelDemarreRegenVieHh(void* service, std::uint32_t taux, const void* original, const void* methode) {
    // Record the owner of hh before DoHpRegen starts so each continuation can restore its context.
    if (GetCurrentThreadId() == mainThread && service && EstSessionSecondaire(sessionVisuelle)) {
        const int s = sessionVisuelle;
        if (!regenVieHhSessions[s] || vueApi.target(regenVieHhSessions[s]) != service) {
            if (regenVieHhSessions[s]) vueApi.release(regenVieHhSessions[s]);
            regenVieHhSessions[s] = vueApi.keepWeak(service, false);
        }
    }
    reinterpret_cast<void (*)(void*, std::uint32_t, const void*)>(original)(service, taux, methode);
}


void AppelAutomateRegenVieHh(void* automate, const void* original, const void* methode) {
    // DoHpRegen resumes outside the view context after UniTask.Delay. The unboxed
    // receiver at +0x18 identifies the session for the static health callback hh.dcpg.
    int session = SESSION_INDETERMINEE;
    if (GetCurrentThreadId() == mainThread && MondeSecondaireActif() && automate) {
        void* service = nullptr;
        std::memcpy(&service, static_cast<const char*>(automate) + 0x18, sizeof(service));
        if (service) {
            for (int s = 1; s < MAX_SESSIONS; ++s) {
                if (regenVieHhSessions[s] && vueApi.target(regenVieHhSessions[s]) == service) {
                    session = s;
                    break;
                }
            }
        }
    }
    const auto avant = EntreContexteVisuel(session);
    __try {
        if (EstSessionSecondaire(session) && !regenVieHhBObservee) {
            regenVieHhBObservee = true;
            LogVerbose("ui=hp_regen_isolated");
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelAutomateEntites(void* automate, AppelSession appel, const void* original, const void* methode) {
    // Map and actor tasks resume on PlayerLoopRunner outside the view context.
    // Restore the owner before reading CachedDataService or creating entities in the active scene.
    int session = SESSION_INDETERMINEE;
    if (GetCurrentThreadId() == mainThread && MondeSecondaireActif() && apiFabriqueEntitesPrete && automate) {
        size_t offset = 0x20;
        if (appel == AppelSession::AutomateEntitesEuz10 || appel == AppelSession::AutomateEntitesEvh10) {
            offset = 0x10;
        } else if (appel == AppelSession::AutomateEntitesEvh28) {
            offset = 0x28;
        }
        const bool estEvh = appel == AppelSession::AutomateEntitesEvh20
            || appel == AppelSession::AutomateEntitesEvh10
            || appel == AppelSession::AutomateEntitesEvh28;
        void* proprietaire = nullptr;
        std::memcpy(&proprietaire, static_cast<const char*>(automate) + offset, sizeof(proprietaire));
        if (proprietaire) {
            void* service = proprietaire;
            if (!estEvh) {
                service = nullptr;
                api.fieldGetValue(proprietaire, apiFabriqueEntites.champServicePopulation, &service);
            }
            if (service) {
                const int s = SessionProprietaireSecondaire(service, apiFabriqueEntites.champBusPopulation);
                session = EstSessionSecondaire(s) ? s : 0;
            }
        }
    }
    static thread_local int profondeurEntPop = 0;
    const bool compteEnt = GetCurrentThreadId() == mainThread && profondeurEntPop == 0;
    const std::uint64_t tEnt = compteEnt ? PerfHorloge() : 0;
    if (GetCurrentThreadId() == mainThread) ++profondeurEntPop;
    const auto avant = EntreContexteVisuel(session);
    __try {
        if (EstSessionSecondaire(session) && !automateEntitesBObserve) {
            automateEntitesBObserve = true;
            LogVerbose("entities=population_task_isolated");
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
    } __finally {
        QuitteContexteVisuel(avant);
        if (GetCurrentThreadId() == mainThread && profondeurEntPop > 0) --profondeurEntPop;
        if (compteEnt) PerfAjouteSection(SectionPerf::EntPop, tEnt);
    }
}


void AppelTransitionCarteEpa(void* service, std::uintptr_t arg, AppelSession appel,
                             const void* original, const void* methode) {
    if (GetCurrentThreadId() != mainThread || !MondeSecondaireActif() || !apiCartePrete || !apiMondePrete || !service) {
        if (appel == AppelSession::TransitionCarteEpa1) {
            reinterpret_cast<void (*)(void*, const void*)>(original)(service, methode);
        } else {
            reinterpret_cast<void (*)(void*, std::uintptr_t, const void*)>(original)(service, arg, methode);
        }
        return;
    }
    int session = SESSION_INDETERMINEE;
    if (api.objectGetClass(service) == apiCarte.classeTransitionEpa) {
        void* cameraService = nullptr;
        api.fieldGetValue(service, apiCarte.champCameraTransitionEpa, &cameraService);
        if (cameraService) {
            bool auMoinsUn = false;
            for (int s = 1; s < MAX_SESSIONS; ++s) {
                if (!eowSecondaires[s]) continue;
                void* eowS = vueApi.target(eowSecondaires[s]);
                if (!eowS) continue;
                auMoinsUn = true;
                if (cameraService == eowS) {
                    session = s;
                    break;
                }
            }
            if (session == SESSION_INDETERMINEE && auMoinsUn) {
                session = 0;
            }
        }
    }
    const auto avant = EntreContexteVisuel(session);
    __try {
        if (appel == AppelSession::TransitionCarteEpa1) {
            reinterpret_cast<void (*)(void*, const void*)>(original)(service, methode);
        } else {
            reinterpret_cast<void (*)(void*, std::uintptr_t, const void*)>(original)(service, arg, methode);
        }
        if (EstSessionSecondaire(session) && api.objectGetClass(service) == apiCarte.classeTransitionEpa) {
            void* transition = nullptr;
            api.fieldGetValue(service, apiCarte.champObjetTransitionEpa, &transition);
            if (vueApi.isAlive(transition, nullptr)) {
                void* obj = apiMonde.objetComposant(transition, nullptr);
                if (PlaceSceneVisual(session, obj) && !transitionCarteEpaBObservee) {
                    transitionCarteEpaBObservee = true;
                    LogVerbose("world=map_transition_visual_isolated");
                }
            }
        }
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelResetEntitesEvh(void* service, const void* original, const void* methode) {
    // evh.Reset leaves aggression tasks alive across map changes. Cancel dqus (+0x238)
    // and dquu (+0x248) and clear the tracked monsters in dqut (+0x240).
    int s = SESSION_INDETERMINEE;
    if (GetCurrentThreadId() == mainThread && apiFabriqueEntitesPrete && service) {
        const int sec = SessionProprietaireSecondaire(service, apiFabriqueEntites.champBusPopulation);
        s = EstSessionSecondaire(sec) ? sec : 0;
    }
    const auto avant = EntreContexteVisuel(s);
    __try {
        if (GetCurrentThreadId() == mainThread && service && viewBindings.initialized && apiMondePrete) {
            if (viewBindings.champDqusEvh && viewBindings.champDqusEntries && viewBindings.champDqusCount
                && viewBindings.tailleEntreeDqus > 0 && viewBindings.cancelCts) {
                void* dict = nullptr;
                api.fieldGetValue(service, viewBindings.champDqusEvh, &dict);
                if (dict) {
                    void* entries = nullptr;
                    std::int32_t count = 0;
                    api.fieldGetValue(dict, viewBindings.champDqusEntries, &entries);
                    api.fieldGetValue(dict, viewBindings.champDqusCount, &count);
                    if (entries && count > 0) {
                        const std::uint32_t cap = apiMonde.tailleTableau(entries);
                        const std::uint32_t limite = (static_cast<std::uint32_t>(count) < cap)
                            ? static_cast<std::uint32_t>(count) : cap;
                        const char* base = static_cast<const char*>(entries) + apiMonde.enteteTableau();
                        for (std::uint32_t i = 0; i < limite; ++i) {
                            const char* e = base + static_cast<size_t>(i) * static_cast<size_t>(viewBindings.tailleEntreeDqus);
                            std::int32_t hash = -1;
                            std::memcpy(&hash, e + viewBindings.offsetHashDqus, sizeof(hash));
                            if (hash < 0) continue;
                            void* cts = nullptr;
                            std::memcpy(&cts, e + viewBindings.offsetValueDqus, sizeof(cts));
                            if (cts) viewBindings.cancelCts(cts, nullptr);
                        }
                    }
                    if (viewBindings.methodeDqusClear && pointeurApiPret) {
                        void* exc = nullptr;
                        pointeurApi.appelle(viewBindings.methodeDqusClear, dict, nullptr, &exc);
                    }
                }
            }
            if (viewBindings.champDquuEvh && viewBindings.cancelCts) {
                void* cts = nullptr;
                api.fieldGetValue(service, viewBindings.champDquuEvh, &cts);
                if (cts) {
                    viewBindings.cancelCts(cts, nullptr);
                    apiAmorcage.ecritReference(service, viewBindings.champDquuEvh, nullptr);
                }
            }
            if (viewBindings.champDqutEvh && viewBindings.methodeDqutClear && pointeurApiPret) {
                void* col = nullptr;
                api.fieldGetValue(service, viewBindings.champDqutEvh, &col);
                if (col) {
                    void* exc = nullptr;
                    pointeurApi.appelle(viewBindings.methodeDqutClear, col, nullptr, &exc);
                }
            }
            if (!resetAggroEvhObserve) {
                resetAggroEvhObserve = true;
                LogVerbose("entities=aggro_reset_active");
            }
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(service, methode);
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelAutomateApparitionJoueurFdn(void* automate, const void* original, const void* methode) {
    // UniTask.WaitUntil resumes outside the view context. The initial spawn effect
    // (look 3440) would otherwise appear in the host scene.
    int session = SESSION_INDETERMINEE;
    void* service = nullptr;
    if (GetCurrentThreadId() == mainThread && MondeSecondaireActif() && apiInterfacePrete && automate) {
        std::memcpy(&service, static_cast<const char*>(automate) + 0x10, sizeof(service));
        if (service) {
            void* bus = ReferenceField(service, api.objectGetClass(service), symbols::World_MapVfxBusField);
            if (bus) session = SessionDuBusVisuel(bus);
        }
    }
    const auto avant = EntreContexteVisuel(session);
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(automate, methode);
        if (EstSessionSecondaire(session) && mondes[session].cree) {
            RattacheRacinesEntitesSession(session);
            if (service) {
                void* vfx = ReferenceField(service, api.objectGetClass(service), symbols::World_MapVfxObjectField);
                PlaceSceneVisual(session, vfx ? ObjetDeLEntite(vfx) : nullptr);
            }
            mondes[session].couchesASynchroniser = true;
            mondes[session].prochainControle = 0;
            static bool journaliseFdn = false;
            if (!journaliseFdn) {
                journaliseFdn = true;
                LogVerbose("entities=initial_spawn_vfx_isolated");
            }
        }
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


std::uintptr_t AppelEffetSortEal(void* parametres, void* contexte, const void* original, const void* methode) {
    // Return the factory's SerialSequencer. It owns the animation and cleanup steps
    // that remove the effect from its cell.
    void* resultat = reinterpret_cast<void* (*)(void*, void*, const void*)>(original)(parametres, contexte, methode);
    if (GetCurrentThreadId() == mainThread && EstSessionSecondaire(sessionVisuelle) && mondes[sessionVisuelle].cree) {
        const int s = sessionVisuelle;
        RattacheRacinesEntitesSession(s);
        mondes[s].couchesASynchroniser = true;
        mondes[s].prochainControle = 0;
        SynchroniseCouchesScenes(s);
    }
    return reinterpret_cast<std::uintptr_t>(resultat);
}


#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
