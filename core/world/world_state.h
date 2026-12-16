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
using SceneUnity = std::int32_t;
struct ScenePhysique { std::uint32_t index, version; };
struct NomSceneUnity { const wchar_t* texte; std::int32_t longueur; };
static_assert(sizeof(ScenePhysique) == 8 && sizeof(NomSceneUnity) == 16);

struct ApiMonde {
    void* (*resolveIcall)(const char*);
    int (*longueurChaine)(void*);
    std::uint32_t (*tailleTableau)(void*);
    std::uint32_t (*enteteTableau)();
    void* classeRendu;
    void* champRendu;
    void* champPointeurNatif;
    void* classeRenderer;
    bool (*sceneValide)(SceneUnity*, const void*);
    bool (*sceneChargee)(SceneUnity*, const void*);
    SceneUnity (*sceneActive)(const void*);
    void* (*dechargeScene)(SceneUnity, int, const void*);
    void* (*dechargeAssetsInutilises)(const void*);
    void (*collecteGc)(int);
    void (*deplaceObjet)(void*, SceneUnity, const void*);
    SceneUnity (*sceneObjet)(void*, const void*);
    int (*coucheObjet)(void*, const void*);
    void (*affecteCoucheObjet)(void*, int, const void*);
    void* classeListeObjets;
    const void* constructeurListeObjets;
    const void* clearRootList;
    void* champItemsListe;
    void* champTailleListe;
    void (*racinesScene)(SceneUnity*, void*, const void*);
    SceneUnity (*sceneCamera)(void*, const void*);
    void (*affecteSceneCamera)(void*, SceneUnity, const void*);
    int (*masqueCamera)(void*, const void*);
    void (*affecteMasqueCamera)(void*, int, const void*);
    int (*nombreCameras)(const void*);
    void* (*toutesCameras)(const void*);
    void* (*premierComposantEnfant)(void*, void*, bool, const void*);
    void* (*objetsRendus)(void*, void*, bool, const void*);
    void* (*objetsRendusDansListe)(void*, void*, bool, bool, bool, bool, void*, const void*);
    void* classeListeComposants;
    const void* constructeurListeComposants;
    const void* videListeComposants;
    void* champItemsListeComposants;
    void* champTailleListeComposants;
    void* (*objetComposant)(void*, const void*);
    ScenePhysique (*physiqueParDefaut)(const void*);
    void* (*capturePointeur)(void*, int, const void*);
    void* (*racineDocument)(void*, const void*);
    void* (*racinePanneau)(void*, const void*);
    void* (*choisitElement)(void*, Coordonnees2, int, const void*);
    void* (*parentVisuel)(void*, const void*);
    RectangleUnity (*limitesElement)(void*, const void*);
    int (*modeSelection)(void*, const void*);
    void* classeVisuel;
    void (*creeScene)(const NomSceneUnity*, const int*, SceneUnity*);
    void (*litPhysique)(const SceneUnity*, ScenePhysique*);
    bool (*physiqueValide)(const ScenePhysique*);
    void (*simule)(const ScenePhysique*, float, int, int);
    int (*trame)();
    double (*tempsPhysique)();
    float (*pasPhysique)();
    bool (*arrierePlan)();
    void (*setArrierePlan)(bool);
    void* icallSceneCamera;
    std::uint64_t (*masqueSceneObjet)(void*);
};

struct ImpulsionCarte {
    int trameReception{-1};
    int trameLecture{-1};

    constexpr bool Disponible(int trame) const {
        if (trameReception < 0) return false;
        if (trameLecture >= 0) return trameLecture == trame;
        return trame == trameReception || (trame > 0 && trame - 1 == trameReception);
    }

    constexpr bool Lire(int trame) {
        if (!Disponible(trame)) return false;
        trameLecture = trame;
        return true;
    }
};

struct BoutonCarte {
    ImpulsionCarte appui;
    ImpulsionCarte relache;
    Coordonnees3 position;
    Coordonnees3 positionRelache;
    bool enfonce;

    void Presse(int trame, Coordonnees3 positionAppui) {
        enfonce = true;
        appui = {trame, -1};
        relache = {};
        position = positionAppui;
        positionRelache = positionAppui;
    }

    void Relache(int trame) {
        Relache(trame, position);
    }

    void Relache(int trame, Coordonnees3 posRelache) {
        if (!enfonce) return;
        enfonce = false;
        relache = {trame, -1};
        positionRelache = posRelache;
    }

    bool Maintenu(int trame) const {
        return enfonce || (relache.Disponible(trame) && appui.Disponible(trame));
    }

    bool LitRelache(int trame) {
        // The grid checks presses first. Deliver a quick release on a separate Update.
        if (appui.Disponible(trame)) {
            if (relache.Disponible(trame)) relache.trameReception = trame;
            return false;
        }
        return relache.Lire(trame);
    }

    bool EnAttenteLecture(int trame) const {
        const bool appuiEnAttente = appui.trameReception >= 0 && appui.trameLecture < 0
            && appui.Disponible(trame);
        const bool relacheEnAttente = relache.trameReception >= 0 && relache.trameLecture < 0
            && relache.Disponible(trame);
        return appuiEnAttente || relacheEnAttente;
    }
};

struct RenduSession {
    SceneUnity scene;
    SceneUnity sceneCameraAppliquee;
    SceneUnity sceneCameraInitiale;
    SceneUnity layerSweepScene;
    ULONGLONG nextLayerSweep;
    std::uint32_t nextLayerRoot;
    int masqueCameraInitial;
    void* camera;
    void* proprietaireCarte;
    bool sceneAffectee;
    bool masqueInitialConnu;
};

struct MondeSecondaire {
    ScenePhysique physique;
    bool cree;
    bool affiche;
    bool journalise;
    bool journaliseIsolationCouches;
    bool couchesASynchroniser;
    bool restaureArrierePlan;
    void* typeRenderer;
    void* typeCanvas;
    void* typeDocument;
    void* listeRacinesScene;
    std::array<void*, 64> racines;
    std::array<BoutonCarte, 3> boutons;
    Coordonnees2 molette;
    bool pointeurSurInterface;
    double tempsPhysique;
    ULONGLONG prochainControle;
    unsigned dernieresRacinesB;
    unsigned derniersRenderersB;
};

inline ApiMonde apiMonde{};
inline std::array<MondeSecondaire, MAX_SESSIONS> mondes{};
inline std::array<RenduSession, MAX_SESSIONS> rendusSessions{};
inline void* typeRendererPartage = nullptr;
inline void* typeCanvasPartage = nullptr;
inline void* typeDocumentPartage = nullptr;
inline void* listeRacinesScenePartagee = nullptr;
inline bool restaureArrierePlanPartage = false;
inline bool tuilesCombatAASynchroniser = false;
inline std::uint64_t masqueCullingSceneA = 0;
inline bool parentTuilesBObserve = false;
inline bool conteneursCarteBObserves = false;
inline bool apiMondePrete = false;

inline bool MondeSecondaireActif() {
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (mondes[s].cree) return true;
    }
    return false;
}

struct ApiFabriqueEntites {
    void* classeEntites;
    void* classeSolvers;
    void* classeOptions;
    void* classeWs;
    void* classeYh;
    void* classeTn;
    void* classeApparences;
    void* classeGwn;
    void* classeGwm;
    void* classeEvs;
    void* classeObjet;
    void* champBusInit;
    void* champServicePopulation;
    void* champBusPopulation;
    void* champObjetEntite;
    void* champJoueurApparences;
    void* champContextePopulation;
    void* champRegistreEvs;
    void* champRegistreCompositeur;
    void* classeExceptionNulle;
    const void* methodePopulation;
    const void* methodeIdJoueur;
    const void* methodeApparenceJoueur;
    const void* methodeRegistreInfos;
    const void* methodeRegistreActeurs;
    const void* methodeInfoParId;
    const void* methodeActeurParId;
    const void* methodeApparence;
    std::array<void*, 3> dependancesPopulation;
    // Per-session statics for entity factories, solvers, effects and appearances.
    std::array<void*, 19> references;
    // Slot 0 holds actor converters and slot 1 holds the associated factory registry.
    std::array<void*, 2> convertisseurs;
    std::array<void*, 2> bornes;
    void (*ecritStatique)(void*, void*);
    void (*initialiseEntites)(void*, void*, void*, const void*);
    void (*initialiseSolveurs)(void*, void*, const void*);
    void (*populationOriginale)(void*, void*, const void*);
    void* (*apparenceCache)(void*, std::int64_t, const void*);
    void* (*copieApparence)(void*, const void*);
    std::int64_t (*idEntite)(void*, const void*);
    const void* (*methodeVirtuelle)(void*, const void*);
    void* (*deballe)(void*);
};

struct EtatFabriqueEntites {
    void* references;
    std::array<std::int32_t, 2> bornes;
};

inline ApiFabriqueEntites apiFabriqueEntites{};
inline std::array<EtatFabriqueEntites, MAX_SESSIONS> fabriquesEntites{};
inline std::array<void*, MAX_SESSIONS> convertisseursActeurs{};
inline bool apiFabriqueEntitesPrete = false;
inline bool reprisePopulationPrete = false;
inline int fabriqueEntitesActive = 0;
inline int convertisseursActeursActif = 0;
inline std::array<bool, MAX_SESSIONS> fabriqueInitialisee{};
inline bool convertisseursBObserves = false;
inline std::array<bool, MAX_SESSIONS> populationObservee{};
inline bool creationActeurAObservee = false;
inline bool acteurAPresentDansBObserve = false;
inline bool appuiCarteAObserve = false;
inline bool appuiCarteBObserve = false;
inline bool appuiSolBObserve = false;
inline bool appuiBRetenuParInterfaceObserve = false;
inline bool entiteEtrangereObservee = false;
inline std::array<bool, MAX_SESSIONS> exceptionPopulationObservee{};
inline std::array<bool, MAX_SESSIONS> repriseSansApparenceObservee{};
inline bool apparenceLocaleRecuperee = false;

struct PopulationEntiteEnCours {
    void* service;
    void* entite;
    void* sourceApparence;
    bool apparenceAbsente;
};
inline thread_local PopulationEntiteEnCours* populationEntiteEnCours = nullptr;

struct EntiteEnAttente {
    void* population;
    void* entite;
    void* apparences;
    std::int64_t id;
    ULONGLONG expiration;
    int session;
};
inline std::vector<EntiteEnAttente> entitesEnAttente;
inline ULONGLONG prochaineReprisePopulation = 0;
inline std::array<bool, MAX_SESSIONS> attentePopulationObservee{};
inline std::array<bool, MAX_SESSIONS> rattrapagePopulationObserve{};

inline bool resetAggroEvhObserve = false;
inline bool resetIconesEwmObserve = false;

inline void* parentsTuilesSessions = nullptr;
inline std::array<std::uint8_t, MAX_SESSIONS> dragCameraSessions{};
inline int etatCarteStatiqueActif = 0;

template <typename T>
bool LieAppelUnity(const char* nom, T& fonction) {
    void* adresse = apiMonde.resolveIcall(nom);
    static_assert(sizeof(adresse) == sizeof(fonction));
    std::memcpy(&fonction, &adresse, sizeof(fonction));
    return adresse != nullptr;
}

inline bool LieApiRenduArrierePlan() {
    return apiMonde.resolveIcall
        && (apiMonde.arrierePlan || LieAppelUnity("UnityEngine.Application::get_runInBackground", apiMonde.arrierePlan))
        && (apiMonde.setArrierePlan || LieAppelUnity("UnityEngine.Application::set_runInBackground", apiMonde.setArrierePlan));
}

inline bool reprisePopulationEnCours = false;

void MaintientCameraSecondaireActive(int s);

bool LieApiMonde(HMODULE jeu);

bool LieApiFabriqueEntites(HMODULE jeu);
bool LieReprisePopulation();

int SessionDeScene(SceneUnity scene);

void** DonneesReferencesFabrique(void* tableau);
void LibereEntiteEnAttente(const EntiteEnAttente& entree);

void LibereConvertisseursActeurs(int s = -1);
bool PrepareConvertisseursActeurs(int s);
void ChangeConvertisseursActeurs(int compte);
void LibereFabriquesEntites(int s = -1);
bool PrepareFabriqueEntites(int s);
void ChangeFabriqueEntites(int compte);

void AppelMiseAJourCombatInput(void* controleur, const void* original, const void* methode);

void AppelActivationElementSol(void* element, const void* original, const void* methode);
void AppelAutomateFlecheBordure(void* automate, const void* original, const void* methode);

void AppelAutomateCombat(void* automate, AppelSession appel, const void* original, const void* methode);
void AppelAutomateSequenceurGph(void* automate, const void* original, const void* methode);
int SessionDeSelectionCellules(void* selection);
void AppelSelectionCellules(void* selection, void* cellules, AppelSession appel, const void* original, const void* methode);

void AppelAutomateApparitionJoueurFdn(void* automate, const void* original, const void* methode);

std::uintptr_t AppelEffetSortEal(void* parametres, void* contexte, const void* original, const void* methode);
void AppelDemarreRegenVieHh(void* service, std::uint32_t taux, const void* original, const void* methode);
void AppelAutomateRegenVieHh(void* automate, const void* original, const void* methode);
void AppelAutomateEntites(void* automate, AppelSession appel, const void* original, const void* methode);

void AppelResetEntitesEvh(void* service, const void* original, const void* methode);
void AppelResetIconesEwm(void* service, const void* original, const void* methode);
std::uintptr_t AppelCreeConteneurIconeEntite(void* parent, const void* original, const void* methode);

void SynchroniseDonneesCameraUrp(void* cameraSrc, void* cameraDst, int s);
void IsoleVolumeCameraPrincipale(void* cameraA);
void RejoueGlobalesShaderSession(void* camera, int s);

void AppelDemarreIconesEntites(void* service, const void* original, const void* methode);
std::uintptr_t AppelCreeIconeEntite(void* parent, void* fsm, void* fnx, const void* original, const void* methode);

void AppelInitialiseServiceTextesExu(void* automate, const void* original, const void* methode);
void AppelMetAJourPostProcess(void* parametres, const void* original, const void* methode);
void AppelGardeTexturesGlobalesTu(void* dict, void* tu, const void* original, const void* methode);
std::uintptr_t AppelRecupereTexteFlottantExu(void* service, const void* original, const void* methode);
void AppelAjouteComposantTexteStyle(void* element, const void* original, const void* methode);

void LibereFrustumSecondaire(int s);
void ActualiseFrustum(int s);

bool SceneDisponible(SceneUnity scene);
bool MaintientSceneCamera(RenduSession& rendu, void* camera);
void RelacheCameraScene(RenduSession& rendu, int s);

bool ExtraitOffsetsCullingScene(std::uint32_t& offsetCameraScene, std::uint32_t& offsetSceneHandle,
                                std::uint32_t& offsetSceneMasque);
bool IsoleMasqueSceneSecondaire(int s, void* cameraA, void* cameraB, SceneUnity sceneA, SceneUnity sceneB);
bool VerifieMasquesObjetsDisjoints(int s, void* cameraA, void* objetSceneB);

bool OuvreMondeSecondaire(int s, void* cameraA);
void FermeMondeSecondaire(int s);
void AppliqueCoucheArbre(void* racine, int couche,
                         unsigned* compteurRenderers = nullptr, unsigned* compteurCorriges = nullptr,
                         bool inclutInactifs = true);
bool LitRacinesScene(SceneUnity scene, void**& objets, std::uint32_t& nombre);
unsigned RepareCouchesArbreSessionA(void* racine);
void SynchroniseCouchesEntitesSecondaires(int sessionCible = SESSION_INDETERMINEE);
void SynchroniseCouchesScenes(int firstReadyScene = SESSION_INDETERMINEE);
void MaintientMasqueCamera(void* camera, int s);
void AppelRenduCamera(void* contexte, void* camera, bool derniere, const void* original, const void* methode);

void ActualiseMondeSecondaire(int s);

std::uintptr_t AppelConvertisseursActeurs(void* argument, std::uintptr_t suivant, void* progression,
                                          AppelSession appel, const void* original, const void* methode);

std::uintptr_t AppelMonde(void* argument, std::uintptr_t suivant, void* proprietaire, AppelSession appel,
                         const void* original, const void* methode, void* troisieme);

void RattacheRacinesEntitesSession(int s);
void* ObjetDeLEntite(void* entite);
void* GardeEntiteDeLaSession(void* entite, void* service);
void RattacheEntiteSession(void* entite, void* service);
std::uintptr_t AppelAvecFabriqueEntite(void* entite, std::uintptr_t parametre, AppelSession appel,
                                       const void* original, const void* methode);
void RecycleEntiteAvecFabrique(void* entite, const void* original, const void* methode);
bool InitialiseFabriqueDepuisPopulation(int s, void* service);
void* ApparenceJoueurCorrespondante(void* source, std::int64_t id);
void* ResoutApparenceAvecCache(void* source, void* entite, const void* original, const void* methode);
void DifferePopulation(void* population, void* entite, void* apparences, int s);
bool PeupleEntiteDeLaCarte(void* receveur, void* service, void* entite, int s, const void* original, const void* methode);
bool AppelRenduEntites(void* receveur, void* entite, AppelSession appel, const void* original, const void* methode);

bool GardePopulationEnAttente(const EntiteEnAttente& entree, ULONGLONG maintenant, unsigned& budget);
void ActualisePopulationEnAttente();
void* ConstruitAvecFabrique(void* service, std::uintptr_t entree, void* variante, void* valeurs,
                            AppelSession appel, const void* original, const void* methode);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
