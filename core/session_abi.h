#pragma once

#include "runtime/runtime_state.h"

namespace shared_engine {

// Shared layout read by the options and UI bridges.
struct OptionsSecondaires {
    void* volatile bus;
    std::uint8_t chargees[3];
    void* volatile disposition;
    void* volatile parentVues;
};
static_assert(offsetof(OptionsSecondaires, chargees) == 8 && offsetof(OptionsSecondaires, disposition) == 16
              && offsetof(OptionsSecondaires, parentVues) == 24 && sizeof(OptionsSecondaires) == 32);

#ifdef DOFUS_SHARED_ENGINE

// Ordinals must match the opcodes in scripts/patch_profiles.py.
enum class AppelSession : unsigned {
    Connexion, Existe, Ouverte, Jeton, Reglage, Identite, Langue, MiseAJour,
    ChangerLangue, Deconnexion, EcranChargement, RacineChargement,
    JetonChat, ConstruitChat, FournisseurChat, CreeEcranChargement, EchecComposition,
    InitialiseLocalisation, ChargeDefinitions, LanceChargementDefinitions,
    CameraServiceCarte, CameraChargementCarte, AppuiCarte, RayonCarte,
    ProprietaireRenduCarte, CreeRacineCarte, AppuiDroitCarte,
    IdentifiantCompte, ConnexionJeuCompte, ConnexionChatCompte, IdentifiantChatCompte,
    CreeConfigurationPublique, EnvoieConfigurationPublique, LitConfigurationPublique,
    OuvreLiaisonDepuisSource, ValideParametresLiaison, EchecInitialisationCompositeur,
    RacineCalques, DocumentTheme, DocumentEcran, DocumentInfobulles, CalqueRacineVue,
    ActiveVue, DessinePanneauHorsEcran, ParametresPrefab, CreeInstancePrefab, ParametresPrefabPosition,
    RayonPanneauNatif, ChargeConteneursOptions, VerifieOptionChargee,
    InitialiseRenduEntites, PeupleCarte, PrepareInteractionCarte, AjouteEntiteCarte, RecycleEntite,
    EntiteExistanteCarte, ExceptionPopulationEntite, MaintienCarte, RelacheCarte, RaccourcisJoueur, RacineEntreesJoueur,
    ConstruitEntite, ConstruitApparenceEntite, ChargeVue, ResoutApparenceEntite, ValideInventaire,
    LitSourisGrille, LitSourisCurseur,
    CycleCompositeur, InitialiseSessionVisuelle, EvenementLocal, EvenementLocalType,
    CameraDeSession, ObjetInterfaceDeSession, FocusDeSession, ZoneEcranDeSession,
    LargeurEcranDeSession, HauteurEcranDeSession, RendPileCamera,
    SceneActiveDeSession, ParentTuilesCarte, MasqueMondeSession, FrustumCarteSession,
    CreationServiceCameraEow, CameraPrefabEow,
    RelacheDroitCarte, VisibiliteEntite, DeplacementEntite, EvenementReseau,
    MiseAJourCarte, InitialiseConvertisseursActeurs, CreeInfoActeurType, ConvertitActeurCarte,
    EnregistreRegistreConvertisseur, FocusApplicationCompositeur, ModeArrierePlanCarte,
    DistributionSourisCapture, DistributionSourisPanneau,
    DocumentUiStatique, RacineUiStatique,
    AutomateCarteEpf18, AutomateCarteEpf10, AutomateCarteUe18, AutomateCarteUe28,
    MiseAJourCombatInput, FocusAudioApplication, ConteneurPoolDontDestroy, SondeExceptionUnity,
    PositionSourisLegacy, ActivationElementSol, AutomateFlecheBordure,
    AutomatePopupQuantitePosition, AutomatePrevisuCombat, PrevisuCombatThreadPrincipal,
    AutomatePopupQuantiteFocus, AutomateReseauGzk10, AutomateReseauGzk18, TraiteFileReseauGzk,
    AutomatePlacementCombat, AutomateCheminCombat, AutomateDelaiCombat,
    CreationSequenceurGph, AutomateSequenceurGph, AutomatePrevisuCombat18, AutomateRepriseCombat,
    MiseAJourSelectionCellules, RetraitSelectionCellules,
    RacineDragAndDrop, RacineMenuContextuel, AutomateDragCarteUi,
    AutomateFocusMenuContextuel, AutomateViePersonnage,
    TransitionCarteEpa1, TransitionCarteEpa2, FlouPanneau,
    FenetreSessionHwnd, TitreFenetreEyb, AutomateIconeFenetreEyb,
    UuReleaseEnsemble, UuReleaseCarte,
    MhyNettoieDefinitions, MhyNettoieSkins, MhyLibereAssetVivant,
    RafraichitSlotUi, DemarreIconesEntites, CreeIconeEntite, DetruitTextureCarteUe,
    CreationServiceTextesExu, InitialiseServiceTextesExu, MetAJourPostProcess,
    GardeTexturesGlobalesTu, RecupereTexteFlottantExu, AjouteComposantTexteStyle,
    ResetConsoleDebugEob, AutomateInfobulleCours,
    ConstruitHandlerEub, ConstruitHandlerHttp, ConstruitAccountApiEou,
    RequeteWebPartagee, AutomatePageBoutique, StorageFooterCursor,
    SauvegardeConteneursOptions, AutomateOngletOptions10, AutomateOngletOptions18,
    DemarreRegenVieHh, AutomateRegenVieHh,
    AutomateEntitesEuz10, AutomateEntitesEuz20, AutomateEntitesEvh20,
    InitAudioManager, AutomateAudioInitEzn, AutomateAudioMenuEzn,
    AppliqueVolumesAudioEzn, JoueMusiqueAudioEzn, SonsCarteAudioEzn,
    SonsPositionAudioEzn, AutomateSonEventEzn, JoueSonEventBbsz,
    AutomateEntitesEvh10, AutomateEntitesEvh28, ResetEntitesEvh,
    ResetIconesEwm, CreeConteneurIconeEntite,
    AutomateModeCreatureExt, AutomateCacheCombatFxw10, AutomateCacheCombatFxw18,
    PrepareInfobulleManipulateur, AutomateInfobulleCombatFyu,
    EcritOptionJson, InfobulleBanniereTimer, AutomateAudioInitEzn10,
    PauseAudioApplication, AutoMuteAudioInactif, VolumeGlobalAudioEzn,
    AudioMasterEyo, AutomateSonAnimeEzn,
    AutomateApparitionJoueurFdn, UrlVideoPartagee, ArretJeuOptions,
    InitOngletOptions, EffetSortEal, JoueAmbianceAudioEzn,
    PlayMusicInnerEzn, PlayAmbInnerEzn, ReleaseMusicInstanceAudio,
    SauvegardeConteneurOptionsJson,
    GardeCurseurDofus0, GardeCurseurDofus1, GardeCurseurDofus2,
    FpsChargementCarteErf, FileCheckFileExists,
    AutomateAttenteJetonRelogin, ConstructeurEcranAuthBdc,
    AjouteElementCarteUi, RafraichitMarqueursCarteUi,
    IgnoreReordonnancementCacheLru, NotifieChangementPeripheriqueEntree,
    AfficheMinimapCarteUi, AfficheBanniereMinimap, AutomateColorPicker,
    AutomateSpellListUpdate,
    AutomateEtapePortageCombat, AutomateModeCreatureExt18,
    AutomateZoomCreatureExq, AutomateZoneDeplacementCombat,
    AppliqueSkinsAnime, AutomateApplySkinList, AjouteSkinAnimator2D
};

std::uintptr_t AppelOriginal(AppelSession appel, void* argument, std::uintptr_t suivant,
                             const void* original, const void* methode);
std::uintptr_t AppelAvecSession(void* argument, std::uintptr_t suivant, void* proprietaire, AppelSession appel,
                                const void* original, const void* methode, void* progression = nullptr);

void SafeStart(HMODULE game, OptionsSecondaires* options);
void SafeTick(void* compositor);
std::uintptr_t SafeScopedCall(
    void* argument, std::uintptr_t suivant, void* proprietaire, unsigned appel,
    const void* original, const void* methode, void* progression);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
