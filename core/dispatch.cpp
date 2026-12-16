#include "runtime/runtime_state.h"
#include "runtime/native_exception.h"
#include "runtime/file_check.h"
#include "runtime/sentry_neutralizer.h"
#include "audio/audio_bindings.h"
#include "audio/audio_fmod.h"
#include "presentation/view_state.h"
#include "presentation/renderers/d3d11_presenter.h"
#include "presentation/render_target.h"
#include "presentation/win32_view.h"
#include "sessions/session_state.h"
#include "sessions/session_cleanup_policy.h"
#include "sessions/ui_state.h"
#include "sessions/options_state.h"
#include "world/map_state.h"
#include "world/world_state.h"
#include "world/animator_pool.h"
#include "world/skin_deferral.h"
#include <client_symbols_generated.h>
#include <cstdio>
#include <cstring>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

std::uintptr_t AppelOriginal(AppelSession appel, void* argument, std::uintptr_t suivant,
                             const void* original, const void* methode) {
    switch (appel) {
    case AppelSession::Existe:
    case AppelSession::Ouverte:
        return reinterpret_cast<bool (*)(const void*)>(original)(methode);
    case AppelSession::Deconnexion:
    case AppelSession::EchecComposition:
    case AppelSession::InitialiseLocalisation:
        reinterpret_cast<void (*)(const void*)>(original)(methode);
        return 0;
    case AppelSession::LanceChargementDefinitions:
        reinterpret_cast<void (*)(int, const void*)>(original)(static_cast<int>(reinterpret_cast<std::uintptr_t>(argument)), methode);
        return 0;
    case AppelSession::ConstruitChat:
        reinterpret_cast<void (*)(void*, const void*)>(original)(argument, methode);
        return 0;
    case AppelSession::EcranChargement:
        return reinterpret_cast<std::uintptr_t (*)(const void*)>(original)(methode);
    case AppelSession::Jeton:
    case AppelSession::JetonChat:
        return reinterpret_cast<std::uintptr_t (*)(void*, int, const void*)>(original)(argument, static_cast<int>(suivant), methode);
    case AppelSession::Reglage:
    case AppelSession::ChangerLangue:
        return reinterpret_cast<std::uintptr_t (*)(void*, std::uintptr_t, const void*)>(original)(argument, suivant, methode);
    default:
        return reinterpret_cast<std::uintptr_t (*)(void*, const void*)>(original)(argument, methode);
    }
}


std::uintptr_t AppelAvecSession(void* argument, std::uintptr_t suivant, void* proprietaire, AppelSession appel,
                                const void* original, const void* methode, void* progression) {
    switch (appel) {
    case AppelSession::FileCheckFileExists:
        return FileCheckFileExists(argument, original, methode);
    case AppelSession::CycleCompositeur:
    case AppelSession::InitialiseSessionVisuelle:
        AppelleCycleVisuel(argument, appel == AppelSession::CycleCompositeur ? argument : proprietaire, appel, original, methode);
        return 0;
    case AppelSession::EvenementLocal:
    case AppelSession::EvenementLocalType:
        AppelEvenementVisuel(argument, suivant, progression, appel, original, methode);
        return 0;
    case AppelSession::EvenementReseau:
        AppelEvenementReseau(argument, reinterpret_cast<void*>(suivant), progression,
                             proprietaire, const_cast<void*>(methode), original);
        return 0;
    case AppelSession::MiseAJourCarte:
        AppelMiseAJourCarte(argument, original, methode);
        return 0;
    case AppelSession::InitialiseConvertisseursActeurs:
    case AppelSession::CreeInfoActeurType:
    case AppelSession::ConvertitActeurCarte:
    case AppelSession::EnregistreRegistreConvertisseur:
        return AppelConvertisseursActeurs(argument, suivant, progression, appel, original, methode);
    case AppelSession::FocusApplicationCompositeur:
        AppelFocusApplicationCompositeur(argument, static_cast<std::uint8_t>(suivant) != 0, original, methode);
        return 0;
    case AppelSession::ModeArrierePlanCarte:
        AppelModeArrierePlanCarte(argument, original, methode);
        return 0;
    case AppelSession::DistributionSourisCapture:
    case AppelSession::DistributionSourisPanneau:
        AppelDistributionSouris(argument, reinterpret_cast<void*>(suivant),
                                static_cast<int>(reinterpret_cast<std::uintptr_t>(progression)),
                                reinterpret_cast<std::uintptr_t>(proprietaire), appel, original, methode);
        return 0;
    case AppelSession::DocumentUiStatique:
        if (EstSessionSecondaire(sessionVisuelle)) {
            if (const auto* sessionCourante = sessionsPubliees[sessionVisuelle].load(std::memory_order_acquire);
                sessionCourante && InstanceVivante(sessionCourante->documentB, apiSession.classeDocument)) {
                return reinterpret_cast<std::uintptr_t>(sessionCourante->documentB);
            }
        }
        return reinterpret_cast<std::uintptr_t (*)(const void*)>(original)(methode);
    case AppelSession::RacineUiStatique:
        if (EstSessionSecondaire(sessionVisuelle) && apiMondePrete) {
            if (const auto* sessionCourante = sessionsPubliees[sessionVisuelle].load(std::memory_order_acquire);
                sessionCourante && InstanceVivante(sessionCourante->documentB, apiSession.classeDocument)) {
                if (void* racine = apiMonde.racineDocument(sessionCourante->documentB, nullptr)) {
                    static bool journalise = false;
                    if (!journalise) {
                        journalise = true;
                        LogVerbose("ui=static_root_isolated");
                    }
                    return reinterpret_cast<std::uintptr_t>(racine);
                }
            }
        }
        {
            static bool horsContextePq = false;
            SignaleAppelHorsContexte("sprite_cache", horsContextePq);
        }
        return reinterpret_cast<std::uintptr_t (*)(const void*)>(original)(methode);
    case AppelSession::AutomateCarteEpf18:
    case AppelSession::AutomateCarteEpf10:
    case AppelSession::AutomateCarteUe18:
    case AppelSession::AutomateCarteUe28:
        AppelAutomateCarte(argument, appel, original, methode);
        return 0;
    case AppelSession::MiseAJourCombatInput:
        AppelMiseAJourCombatInput(argument, original, methode);
        return 0;
    case AppelSession::FocusAudioApplication:
        AppelFocusAudioApplication(argument, static_cast<std::uint8_t>(suivant) != 0, original, methode);
        return 0;
    case AppelSession::ConteneurPoolDontDestroy:
        if (EstSessionSecondaire(sessionVisuelle) && mondes[sessionVisuelle].cree
            && GetCurrentThreadId() == mainThread
            && argument && InstanceVivante(argument, apiAmorcage.classeObjet)) {
            RattacheRacineCarte(sessionVisuelle, argument);
            static bool journalisePool = false;
            if (!journalisePool) {
                journalisePool = true;
                LogVerbose("world=pool_container_isolated");
            }
            return 0;
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(argument, methode);
        return 0;
    case AppelSession::SondeExceptionUnity:
        AppelSondeExceptionUnity(argument, reinterpret_cast<void*>(suivant), progression, original, methode);
        return 0;
    case AppelSession::PositionSourisLegacy:
        if (EstSessionSecondaire(sessionVisuelle) && argument && GetCurrentThreadId() == mainThread) {
            Coordonnees3 pos{};
            if (PositionFenetreSession(sessionVisuelle, pos)) {
                *static_cast<Coordonnees3*>(argument) = pos;
            } else {
                *static_cast<Coordonnees3*>(argument) = {-1.0f, -1.0f, 0.0f};
            }
            return reinterpret_cast<std::uintptr_t>(argument);
        }
        return reinterpret_cast<std::uintptr_t (*)(void*, const void*)>(original)(argument, methode);
    case AppelSession::ActivationElementSol:
        AppelActivationElementSol(argument, original, methode);
        return 0;
    case AppelSession::AutomateFlecheBordure:
        AppelAutomateFlecheBordure(argument, original, methode);
        return 0;
    case AppelSession::AutomatePopupQuantitePosition:
    case AppelSession::AutomatePopupQuantiteFocus:
        AppelAutomatePopupQuantite(argument, appel == AppelSession::AutomatePopupQuantitePosition, original, methode);
        return 0;
    case AppelSession::AutomatePrevisuCombat:
    case AppelSession::AutomatePrevisuCombat18:
    case AppelSession::AutomatePlacementCombat:
    case AppelSession::AutomateCheminCombat:
    case AppelSession::AutomateDelaiCombat:
    case AppelSession::AutomateRepriseCombat:
        AppelAutomateCombat(argument, appel, original, methode);
        return 0;
    case AppelSession::CreationSequenceurGph: {
        reinterpret_cast<void (*)(void*, const void*)>(original)(argument, methode);
        if (argument && GetCurrentThreadId() == mainThread) {
            const int s = EstSessionSecondaire(sessionVisuelle) ? sessionVisuelle
                : (proprietaire ? CompteDuRegistreServices(proprietaire) : 0);
            if (EstSessionSecondaire(s)) {
                if (gphSecondaires[s]) vueApi.release(gphSecondaires[s]);
                gphSecondaires[s] = vueApi.keepWeak(argument, false);
                LogVerbose("combat=sequencer_registered");
            }
        }
        return 0;
    }
    case AppelSession::AutomateSequenceurGph:
        AppelAutomateSequenceurGph(argument, original, methode);
        return 0;
    case AppelSession::MiseAJourSelectionCellules:
    case AppelSession::RetraitSelectionCellules:
        AppelSelectionCellules(argument, reinterpret_cast<void*>(suivant), appel, original, methode);
        return 0;
    case AppelSession::RacineDragAndDrop:
        return AppelRacineDragAndDrop(proprietaire, original, methode);
    case AppelSession::RacineMenuContextuel:
        return AppelRacineMenuContextuel(proprietaire, original, methode);
    case AppelSession::StorageFooterCursor: {
        auto position = reinterpret_cast<std::uintptr_t>(argument);
        if (GetCurrentThreadId() == mainThread && EstSessionSecondaire(sessionVisuelle)
            && vues[sessionVisuelle].hasFrame) {
            // Moving onto the transfer arrow leaves the item grid. Its MouseLeave handler
            // needs the window cursor even though map input parks Mouse.current offscreen.
            Coordonnees3 cursor{};
            const Coordonnees2 screenPosition = PositionFenetreSession(sessionVisuelle, cursor)
                ? Coordonnees2{cursor.x, cursor.y} : Coordonnees2{-1.0f, -1.0f};
            static_assert(sizeof(position) == sizeof(screenPosition));
            std::memcpy(&position, &screenPosition, sizeof(position));
        }
        return reinterpret_cast<std::uintptr_t (*)(std::uintptr_t, std::uintptr_t, const void*)>(original)(
            position, suivant, methode);
    }
    case AppelSession::AutomateDragCarteUi:
        AppelAutomateDragCarteUi(argument, original, methode);
        return 0;
    case AppelSession::AutomateColorPicker:
        AppelAutomateColorPicker(argument, original, methode);
        return 0;
    case AppelSession::AutomateFocusMenuContextuel:
        AppelAutomateFocusMenuContextuel(argument, original, methode);
        return 0;
    case AppelSession::AutomateViePersonnage:
    case AppelSession::AutomateInfobulleCours:
    case AppelSession::AutomatePageBoutique:
    case AppelSession::AutomateOngletOptions10:
    case AppelSession::AutomateOngletOptions18:
        AppelAutomateVue(argument, appel, original, methode);
        return 0;
    case AppelSession::SauvegardeConteneursOptions:
        AppelSauvegardeOptions(argument, (suivant & 0xFF) != 0, original, methode);
        return 0;
    case AppelSession::SauvegardeConteneurOptionsJson:
        AppelSauvegardeConteneurOptionsJson(argument, original, methode);
        return 0;
    case AppelSession::GardeCurseurDofus0:
    case AppelSession::GardeCurseurDofus1:
    case AppelSession::GardeCurseurDofus2:
        AppelGardeCurseurDofus(reinterpret_cast<std::uintptr_t>(argument), suivant, appel, original, methode);
        return 0;
    case AppelSession::FpsChargementCarteErf:
        AppelFpsChargementCarteErf(static_cast<int>(reinterpret_cast<std::uintptr_t>(argument)), original, methode);
        return 0;
    case AppelSession::AutomateAttenteJetonRelogin:
        AppelAutomateAttenteJetonRelogin(argument, original, methode);
        return 0;
    case AppelSession::ConstructeurEcranAuthBdc:
        AppelConstructeurEcranAuthBdc(
            argument,
            (suivant & 0xFF) != 0,
            (reinterpret_cast<std::uintptr_t>(progression) & 0xFF) != 0,
            original,
            methode);
        return 0;
    case AppelSession::AjouteElementCarteUi:
        AppelAjouteElementCarteUi(argument, reinterpret_cast<void*>(suivant), original, methode);
        return 0;
    case AppelSession::RafraichitMarqueursCarteUi:
        AppelRafraichitMarqueursCarteUi(argument, (suivant & 0xFF) != 0, original, methode);
        return 0;
    case AppelSession::IgnoreReordonnancementCacheLru: {
        // Core.Localization.Utils.LRUCache declares m_recentAccesses as LinkedList<LinkedListNode<CacheItem>>,
        // so TryGetValue calls Remove(T) (O(N) LinkedList.Find) + AddLast(T) (heap allocation) on every lookup.
        // Skipping the reorder keeps m_recentAccesses and m_cache in 1-to-1 bijection (FIFO eviction) in O(1).
        static std::atomic<bool> journalise{false};
        if (!journalise.exchange(true, std::memory_order_relaxed)) {
            LogVerbose("lru_cache=o1_reorder_active");
        }
        return 0;
    }
    case AppelSession::NotifieChangementPeripheriqueEntree:
        AppelNotifieChangementPeripheriqueEntree(argument, static_cast<int>(suivant), original, methode);
        return 0;
    case AppelSession::AfficheMinimapCarteUi:
        AppelAfficheMinimapCarteUi(argument, (suivant & 0xFF) != 0, original, methode);
        return 0;
    case AppelSession::AfficheBanniereMinimap:
        AppelAfficheBanniereMinimap(argument, reinterpret_cast<void*>(suivant), original, methode);
        return 0;
    case AppelSession::DemarreRegenVieHh:
        AppelDemarreRegenVieHh(argument, static_cast<std::uint32_t>(suivant), original, methode);
        return 0;
    case AppelSession::AutomateRegenVieHh:
        AppelAutomateRegenVieHh(argument, original, methode);
        return 0;
    case AppelSession::AutomateEntitesEuz10:
    case AppelSession::AutomateEntitesEuz20:
    case AppelSession::AutomateEntitesEvh20:
    case AppelSession::AutomateEntitesEvh10:
    case AppelSession::AutomateEntitesEvh28:
        AppelAutomateEntites(argument, appel, original, methode);
        return 0;
    case AppelSession::InitAudioManager:
        return AppelInitAudioManager(argument, reinterpret_cast<void*>(suivant), original, methode);
    case AppelSession::AutomateAudioInitEzn:
        AppelAutomateAudioInitEzn(argument, original, methode);
        return 0;
    case AppelSession::AutomateAudioMenuEzn:
        AppelAutomateAudioMenuEzn(argument, original, methode);
        return 0;
    case AppelSession::AppliqueVolumesAudioEzn:
        AppelAppliqueVolumesAudioEzn(argument, original, methode);
        return 0;
    case AppelSession::JoueMusiqueAudioEzn:
        AppelJoueMusiqueAudioEzn(argument, reinterpret_cast<void*>(suivant), false, original, methode);
        return 0;
    case AppelSession::JoueAmbianceAudioEzn:
        AppelJoueMusiqueAudioEzn(argument, reinterpret_cast<void*>(suivant), true, original, methode);
        return 0;
    case AppelSession::PlayMusicInnerEzn:
        AppelJouePisteAudioEzn(argument, reinterpret_cast<void*>(suivant), false, original, methode);
        return 0;
    case AppelSession::PlayAmbInnerEzn:
        AppelJouePisteAudioEzn(argument, reinterpret_cast<void*>(suivant), true, original, methode);
        return 0;
    case AppelSession::ReleaseMusicInstanceAudio:
        return AppelLibereMusiqueAudio(reinterpret_cast<std::uintptr_t>(argument), original, methode);
    case AppelSession::SonsCarteAudioEzn:
        AppelSonsCarteAudioEzn(argument, reinterpret_cast<void*>(suivant), original, methode);
        return 0;
    case AppelSession::SonsPositionAudioEzn:
        AppelSonsPositionAudioEzn(argument, reinterpret_cast<void*>(suivant), progression, original, methode);
        return 0;
    case AppelSession::AutomateSonEventEzn:
        AppelAutomateSonEventEzn(argument, original, methode);
        return 0;
    case AppelSession::JoueSonEventBbsz:
        return AppelJoueSonEventBbsz(argument, reinterpret_cast<void*>(suivant), progression, proprietaire,
                                     original, methode);
    case AppelSession::ResetEntitesEvh:
        AppelResetEntitesEvh(argument, original, methode);
        return 0;
    case AppelSession::ResetIconesEwm:
        AppelResetIconesEwm(argument, original, methode);
        return 0;
    case AppelSession::CreeConteneurIconeEntite:
        return AppelCreeConteneurIconeEntite(argument, original, methode);
    case AppelSession::AutomateModeCreatureExt:
    case AppelSession::AutomateModeCreatureExt18:
    case AppelSession::AutomateZoomCreatureExq:
    case AppelSession::AutomateCacheCombatFxw10:
    case AppelSession::AutomateCacheCombatFxw18:
    case AppelSession::AutomateInfobulleCombatFyu:
    case AppelSession::AutomateSpellListUpdate:
    case AppelSession::AutomateZoneDeplacementCombat:
        AppelAutomateServiceBus(argument, appel, original, methode);
        return 0;
    case AppelSession::AutomateEtapePortageCombat:
        AppelAutomateEtapePortageCombat(argument, original, methode);
        return 0;
    case AppelSession::AppliqueSkinsAnime:
        AppelAppliqueSkinsAnime(argument, original, methode);
        return 0;
    case AppelSession::AutomateApplySkinList:
        AppelAutomateApplySkinList(argument, original, methode);
        return 0;
    case AppelSession::AjouteSkinAnimator2D:
        AppelAjouteSkinAnimator2D(argument, reinterpret_cast<void*>(suivant), original, methode);
        return 0;
    case AppelSession::PrepareInfobulleManipulateur:
        AppelPrepareInfobulleManipulateur(argument, original, methode);
        return 0;
    case AppelSession::EcritOptionJson:
        AppelEcritOptionJson(argument, suivant, original, methode);
        return 0;
    case AppelSession::InfobulleBanniereTimer:
        AppelInfobulleBanniereTimer(argument, original, methode);
        return 0;
    case AppelSession::AutomateAudioInitEzn10:
        AppelAutomateAudioInitEzn10(argument, original, methode);
        return 0;
    case AppelSession::PauseAudioApplication:
        AppelPauseAudioApplication(argument, (suivant & 0xFF) != 0, original, methode);
        return 0;
    case AppelSession::AutoMuteAudioInactif:
        AppelAutoMuteAudioInactif((reinterpret_cast<std::uintptr_t>(argument) & 0xFF) != 0, original, methode);
        return 0;
    case AppelSession::VolumeGlobalAudioEzn:
        AppelVolumeGlobalAudioEzn(argument, reinterpret_cast<void*>(suivant), original, methode);
        return 0;
    case AppelSession::AudioMasterEyo:
        AppelAudioMasterEyo(argument, original, methode);
        return 0;
    case AppelSession::AutomateSonAnimeEzn:
        AppelAutomateSonAnimeEzn(argument, original, methode);
        return 0;
    case AppelSession::AutomateApparitionJoueurFdn:
        AppelAutomateApparitionJoueurFdn(argument, original, methode);
        return 0;
    case AppelSession::UrlVideoPartagee:
        AppelUrlVideoPartagee(argument, reinterpret_cast<void*>(suivant), original, methode);
        return 0;
    case AppelSession::ArretJeuOptions:
        AppelArretJeuOptions(argument, original, methode);
        return 0;
    case AppelSession::InitOngletOptions:
        AppelInitOngletOptions(argument, (suivant & 0xFF) != 0,
                               (reinterpret_cast<std::uintptr_t>(progression) & 0xFF) != 0,
                               static_cast<int>(reinterpret_cast<std::uintptr_t>(proprietaire)),
                               original, methode);
        return 0;
    case AppelSession::EffetSortEal:
        return AppelEffetSortEal(argument, reinterpret_cast<void*>(suivant), original, methode);
    case AppelSession::ConstruitHandlerEub:
    case AppelSession::ConstruitHandlerHttp:
    case AppelSession::ConstruitAccountApiEou:
        return AppelHttpCompte(argument, suivant, proprietaire, appel, original, methode, progression);
    case AppelSession::RequeteWebPartagee:
        return AppelRequeteWebPartagee(argument, original, methode);
    case AppelSession::TransitionCarteEpa1:
    case AppelSession::TransitionCarteEpa2:
        AppelTransitionCarteEpa(argument, suivant, appel, original, methode);
        return 0;
    case AppelSession::FlouPanneau:
        AppelFlouPanneau(argument, original, methode);
        return 0;
    case AppelSession::FenetreSessionHwnd:
        return AppelFenetreSessionHwnd(original, methode);
    case AppelSession::TitreFenetreEyb:
        AppelTitreFenetreEyb(argument, reinterpret_cast<void*>(suivant), original, methode);
        return 0;
    case AppelSession::AutomateIconeFenetreEyb:
        AppelAutomateIconeFenetreEyb(argument, original, methode);
        return 0;
    case AppelSession::UuReleaseEnsemble:
        AppelUuReleaseEnsemble(static_cast<int>(reinterpret_cast<std::uintptr_t>(argument)), original, methode);
        return 0;
    case AppelSession::UuReleaseCarte:
        AppelUuReleaseCarte(static_cast<int>(reinterpret_cast<std::uintptr_t>(argument)),
                            reinterpret_cast<void*>(suivant), original, methode);
        return 0;
    case AppelSession::MhyNettoieDefinitions:
        return AppelMhyNettoyage(true, original, methode);
    case AppelSession::MhyNettoieSkins:
        return AppelMhyNettoyage(false, original, methode);
    case AppelSession::MhyLibereAssetVivant:
        AppelMhyLibereAssetVivant(argument, original, methode);
        return 0;
    case AppelSession::RafraichitSlotUi:
        AppelRafraichitSlotUi(argument, original, methode);
        return 0;
    case AppelSession::DemarreIconesEntites:
        AppelDemarreIconesEntites(argument, original, methode);
        return 0;
    case AppelSession::CreeIconeEntite:
        return AppelCreeIconeEntite(argument, reinterpret_cast<void*>(suivant), progression, original, methode);
    case AppelSession::DetruitTextureCarteUe:
        AppelDetruitTextureCarteUe(argument, (suivant & 0xFF) != 0, original, methode);
        return 0;
    case AppelSession::CreationServiceTextesExu: {
        reinterpret_cast<void (*)(void*, const void*)>(original)(argument, methode);
        if (apiCartePrete && argument && GetCurrentThreadId() == mainThread) {
            const int s = EstSessionSecondaire(sessionVisuelle) ? sessionVisuelle
                : (proprietaire ? CompteDuRegistreServices(proprietaire) : 0);
            if (EstSessionSecondaire(s)) {
                if (exuSecondaires[s]) vueApi.release(exuSecondaires[s]);
                exuSecondaires[s] = vueApi.keepWeak(argument, false);
                LogVerbose("world=floating_text_service_registered");
            }
        }
        return 0;
    }
    case AppelSession::InitialiseServiceTextesExu:
        AppelInitialiseServiceTextesExu(argument, original, methode);
        return 0;
    case AppelSession::MetAJourPostProcess:
        AppelMetAJourPostProcess(argument, original, methode);
        return 0;
    case AppelSession::GardeTexturesGlobalesTu:
        AppelGardeTexturesGlobalesTu(argument, proprietaire, original, methode);
        return 0;
    case AppelSession::RecupereTexteFlottantExu:
        return AppelRecupereTexteFlottantExu(argument, original, methode);
    case AppelSession::AjouteComposantTexteStyle:
        AppelAjouteComposantTexteStyle(argument, original, methode);
        return 0;
    case AppelSession::ResetConsoleDebugEob:
        AppelResetConsoleDebugEob(argument, original, methode);
        return 0;
    case AppelSession::AutomateReseauGzk10:
    case AppelSession::AutomateReseauGzk18:
    case AppelSession::TraiteFileReseauGzk:
        AppelAutomateReseauGzk(argument, appel, original, methode);
        return 0;
    case AppelSession::PrevisuCombatThreadPrincipal:
        if (EstSessionSecondaire(sessionVisuelle) && mondes[sessionVisuelle].cree
            && GetCurrentThreadId() == mainThread) {
            if (!previsuThreadPrincipalBObserve) {
                previsuThreadPrincipalBObserve = true;
                LogVerbose("combat=preview_scoped");
            }
            return 1;
        }
        return reinterpret_cast<bool (*)(void*, const void*)>(original)(argument, methode);
    case AppelSession::VisibiliteEntite:
    case AppelSession::DeplacementEntite:
        return AppelAvecFabriqueEntite(argument, suivant, appel, original, methode);
    case AppelSession::CameraDeSession:
        if (EstSessionSecondaire(sessionVisuelle)) {
            return reinterpret_cast<std::uintptr_t>(amorcages[sessionVisuelle].cameraB);
        }
        {
            static bool horsContexteCamera = false;
            SignaleAppelHorsContexte("camera_main", horsContexteCamera);
        }
        return reinterpret_cast<std::uintptr_t (*)(const void*)>(original)(methode);
    case AppelSession::ObjetInterfaceDeSession:
        if (EstSessionSecondaire(sessionVisuelle) && amorcages[sessionVisuelle].objetInterface && argument
            && apiAmorcage.chainesEgales(argument, apiAmorcage.tagInterfacePrimaire(nullptr), nullptr)) {
            return reinterpret_cast<std::uintptr_t>(amorcages[sessionVisuelle].objetInterface);
        }
        return reinterpret_cast<std::uintptr_t (*)(void*, const void*)>(original)(argument, methode);
    case AppelSession::FocusDeSession:
        if (EstSessionSecondaire(sessionVisuelle) && vues[sessionVisuelle].window) {
            return GetForegroundWindow() == vues[sessionVisuelle].window;
        }
        return reinterpret_cast<bool (*)(const void*)>(original)(methode);
    case AppelSession::ZoneEcranDeSession:
    case AppelSession::LargeurEcranDeSession:
    case AppelSession::HauteurEcranDeSession: {
        if (EstSessionSecondaire(sessionVisuelle)) {
            const auto zone = ZoneRenduSession(sessionVisuelle);
            if (zone.largeur > 0.0f && zone.hauteur > 0.0f) {
                if (appel == AppelSession::ZoneEcranDeSession) {
                    *static_cast<RectangleUnity*>(argument) = zone;
                    return reinterpret_cast<std::uintptr_t>(argument);
                }
                return static_cast<std::uintptr_t>(appel == AppelSession::LargeurEcranDeSession ? zone.largeur : zone.hauteur);
            }
        }
        if (appel == AppelSession::ZoneEcranDeSession) {
            return reinterpret_cast<std::uintptr_t (*)(void*, const void*)>(original)(argument, methode);
        }
        return static_cast<std::uintptr_t>(reinterpret_cast<int (*)(const void*)>(original)(methode));
    }
    case AppelSession::LitSourisGrille:
    case AppelSession::LitSourisCurseur:
        AppelSourisCarte(argument, suivant, appel, original, methode);
        return 0;
    case AppelSession::InitialiseRenduEntites:
    case AppelSession::PeupleCarte:
        AppelRenduEntites(argument, reinterpret_cast<void*>(suivant), appel, original, methode);
        return 0;
    case AppelSession::PrepareInteractionCarte:
        PrepareInteractionAvecParent(argument, original, methode);
        return 0;
    case AppelSession::AjouteEntiteCarte:
        if (reinterpret_cast<bool (*)(void*, void*, const void*)>(original)(argument, reinterpret_cast<void*>(suivant), methode)) {
            void* entite = reinterpret_cast<void*>(suivant);
            RattacheEntiteSession(entite, proprietaire);
            if (MondeSecondaireActif() && apiFabriqueEntitesPrete && GetCurrentThreadId() == mainThread && proprietaire
                && SessionProprietaireSecondaire(proprietaire, apiFabriqueEntites.champBusPopulation) == 0) {
                if (void* objet = ObjetDeLEntite(entite); vueApi.isAlive(objet, nullptr)) {
                    const bool dansSec = EstSessionSecondaire(SessionDeScene(apiMonde.sceneObjet(objet, nullptr)));
                    bool& journalise = dansSec ? acteurAPresentDansBObserve : creationActeurAObservee;
                    if (!journalise) {
                        journalise = true;
                        LogVerbose(dansSec ? "entities=actor_registered_secondary"
                                           : "entities=actor_registered_primary");
                    }
                }
            }
            return true;
        }
        return false;
    case AppelSession::EntiteExistanteCarte:
        return reinterpret_cast<std::uintptr_t>(GardeEntiteDeLaSession(argument, proprietaire));
    case AppelSession::ExceptionPopulationEntite:
        if (MondeSecondaireActif() && proprietaire && GetCurrentThreadId() == mainThread) {
            // At this point exx has neither created nor registered an entity.
            if (suivant == symbols::Entities_PopulationNoEntitySite && populationEntiteEnCours && populationEntiteEnCours->service == proprietaire) {
                populationEntiteEnCours->apparenceAbsente = true;
            }
            const int s = SessionProprietaireSecondaire(proprietaire, apiFabriqueEntites.champBusPopulation);
            const bool pourSec = EstSessionSecondaire(s);
            const int idx = EstSessionValide(s) ? s : 0;
            if (!exceptionPopulationObservee[idx]) {
                exceptionPopulationObservee[idx] = true;
                Log(pourSec ? "entities=population_interrupted scope=secondary" : "entities=population_interrupted scope=primary");
                char message[100]{};
                _snprintf_s(message, sizeof(message), _TRUNCATE, "entities=missing_dependency scope=%s site=0x%08x",
                            pourSec ? "secondary" : "primary", static_cast<unsigned>(suivant));
                Log(message);
            }
        }
        reinterpret_cast<void (*)()>(original)();
        return 0;
    case AppelSession::ResoutApparenceEntite:
        return reinterpret_cast<std::uintptr_t>(ResoutApparenceAvecCache(argument, reinterpret_cast<void*>(suivant), original, methode));
    case AppelSession::ConstruitEntite:
    case AppelSession::ConstruitApparenceEntite:
        return reinterpret_cast<std::uintptr_t>(ConstruitAvecFabrique(argument, suivant, proprietaire, progression, appel, original, methode));
    case AppelSession::ChargeVue:
        ChargeVueAvecCalque(argument, reinterpret_cast<void*>(suivant), original, methode);
        return 0;
    case AppelSession::RacineEntreesJoueur: {
        const int s = proprietaire ? SessionProprietaireSecondaire(proprietaire, apiClavier.champBus) : 0;
        if (EstSessionSecondaire(s) && mondes[s].cree) {
            apiMonde.deplaceObjet(argument, rendusSessions[s].scene, nullptr);
            LogVerbose("input=root_attached_to_scene");
        } else {
            reinterpret_cast<void (*)(void*, const void*)>(original)(argument, methode);
        }
        return 0;
    }
    case AppelSession::RaccourcisJoueur: {
        const DWORD threadUnity = mainThread.load(std::memory_order_acquire);
        const bool surThreadUnity = apiClavierPrete && proprietaire && (!threadUnity || GetCurrentThreadId() == threadUnity);
        const int s = surThreadUnity ? SessionProprietaireSecondaire(proprietaire, apiClavier.champBus) : 0;
        const bool pourSec = EstSessionSecondaire(s);
        if (pourSec) {
            LibereClavier(s, true);
            apiClavier.basculeAutomatique(argument, true, nullptr);
        }
        reinterpret_cast<void (*)(void*, void*, const void*)>(original)(argument, reinterpret_cast<void*>(suivant), methode);
        if (surThreadUnity && InstanceVivante(argument, apiClavier.classeLecteur)) {
            void*& handle = pourSec ? claviers[s].lecteurB : lecteurEntreesA;
            if (!handle || vueApi.target(handle) != argument) {
                if (handle) vueApi.release(handle);
                handle = vueApi.keepWeak(argument, false);
            }
            if (pourSec && (!claviers[s].serviceB || vueApi.target(claviers[s].serviceB) != proprietaire)) {
                if (claviers[s].serviceB) vueApi.release(claviers[s].serviceB);
                claviers[s].serviceB = vueApi.keepWeak(proprietaire, false);
            }
        }
        return 0;
    }
    case AppelSession::ValideInventaire: {
        const bool valide = reinterpret_cast<bool (*)(void*, bool, bool, const void*)>(original)(argument,
            static_cast<std::uint8_t>(suivant) != 0,
            static_cast<std::uint8_t>(reinterpret_cast<std::uintptr_t>(progression)) != 0, methode);
        if (valide && EstSessionSecondaire(traiteToucheDeSession) && proprietaire
            && claviers[traiteToucheDeSession].serviceB) {
            auto& clv = claviers[traiteToucheDeSession];
            void* service = ReferenceField(proprietaire, api.objectGetClass(proprietaire), "m_inputEventsService");
            void* serviceS = vueApi.target(clv.serviceB);
            const bool dansS = serviceS && service == serviceS;
            if (!clv.journaliseInventaire) {
                clv.journaliseInventaire = true;
                LogVerbose(dansS ? "input=inventory_shortcut_accepted"
                                 : "input=inventory_shortcut_filtered");
            }
            return dansS;
        }
        return valide;
    }
    case AppelSession::RecycleEntite:
        RecycleEntiteAvecFabrique(argument, original, methode);
        return 0;
    case AppelSession::RayonPanneauNatif:
        if (!EcarteRayonPanneauNatif(argument)) {
            reinterpret_cast<void (*)(void*, void*, void*, const void*)>(original)(
                argument, reinterpret_cast<void*>(suivant), progression, methode);
        }
        return 0;
    case AppelSession::ChargeConteneursOptions:
        return AppelChargeConteneursOptions(argument, static_cast<int>(suivant), original, methode);
    case AppelSession::VerifieOptionChargee:
        if (const int s = SessionDeOption(argument); EstSessionSecondaire(s)) {
            unsigned portee = 0;
            std::memcpy(&portee, static_cast<const char*>(argument) + OFFSET_PORTEE_OPTION, sizeof(portee));
            if (!optionBObservee) {
                optionBObservee = true;
                LogVerbose("options=per_instance_read");
            }
            auto* opt = OptionsDeSession(s);
            return opt && portee < std::size(opt->chargees) && opt->chargees[portee] != 0;
        }
        return reinterpret_cast<bool (*)(void*, const void*)>(original)(argument, methode);
    case AppelSession::ActiveVue:
        ActiveVueAvecParent(argument, original, methode);
        return 0;
    case AppelSession::DessinePanneauHorsEcran:
        // Each secondary camera draws its panel after the world pass.
        if (GetCurrentThreadId() != mainThread || !EstSessionSecondaire(SessionDuPanneau(argument))) {
            reinterpret_cast<void (*)(void*, bool, const void*)>(original)(argument, suivant != 0, methode);
        }
        return 0;
    case AppelSession::RendPileCamera:
        AppelRenduCamera(argument, reinterpret_cast<void*>(suivant), reinterpret_cast<std::uintptr_t>(progression) != 0,
                       original, methode);
        return 0;
    case AppelSession::SceneActiveDeSession:
        if (EstSessionSecondaire(sessionVisuelle) && mondes[sessionVisuelle].cree
            && SceneDisponible(rendusSessions[sessionVisuelle].scene)) {
            mondes[sessionVisuelle].couchesASynchroniser = true;
            PerfCompteSynchroCouches(OrigineSynchroCouches::SceneActive);
            return static_cast<std::uintptr_t>(static_cast<std::uint32_t>(rendusSessions[sessionVisuelle].scene));
        }
        return static_cast<std::uintptr_t>(static_cast<std::uint32_t>(
            reinterpret_cast<SceneUnity (*)(const void*)>(original)(methode)));
    case AppelSession::ParentTuilesCarte:
        reinterpret_cast<void (*)(void*, std::uintptr_t, const void*)>(original)(argument, suivant, methode);
        if (MondeSecondaireActif() && apiCartePrete && GetCurrentThreadId() == mainThread && proprietaire) {
            const int s = SessionDuServiceCarte(apiCarte.chargement, proprietaire);
            if (EstSessionSecondaire(s) && mondes[s].cree) {
                RattacheRacineCarte(s, argument);
                if (!parentTuilesBObserve) {
                    parentTuilesBObserve = true;
                    LogVerbose("world=tile_parent_isolated");
                }
            }
        }
        return 0;
    case AppelSession::MasqueMondeSession:
    case AppelSession::FrustumCarteSession: {
        void* objet = nullptr;
        if (argument && apiMondePrete && GetCurrentThreadId() == mainThread) {
            objet = api.objectGetClass(argument) == apiAmorcage.classeObjet
                ? argument : apiMonde.objetComposant(argument, nullptr);
        }
        const auto& service = appel == AppelSession::MasqueMondeSession ? apiCarte.masqueMonde : apiCarte.frustum;
        const int s = (MondeSecondaireActif() && apiCartePrete && objet) ? SessionDuServiceCarte(service, proprietaire) : 0;
        if (EstSessionSecondaire(s) && mondes[s].cree) {
            RattacheRacineCarte(s, objet);
            if (appel == AppelSession::FrustumCarteSession) {
                if (fbeSecondaires[s]) vueApi.release(fbeSecondaires[s]);
                fbeSecondaires[s] = vueApi.keepWeak(proprietaire, false);
            }
            if (!conteneursCarteBObserves) {
                conteneursCarteBObserves = true;
                LogVerbose("world=map_containers_isolated");
            }
            return 0;
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(argument, methode);
        return 0;
    }
    case AppelSession::CreationServiceCameraEow: {
        reinterpret_cast<void (*)(void*, const void*)>(original)(argument, methode);
        if (apiCartePrete && argument && GetCurrentThreadId() == mainThread) {
            const int s = EstSessionSecondaire(sessionVisuelle) ? sessionVisuelle
                : (proprietaire ? CompteDuRegistreServices(proprietaire) : 0);
            if (EstSessionSecondaire(s)) {
                if (eowSecondaires[s]) vueApi.release(eowSecondaires[s]);
                eowSecondaires[s] = vueApi.keepWeak(argument, false);
                LogVerbose("map=camera_service_registered");
            }
        }
        return 0;
    }
    case AppelSession::CameraPrefabEow: {
        const int masque = reinterpret_cast<int (*)(void*, const void*)>(original)(argument, methode);
        if (apiCartePrete && apiMondePrete && GetCurrentThreadId() == mainThread && proprietaire) {
            int sTrouvee = 0;
            for (int s = 1; s < MAX_SESSIONS; ++s) {
                if (eowSecondaires[s] && proprietaire == vueApi.target(eowSecondaires[s])) {
                    sTrouvee = s;
                    break;
                }
            }
            if (EstSessionSecondaire(sTrouvee)
                && InstanceVivante(amorcages[sTrouvee].cameraB, vueApi.cameraClass)
                && InstanceVivante(argument, vueApi.cameraClass) && argument != amorcages[sTrouvee].cameraB) {
                void* cameraS = amorcages[sTrouvee].cameraB;
                // Point the camera service at the rendered camera after copying the prefab settings.
                // Zoom, movement and ScreenToWorldPoint must all use the same transform.
                CopyCameraPose(argument, cameraS);
                const int masqueS = MasqueCoucheSession(sTrouvee);
                ConfigureViewCamera(sTrouvee, argument, cameraS, amorcages[sTrouvee].texture);
                MaintientSceneCamera(rendusSessions[sTrouvee], cameraS);
                apiMonde.affecteMasqueCamera(cameraS, masqueS, nullptr);
                apiAmorcage.ecritReference(proprietaire, apiCarte.champCameraEow, cameraS);
                // CopyFrom can replace the viewport even when the target size is unchanged.
                vues[sTrouvee].viewportPending = true;
                if (void* objPrefab = apiMonde.objetComposant(argument, nullptr); vueApi.isAlive(objPrefab, nullptr)) {
                    apiAmorcage.activeObjet(objPrefab, false, nullptr);
                    vueApi.detruitObjet(objPrefab, nullptr);
                }
                if (!cameraEowUnifiee[sTrouvee]) {
                    cameraEowUnifiee[sTrouvee] = true;
                    LogVerbose("map=camera_service_unified");
                }
                return static_cast<std::uintptr_t>(static_cast<std::uint32_t>(masqueS));
            }
        }
        return static_cast<std::uintptr_t>(static_cast<std::uint32_t>(masque));
    }
    case AppelSession::ParametresPrefab:
        reinterpret_cast<void (*)(void*, void*, bool, const void*)>(original)(
            argument, ParentPrefab(reinterpret_cast<void*>(suivant)),
            reinterpret_cast<std::uintptr_t>(progression) != 0, methode);
        return 0;
    case AppelSession::CreeInstancePrefab:
        return CreePrefabVue(static_cast<ParametresInstance*>(argument), reinterpret_cast<void*>(suivant), original, methode);
    case AppelSession::ParametresPrefabPosition:
        reinterpret_cast<void (*)(void*, void*, void*, void*, const void*)>(original)(
            argument, reinterpret_cast<void*>(suivant), progression, ParentPrefab(proprietaire), methode);
        return 0;
    default:
        break;
    }
    if (appel >= AppelSession::RacineCalques && appel <= AppelSession::CalqueRacineVue) {
        return AppelInterface(appel, argument, proprietaire, original, methode);
    }
    if (appel == AppelSession::OuvreLiaisonDepuisSource || appel == AppelSession::ValideParametresLiaison) {
        return AppelParametresLiaison(argument, proprietaire, appel, original, methode);
    }
    if (appel >= AppelSession::CreeConfigurationPublique && appel <= AppelSession::LitConfigurationPublique) {
        return AppelConfiguration(argument, proprietaire, appel, original, methode);
    }
    if (appel >= AppelSession::IdentifiantCompte && appel <= AppelSession::IdentifiantChatCompte) {
        return AppelCompte(argument, suivant, proprietaire, appel, original, methode, progression);
    }
    if ((appel >= AppelSession::CameraServiceCarte && appel <= AppelSession::AppuiDroitCarte)
        || appel == AppelSession::MaintienCarte || appel == AppelSession::RelacheCarte
        || appel == AppelSession::RelacheDroitCarte) {
        return AppelMonde(argument, suivant, proprietaire, appel, original, methode, progression);
    }
    if (appel == AppelSession::EchecInitialisationCompositeur) {
        reinterpret_cast<void (*)(void*, int, void*, const void*)>(original)(
            argument, static_cast<int>(suivant), progression, methode);
        if (proprietaire && GetCurrentThreadId() == mainThread) {
            for (int s = 1; s < MAX_SESSIONS; ++s) {
                if (proprietaire == amorcages[s].compositeur && amorcages[s].etat == EtatAmorcage::Composition) {
                    amorcages[s].etat = EtatAmorcage::AArreter;
                    Log("session=services_init_failed");
                    break;
                }
            }
        }
        return 0;
    }
    if (appel == AppelSession::CreeEcranChargement || appel == AppelSession::EchecComposition) {
        int sComp = 0;
        if (proprietaire && GetCurrentThreadId() == mainThread) {
            for (int s = 1; s < MAX_SESSIONS; ++s) {
                if (proprietaire == amorcages[s].compositeur) {
                    sComp = s;
                    break;
                }
            }
        }
        const bool secondaire = EstSessionSecondaire(sComp);
        if (appel == AppelSession::CreeEcranChargement) {
            if (secondaire) {
                bool raccorde = false;
                __try {
                    raccorde = RaccordeCompositeurSecondaire(sComp, proprietaire, progression);
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                    Log("session=attach_exception");
                }
                if (!raccorde) {
                    amorcages[sComp].etat = EtatAmorcage::AArreter;
                    // Stop composition before the launcher service falls back to the first account's connection.
                    apiAmorcage.leveException(vueApi.target(amorcages[sComp].referenceErreur));
                    return 0;
                }
            }
            reinterpret_cast<void (*)(void*, std::uintptr_t, void*, const void*)>(original)(
                argument, suivant, progression, methode);
            return 0;
        }
        if (secondaire) {
            // Compose retains its failure result until the next tick stops the session.
            amorcages[sComp].etat = EtatAmorcage::AArreter;
            Log("session=composition_failed");
            return 0;
        }
        return AppelOriginal(appel, argument, suivant, original, methode);
    }
    if (appel == AppelSession::RacineChargement && racineChargementCourante) {
        return reinterpret_cast<std::uintptr_t>(racineChargementCourante);
    }
    if ((appel == AppelSession::ConstruitChat || appel == AppelSession::FournisseurChat) && apiSessionPrete && proprietaire) {
        void* bus = nullptr;
        if (api.objectGetClass(proprietaire) == apiSession.classeServiceChat) {
            api.fieldGetValue(proprietaire, apiSession.champBusChat, &bus);
        }
        const int compte = CompteDuBus(bus);
        const int precedent = compteChatConstruction;
        compteChatConstruction = compte;
        std::uintptr_t resultat = 0;
        __try {
            resultat = AppelOriginal(appel, argument, suivant, original, methode);
        } __finally {
            compteChatConstruction = precedent;
        }
        if (appel == AppelSession::ConstruitChat && contextesComptesDemandes) {
            RattacheReseauChat(argument, compte);
        }
        if (EstSessionSecondaire(compte)) {
            if (const auto* sess = sessionsPubliees[compte].load(std::memory_order_acquire);
                sess && bus == sess->bus) {
                void* fournisseur = reinterpret_cast<void*>(resultat);
                if (appel == AppelSession::ConstruitChat) api.fieldGetValue(argument, apiSession.champFournisseurChat, &fournisseur);
                AssocieFournisseurChat(fournisseur, compte);
            }
        }
        return resultat;
    }
    if (!proprietaire) {
        return AppelOriginal(appel, argument, suivant, original, methode);
    }
    if (appel == AppelSession::ChargeDefinitions
        || appel == AppelSession::InitialiseLocalisation
        || appel == AppelSession::LanceChargementDefinitions) {
        for (int s = 1; s < MAX_SESSIONS; ++s) {
            const auto* sess = sessionsPubliees[s].load(std::memory_order_acquire);
            if (sess && proprietaire == sess->compositeur) {
                // The host has already loaded the shared DataCenter and localization dictionaries.
                if (appel == AppelSession::ChargeDefinitions) {
                    *static_cast<TacheZaap*>(argument) = {};
                    return reinterpret_cast<std::uintptr_t>(argument);
                }
                return 0;
            }
        }
        if (appel == AppelSession::LanceChargementDefinitions && original) {
            static const void* fnPrechargeDataCenter = nullptr;
            static const void* methodePrechargeDataCenter = nullptr;
            if (!fnPrechargeDataCenter) {
                fnPrechargeDataCenter = original;
                methodePrechargeDataCenter = methode;
                // Tick can preload FromCharacterSelectionToGame during character selection.
                extern const void* gFnPrechargeDataCenterPhase;
                extern const void* gMethodePrechargeDataCenterPhase;
                gFnPrechargeDataCenterPhase = fnPrechargeDataCenter;
                gMethodePrechargeDataCenterPhase = methodePrechargeDataCenter;
            }
        }
        return AppelOriginal(appel, argument, suivant, original, methode);
    }
    if (appel == AppelSession::JetonChat) {
        if (chatSansProprietaire.load(std::memory_order_acquire)) {
            // Completed UniTask<ApiToken> with a null result (3.7.14.18).
            std::memset(argument, 0, 24);
            return reinterpret_cast<std::uintptr_t>(argument);
        }
        const int sChat = SessionFournisseurChat(proprietaire);
        if (EstSessionSecondaire(sChat)) {
            if (const auto* sess = sessionsPubliees[sChat].load(std::memory_order_acquire)) {
                return reinterpret_cast<std::uintptr_t>(apiSession.jeton(argument, sess->lien, static_cast<int>(suivant), nullptr));
            }
        }
        return AppelOriginal(appel, argument, suivant, original, methode);
    }
    if (appel == AppelSession::EcranChargement) {
        for (int s = 1; s < MAX_SESSIONS; ++s) {
            const auto* sess = sessionsPubliees[s].load(std::memory_order_acquire);
            if (sess && sess->bus == proprietaire) {
                const auto fonction = reinterpret_cast<void* (*)(const void*)>(original);
                return reinterpret_cast<std::uintptr_t>(EcranAvecRacine(fonction, methode, sess->racine));
            }
        }
        return AppelOriginal(appel, argument, suivant, original, methode);
    }
    if (!apiSessionPrete || api.objectGetClass(proprietaire) != apiSession.classeSecondaireConnexion) {
        return AppelOriginal(appel, argument, suivant, original, methode);
    }
    void* bus = nullptr;
    api.fieldGetValue(proprietaire, apiSession.champBusConnexion, &bus);
    int sMatch = 0;
    const SessionSecondaire* session = nullptr;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        const auto* candidate = sessionsPubliees[s].load(std::memory_order_acquire);
        if (candidate && candidate->bus == bus) {
            sMatch = s;
            session = candidate;
            break;
        }
    }
    if (!session) {
        return AppelOriginal(appel, argument, suivant, original, methode);
    }
    void* lien = session->lien;
    // IL2CPP returns UniTask through a caller-owned buffer on Windows x64.
    // Preserve its size and use the result from this connection.
    switch (appel) {
    case AppelSession::Existe:
        return true;
    case AppelSession::Ouverte:
        return apiSession.lienOuvert(lien, nullptr);
    case AppelSession::Connexion:
        if (void* erreur = erreursSessionFermee[sMatch].load(std::memory_order_acquire)) {
            apiAmorcage.leveException(erreur);
            return 0;
        }
        if (apiSession.lienOuvert(lien, nullptr)) {
            // UniTask.CompletedTask has neither a source object nor a pending token.
            std::memset(argument, 0, 16);
            return reinterpret_cast<std::uintptr_t>(argument);
        }
        return reinterpret_cast<std::uintptr_t>(apiSession.ouvreLien(argument, lien, nullptr));
    case AppelSession::Deconnexion:
        apiSession.fermeLien(lien, nullptr);
        return 0;
    case AppelSession::Jeton:
        return reinterpret_cast<std::uintptr_t>(apiSession.jeton(argument, lien, static_cast<int>(suivant), nullptr));
    case AppelSession::Reglage:
        return reinterpret_cast<std::uintptr_t>(apiSession.reglage(argument, lien, reinterpret_cast<void*>(suivant), nullptr));
    case AppelSession::ChangerLangue:
        return reinterpret_cast<std::uintptr_t>(apiSession.changeLangue(argument, lien, reinterpret_cast<void*>(suivant), nullptr));
    case AppelSession::Identite:
        return reinterpret_cast<std::uintptr_t>(apiSession.identite(argument, lien, nullptr));
    case AppelSession::Langue:
        return reinterpret_cast<std::uintptr_t>(apiSession.langue(argument, lien, nullptr));
    case AppelSession::MiseAJour:
        return reinterpret_cast<std::uintptr_t>(apiSession.miseAJour(argument, lien, nullptr));
    default:
        return AppelOriginal(appel, argument, suivant, original, methode);
    }
}

#endif // DOFUS_SHARED_ENGINE

void Start(HMODULE game, OptionsSecondaires* options) {
    if (ready) {
        return;
    }
    OpenJournal();
    ConfigureBoehmMaxHeapExpansion(game);
    if (!vehHandle) vehHandle = AddVectoredExceptionHandler(0, DiagnosticCrashVeh);
    if (!BindApi(game)) {
        Log("runtime=il2cpp_api_incomplete");
        return;
    }
    void* domain = api.domainGet();
    if (!domain) {
        Log("runtime=domain_unavailable");
        return;
    }
    size_t count = 0;
    const void** assemblies = api.domainGetAssemblies(domain, &count);
    const bool compositorFound = assemblies && FindClass("Core.Engine.Compositor", "Compositor");
    char message[192]{};
    _snprintf_s(message, sizeof(message), _TRUNCATE,
                 "runtime=initialized assemblies=%zu compositor=%s", count,
                 compositorFound ? "found" : "missing");
    Log(message);
#ifdef DOFUS_SHARED_ENGINE
    optionsSecondaires = options;
    if (HoteUnityNeutre()) PrepareSurfaceHoteUnity();
    vueApiReady = BindVueApi(game);
    pointeurApiPret = vueApiReady && LiePointeurApi(game);
    apiSessionPrete = pointeurApiPret && LieApiSession();
    apiAmorcagePrete = apiSessionPrete && LieApiAmorcage(game);
    apiInterfacePrete = apiAmorcagePrete && optionsSecondaires && LieApiInterface(game);
    apiCartePrete = apiAmorcagePrete && LieApiCarte(game);
    apiMondePrete = apiCartePrete && LieApiMonde(game);
    apiInstancesVuesPrete = apiMondePrete && optionsSecondaires && LieApiInstancesVues(game);
    apiEtatOptionsPrete = apiInterfacePrete && LieApiEtatOptions(game);
    apiCompositionVuePrete = apiInstancesVuesPrete && LieApiCompositionVue(game);
    apiFabriqueEntitesPrete = apiCompositionVuePrete && apiEtatOptionsPrete && LieApiFabriqueEntites(game);
    apiStatiquesGeneriquesPrete = apiFabriqueEntitesPrete && LieApiStatiquesGeneriques(game);
    reprisePopulationPrete = apiFabriqueEntitesPrete && LieReprisePopulation();
    apiClavierPrete = apiMondePrete && LieApiClavier(game);
    apiSourisPrete = apiClavierPrete && LieApiSouris(game);
    apiAudioPrete = apiFabriqueEntitesPrete && LieApiAudio(game);
    const bool animatorPoolPrete = LieApiPoolAnimator2D(game);
    const bool skinsDifferesPrets = LieApiSkinsDifferes(game);
    const bool contextesLus = apiAmorcagePrete && ChargeContextesComptes();
    apiComptesPrete = apiMondePrete && LieApiComptes(game) && contextesLus;
    {
        struct ApiCheck { const char* name; bool ok; };
        const ApiCheck checks[]{
            {"view", vueApiReady}, {"pointer", pointeurApiPret}, {"session", apiSessionPrete},
            {"bootstrap", apiAmorcagePrete}, {"ui", apiInterfacePrete}, {"map", apiCartePrete},
            {"world", apiMondePrete}, {"view_instances", apiInstancesVuesPrete}, {"options", apiEtatOptionsPrete},
            {"view_composition", apiCompositionVuePrete}, {"entities", apiFabriqueEntitesPrete},
            {"statics", apiStatiquesGeneriquesPrete}, {"deferred_pop", reprisePopulationPrete},
            {"keyboard", apiClavierPrete}, {"mouse", apiSourisPrete}, {"audio", apiAudioPrete},
            {"animator2d", animatorPoolPrete}, {"skin_deferral", skinsDifferesPrets}, {"accounts", apiComptesPrete},
        };
        char missing[256]{};
        std::size_t pos = 0;
        unsigned resolved = 0;
        for (const auto& c : checks) {
            if (c.ok) {
                ++resolved;
            } else {
                const int n = _snprintf_s(missing + pos, sizeof(missing) - pos, _TRUNCATE,
                                          "%s%s", pos ? "," : "", c.name);
                if (n > 0) pos += static_cast<std::size_t>(n);
            }
        }
        char apiMsg[320]{};
        if (pos == 0) {
            _snprintf_s(apiMsg, sizeof(apiMsg), _TRUNCATE, "apis=ready resolved=%u/%zu", resolved, std::size(checks));
        } else {
            _snprintf_s(apiMsg, sizeof(apiMsg), _TRUNCATE, "apis=partial resolved=%u/%zu missing=%s",
                        resolved, std::size(checks), missing);
        }
        Log(apiMsg);
    }
    if (apiAmorcagePrete) DemarreServeurHotAttach();
    PerfInitialise();
    NeutralizeManagedSentry(game);
#else
    (void)options;
#endif
    ready.store(true, std::memory_order_release);
}

const void* gFnPrechargeDataCenterPhase = nullptr;
const void* gMethodePrechargeDataCenterPhase = nullptr;

static void* TrouveClasseParNom(HMODULE jeu, const char* nomClasse) {
    if (!jeu || !nomClasse) return nullptr;
    size_t (*imageGetClassCount)(const void*) = nullptr;
    void* (*imageGetClass)(const void*, size_t) = nullptr;
    if (!Resolve(jeu, "il2cpp_image_get_class_count", imageGetClassCount)
        || !Resolve(jeu, "il2cpp_image_get_class", imageGetClass)) {
        return nullptr;
    }
    void* domain = api.domainGet ? api.domainGet() : nullptr;
    if (!domain) return nullptr;
    size_t count = 0;
    const void** assemblies = api.domainGetAssemblies(domain, &count);
    for (size_t i = 0; assemblies && i < count; ++i) {
        const void* image = api.assemblyGetImage(assemblies[i]);
        if (!image) continue;
        const size_t classCount = imageGetClassCount(image);
        for (size_t j = 0; j < classCount; ++j) {
            void* klass = imageGetClass(image, j);
            if (!klass) continue;
            const char* name = api.classGetName(klass);
            if (name && std::strcmp(name, nomClasse) == 0) {
                return klass;
            }
        }
    }
    return nullptr;
}

static void PrechargeDataCenterPhase2SiPret() {
    static bool lance = false;
    if (lance || !gFnPrechargeDataCenterPhase || compteurTramesRendu < 1) return;
    lance = true;
    __try {
        constexpr int kPhaseSelectionVersJeu = 2; // LoadPhase.FromCharacterSelectionToGame
        reinterpret_cast<void (*)(int, const void*)>(gFnPrechargeDataCenterPhase)(
            kPhaseSelectionVersJeu, gMethodePrechargeDataCenterPhase);
        LogVerbose("datacenter=preload_phase2_started");
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LogVerbose("datacenter=preload_phase2_skipped");
    }
}

struct AsyncOperationHandleUnity {
    void* internalOp;
    std::int32_t version;
    std::int32_t pad;
    void* locationName;
};
static_assert(sizeof(AsyncOperationHandleUnity) == 24);

static void PrechargeDataCenterRacinesManquantesSiPret() {
    static bool tente = false;
    if (tente || !gFnPrechargeDataCenterPhase || !vueApiReady || !pointeurApiPret
        || !pointeurApi.appelle || !apiAmorcagePrete || !apiAmorcage.chaine
        || compteurTramesRendu < 1) {
        return;
    }
    tente = true;
    __try {
        HMODULE jeu = GetModuleHandleW(L"GameAssembly.dll");
        void (*fieldStaticGet)(void*, void*) = nullptr;
        void* (*objectUnbox)(void*) = nullptr;
        if (!Resolve(jeu, "il2cpp_field_static_get_value", fieldStaticGet)
            || !Resolve(jeu, "il2cpp_object_unbox", objectUnbox)) {
            return;
        }
        void* classeDataCenter = FindClass("Core.DataCenter", "DataCenterModule");
        if (!classeDataCenter) classeDataCenter = TrouveClasseParNom(jeu, "DataCenterModule");
        if (!classeDataCenter) return;

        void* champModules = api.classGetFieldFromName(classeDataCenter, "s_modules");
        void* champInFlight = api.classGetFieldFromName(classeDataCenter, "s_inFlightLoads");
        if (!champModules || !champInFlight) return;
        void* modules = nullptr;
        void* inFlightLoads = nullptr;
        fieldStaticGet(champModules, &modules);
        fieldStaticGet(champInFlight, &inFlightLoads);
        if (!modules || !inFlightLoads) return;

        void* classeAddr = FindClass("UnityEngine.AddressableAssets", "Addressables");
        if (!classeAddr) return;
        const void* methodeGetInstance = vueApi.method(classeAddr, "get_Instance", 0);
        const void* methodeGetResMgr = vueApi.method(classeAddr, "get_ResourceManager", 0);
        if (!methodeGetInstance || !methodeGetResMgr) return;
        void* exc = nullptr;
        void* addrImpl = pointeurApi.appelle(methodeGetInstance, nullptr, nullptr, &exc);
        if (exc || !addrImpl) return;
        exc = nullptr;
        void* resMgr = pointeurApi.appelle(methodeGetResMgr, nullptr, nullptr, &exc);
        if (exc || !resMgr) return;

        const void* methodeGetLocs = vueApi.method(api.objectGetClass(addrImpl), "GetResourceLocations", 3);
        const void* methodeProvide = vueApi.method(api.objectGetClass(resMgr), "ProvideResource", 3);
        bool (*fnGetLocs)(void*, void*, void*, void**, const void*) = nullptr;
        if (!methodeProvide || !BindMethod(methodeGetLocs, fnGetLocs)) return;

        const void* methodeModulesContains = vueApi.method(api.objectGetClass(modules), "ContainsKey", 1);
        const void* methodeInFlightContains = vueApi.method(api.objectGetClass(inFlightLoads), "ContainsKey", 1);
        const void* methodeInFlightAdd = vueApi.method(api.objectGetClass(inFlightLoads), "Add", 2);
        if (!methodeModulesContains || !methodeInFlightContains || !methodeInFlightAdd) return;

        constexpr const char* kRacinesManquantes[] = {
            "ItemSetsDataRoot",
            "AlterationsDataRoot",
            "HintCategoriesDataRoot",
        };
        int precharges = 0;
        for (const char* nomRacine : kRacinesManquantes) {
            void* classeRacine = TrouveClasseParNom(jeu, nomRacine);
            void* typeRacine = classeRacine ? TypeUnity(classeRacine) : nullptr;
            if (!typeRacine) continue;

            void* keyArg[1] = {typeRacine};
            exc = nullptr;
            void* dejaCharge = pointeurApi.appelle(methodeModulesContains, modules, keyArg, &exc);
            if (exc || (dejaCharge && *static_cast<const std::uint8_t*>(objectUnbox(dejaCharge)) != 0)) continue;

            exc = nullptr;
            void* dejaEnCours = pointeurApi.appelle(methodeInFlightContains, inFlightLoads, keyArg, &exc);
            if (exc || (dejaEnCours && *static_cast<const std::uint8_t*>(objectUnbox(dejaEnCours)) != 0)) continue;

            char cle[96]{};
            _snprintf_s(cle, sizeof(cle), _TRUNCATE, "%s.asset", nomRacine);
            void* cleUnity = apiAmorcage.chaine(cle);
            if (!cleUnity) continue;

            void* locations = nullptr;
            if (!fnGetLocs(addrImpl, cleUnity, typeRacine, &locations, methodeGetLocs) || !locations) continue;
            void* classeLocs = api.objectGetClass(locations);
            const void* methodeCount = vueApi.method(classeLocs, "get_Count", 0);
            const void* methodeItem = vueApi.method(classeLocs, "get_Item", 1);
            if (!methodeCount || !methodeItem) continue;

            exc = nullptr;
            void* boxedCount = pointeurApi.appelle(methodeCount, locations, nullptr, &exc);
            if (exc || !boxedCount || *static_cast<const std::int32_t*>(objectUnbox(boxedCount)) <= 0) continue;

            std::int32_t zero = 0;
            void* idxArg[1] = {&zero};
            exc = nullptr;
            void* loc0 = pointeurApi.appelle(methodeItem, locations, idxArg, &exc);
            if (exc || !loc0) continue;

            std::uint8_t releaseOnFail = 1;
            void* provideArgs[3] = {loc0, typeRacine, &releaseOnFail};
            exc = nullptr;
            void* boxedHandle = pointeurApi.appelle(methodeProvide, resMgr, provideArgs, &exc);
            if (exc || !boxedHandle) continue;

            void* unboxedHandle = objectUnbox(boxedHandle);
            if (!unboxedHandle || !static_cast<const AsyncOperationHandleUnity*>(unboxedHandle)->internalOp) continue;

            void* addArgs[2] = {typeRacine, unboxedHandle};
            exc = nullptr;
            pointeurApi.appelle(methodeInFlightAdd, inFlightLoads, addArgs, &exc);
            if (!exc) ++precharges;
        }
        char msg[96]{};
        _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                    "datacenter=preload_missing_roots count=%d", precharges);
        LogVerbose(msg);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LogVerbose("datacenter=preload_missing_roots_skipped");
    }
}

static void PrechargeUiSettingsPopUpQueueSiPret() {
    static bool tente = false;
    if (tente || !vueApiReady || !pointeurApiPret || !pointeurApi.appelle || compteurTramesRendu < 1) return;
    tente = true;
    __try {
        HMODULE jeu = GetModuleHandleW(L"GameAssembly.dll");
        void* classeSettings = FindClass("Core.UILogic", "DofusUISettings");
        if (!classeSettings) classeSettings = FindClass("Core.UILogic.Settings", "DofusUISettings");
        if (!classeSettings) classeSettings = TrouveClasseParNom(jeu, "DofusUISettings");
        if (!classeSettings) return;

        const void* methodeGetSettings = vueApi.method(classeSettings, "GetSettings", 0);
        if (!methodeGetSettings) return;
        void* exc = nullptr;
        void* settings = pointeurApi.appelle(methodeGetSettings, nullptr, nullptr, &exc);
        if (exc || !settings) return;

        constexpr const char* kChampsRefsUi[] = {
            "popUpQueueRef",
            "mapGroupElementRef",
        };
        int precharges = 0;
        for (const char* nomChamp : kChampsRefsUi) {
            void* champRef = api.classGetFieldFromName(classeSettings, nomChamp);
            if (!champRef) continue;
            void* assetRef = nullptr;
            api.fieldGetValue(settings, champRef, &assetRef);
            if (!assetRef) continue;

            const void* methodeRuntimeKeyValid = nullptr;
            const void* methodeIsValid = nullptr;
            const void* methodeLoadAsync = nullptr;
            for (void* c = api.objectGetClass(assetRef); c; c = api.classGetParent(c)) {
                const char* nom = api.classGetName(c);
                if (!methodeLoadAsync && (!nom || std::strcmp(nom, "AssetReference") != 0)) {
                    methodeLoadAsync = vueApi.method(c, "LoadAssetAsync", 0);
                }
                if (!methodeIsValid) methodeIsValid = vueApi.method(c, "IsValid", 0);
                if (!methodeRuntimeKeyValid) methodeRuntimeKeyValid = vueApi.method(c, "RuntimeKeyIsValid", 0);
            }
            bool (*fnRuntimeKeyValid)(void*, const void*) = nullptr;
            bool (*fnIsValid)(void*, const void*) = nullptr;
            if (!methodeLoadAsync
                || !BindMethod(methodeRuntimeKeyValid, fnRuntimeKeyValid)
                || !BindMethod(methodeIsValid, fnIsValid)) {
                continue;
            }
            const bool keyValid = fnRuntimeKeyValid(assetRef, methodeRuntimeKeyValid);
            const bool opValid = fnIsValid(assetRef, methodeIsValid);
            if (!ShouldPreloadAsyncUiAssetRef(keyValid, opValid)) continue;

            exc = nullptr;
            pointeurApi.appelle(methodeLoadAsync, assetRef, nullptr, &exc);
            if (!exc) ++precharges;
        }
        char msg[96]{};
        _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                    "ui=preload_settings_started count=%d", precharges);
        LogVerbose(msg);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        LogVerbose("ui=preload_settings_skipped");
    }
}

void Tick(void* compositor) {
    if (!ready.load(std::memory_order_acquire) || !compositor) {
        return;
    }
    const DWORD thread = GetCurrentThreadId();
    DWORD unset = 0;
    // The first MonoBehaviour.Update identifies the Unity thread. Runtime loading can run elsewhere.
    mainThread.compare_exchange_strong(unset, thread);
    if (thread != mainThread) {
        return;
    }
#ifdef DOFUS_SHARED_ENGINE
    if (HoteUnityNeutre() && !PrepareSurfaceHoteUnity()) return;
    ObserveDemarrageMoteurNeutre();
    if (vueApiReady) {
        const bool estPrimaire = primaryHandle && compositor == vueApi.target(primaryHandle);
        int sComp = 0;
        for (int s = 1; s < MAX_SESSIONS; ++s) {
            if (vues[s].compositorHandle && compositor == vueApi.target(vues[s].compositorHandle)) {
                sComp = s;
                break;
            }
        }
        if (estPrimaire) {
            const std::uint64_t tPreFrame = PerfHorloge();
            ++compteurTramesRendu;
            PrechargeDataCenterPhase2SiPret();
            PrechargeDataCenterRacinesManquantesSiPret();
            PrechargeUiSettingsPopUpQueueSiPret();
            DraineAffichagesMinimapCarteUi();
            DraineRafraichissementsCarteUi();
            ReleaseCompletedD3D11Presenters();
            const auto viewFrame = PrepareViewFrame(compteurTramesRendu);
            if (viewFrame.hasViews) {
                MaintientCadencePremierPlan(
                    viewFrame.focusedSession, viewFrame.hasFirstFrame, viewFrame.presentation.visibleCount > 0);
                std::uint32_t masqueSessionsAnimees = 0;
                std::uint32_t masqueSessionsVisibles = 0;
                for (int s = PREMIERE_SESSION_SECONDAIRE; s < MAX_SESSIONS; ++s) {
                    const std::size_t idx = static_cast<std::size_t>(s - PREMIERE_SESSION_SECONDAIRE);
                    if (viewFrame.presentation.visible.test(idx)) {
                        masqueSessionsVisibles |= (1u << s);
                    }
                    // Covered taskbar previews do not need Animator2D loops to advance or flood workers.
                    if (viewFrame.presentation.render.test(idx) && viewFrame.presentation.visible.test(idx)) {
                        masqueSessionsAnimees |= (1u << s);
                    }
                }
                __try {
                    MaintientPoolAnimator2D();
                    CadenceAnimators2D(masqueSessionsAnimees);
                    ActualiseSkinsDifferes(masqueSessionsVisibles, viewFrame.focusedSession);
                } __except (EXCEPTION_EXECUTE_HANDLER) {
                }
                DraineFilesReseauDifferees();
                if (apiClavierPrete) {
                    __try {
                        SynchroniseFocusClavierPartage();
                    } __except (EXCEPTION_EXECUTE_HANDLER) {
                    }
                }
            }
            PerfAjouteSection(SectionPerf::PreFrame, tPreFrame);
            PresentViewFrame(viewFrame);
            if (prochainNettoyageAssetsFermetureMs != 0 && GetTickCount64() >= prochainNettoyageAssetsFermetureMs) {
                PurgeDictionnairesVisualElementDetachesSiPlanifie(0, true);
                PurgeCacheSpritesPvSiPlanifie(0, true);
            }
            PurgeAssetsInutilisesSiPlanifie();
            TrimMemoireApresFermetureSiPlanifie();
            PurgeAssetsInutilisesPeriodiqueSiPlanifie();
            PurgeDictionnairesVisualElementDetachesSiPlanifie();
            PurgeCacheSpritesPvSiPlanifie();
        }
        if (EstSessionSecondaire(sComp) && vues[sComp].textureHandle) {
            const std::uint64_t tTickB = PerfHorloge();
            __try {
                ActualiseMondeSecondaire(sComp);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                ArreteVueSurException(sComp);
            }
            __try {
                ActualiseSaisieClavierUi(sComp);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                vues[sComp].nombreEntreesClavierUi = 0;
                vues[sComp].champTexteActif = false;
                Log("ui=keyboard_input_interrupted");
            }
            {
                DWORD codeExceptionEntrees = 0;
                __try {
                    ActualiseEntreesFenetre(sComp);
                    if (apiClavierPrete) ActualiseSouris(sComp);
                } __except (codeExceptionEntrees = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
                    char msgEntrees[96]{};
                    _snprintf_s(msgEntrees, sizeof(msgEntrees), _TRUNCATE,
                                "input=window_input_dispatch_interrupted code=0x%08lx session=%c",
                                static_cast<unsigned long>(codeExceptionEntrees), LettreSession(sComp));
                    Log(msgEntrees);
                    if (apiClavierPrete) LibereClavier(sComp, true);
                }
            }
            __try {
                ActualiseFrustum(sComp);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                LibereFrustumSecondaire(sComp);
                Log("map=frustum_dispatch_interrupted");
            }
            PerfAjouteSection(SectionPerf::TickB, tTickB);
        }
    }
    if (primaryHandle) {
        if (reprisePopulationPrete && compositor == vueApi.target(primaryHandle)) {
            __try {
                ActualisePopulationEnAttente();
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                reprisePopulationPrete = false;
                for (const auto& entree : entitesEnAttente) LibereEntiteEnAttente(entree);
                entitesEnAttente.clear();
                Log("entities=deferred_population_interrupted");
            }
        }
        __try {
            const bool passeMoteur = compositor == vueApi.target(primaryHandle);
            if (passeMoteur) DemarreDepuisLanceur();
            AvanceAmorcage(compositor);
            if (passeMoteur && HoteUnityNeutre()) AvanceHoteUnityNeutre();
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            int sFaute = 0;
            for (int s = 1; s < MAX_SESSIONS; ++s) {
                if (amorcages[s].compositeur == compositor && amorcages[s].etat != EtatAmorcage::Termine) {
                    sFaute = s;
                    break;
                }
            }
            if (!EstSessionSecondaire(sFaute)) {
                for (int s = 1; s < MAX_SESSIONS; ++s) {
                    const auto e = amorcages[s].etat.load(std::memory_order_acquire);
                    if (e != EtatAmorcage::Disponible && e != EtatAmorcage::EnService && e != EtatAmorcage::Termine) {
                        sFaute = s;
                        break;
                    }
                }
            }
            const char* etape = "startup";
            if (EstSessionSecondaire(sFaute)) {
                amorcages[sFaute].etat = EtatAmorcage::AArreter;
                if (amorcages[sFaute].etape) etape = amorcages[sFaute].etape;
            }
            char message[192]{};
            _snprintf_s(message, sizeof(message), _TRUNCATE,
                         "session=startup_exception session=%c stage=%s code=0x%08lX",
                         EstSessionSecondaire(sFaute) ? LettreSession(sFaute) : '?',
                         etape, GetExceptionCode());
            Log(message);
        }
        return;
    }
#endif
    const auto identity = reinterpret_cast<std::uintptr_t>(compositor);
    if (lastCompositor != identity) {
        lastCompositor = identity;
        reportedRunning = false;
        LogVerbose("compositor=update_observed");
    }
    if (reportedRunning) {
        return;
    }
    void* klass = api.objectGetClass(compositor);
    void* base = klass;
    void* runningField = nullptr;
    while (base && !runningField) {
        runningField = api.classGetFieldFromName(base, "isRunning");
        if (!runningField) {
            base = api.classGetParent(base);
        }
    }
    if (!runningField) {
        Log("compositor=is_running_field_missing");
        reportedRunning = true;
        return;
    }
    bool running = false;
    api.fieldGetValue(compositor, runningField, &running);
    if (!running) {
        return;
    }
    char message[192]{};
    _snprintf_s(message, sizeof(message), _TRUNCATE,
                 "compositor=ready class=%s", api.classGetName(klass));
    Log(message);
    // The observed instance owns this registry. Treat it as read-only.
    void* registry = ReferenceField(compositor, base, symbols::Compositor_RegistryField);
    if (!registry) Log("compositor=service_registry_missing");
#ifdef DOFUS_SHARED_ENGINE
    if (vueApiReady && !primaryHandle && registry
        && std::strcmp(api.classGetName(klass), "GameCompositor") == 0
        && ReferenceField(compositor, klass, symbols::Compositor_BusField)) {
        primaryHandle = vueApi.keepWeak(compositor, false);
        if (contextesComptesDemandes && CompteDuBus(ReferenceField(compositor, klass, symbols::Compositor_BusField)) != 0) {
            apiComptesPrete = false;
            Log("accounts=primary_bus_mismatch");
        }
    }
#endif
    reportedRunning = true;
}


void SafeStart(HMODULE game, OptionsSecondaires* options) {
    __try {
        Start(game, options);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ready = false;
        Log("engine=init_exception");
    }
}

void SafeTick(void* compositor) {
    __try {
        Tick(compositor);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        ready = false;
        Log("engine=tick_exception");
    }
}

#ifdef DOFUS_SHARED_ENGINE
std::uintptr_t SafeScopedCall(
    void* argument, std::uintptr_t suivant, void* proprietaire, unsigned appel,
    const void* original, const void* methode, void* progression) {
    return AppelAvecSession(argument, suivant, proprietaire, static_cast<AppelSession>(appel), original, methode, progression);
}
#endif

} // namespace shared_engine
