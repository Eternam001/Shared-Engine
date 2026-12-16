#pragma once

#include "runtime/runtime_state.h"
#include "engine_types.h"
#include "input/input_state.h"
#include "layer_state.h"
#include "runtime/perf_telemetry.h"
#include "session_abi.h"
#include <array>
#include <vector>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

struct ProprietaireInterface {
    void* classe;
    void* champBus;
};

struct ApiInterface {
    std::array<ProprietaireInterface, 4> services;
    static constexpr auto viewportIndex = static_cast<unsigned>(AppelSession::DocumentInfobulles)
                                        - static_cast<unsigned>(AppelSession::RacineCalques);
    void* viewportCameraField;
    const void* viewportApplyRect;
    const void* viewportLayoutBars;
    RectangleUnity (*viewportRect)(void*, const void*);
    void* classeCalque;
    void* champOrdre;
    void* champNom;
    void* champListe;
    const void* constructeurCalque;
    std::array<void*, NOMBRE_CALQUES> champsCalques;
    void* classeGestionnaireWidgets;
    void* champGestionnaireWidgets;
    void* classeBus;
    void* champPauseCountBus;
    void (*ecritStatique)(void*, void*);
    void* (*panneauVisuel)(void*, const void*);
    void (*reprendBusReseau)(void*, const void*);
};

inline ApiInterface apiInterface{};
inline bool apiInterfacePrete = false;
inline bool racineCalquesBObservee = false;
inline std::atomic<bool> calqueDefautBObserve{false};
inline bool calqueExpliciteBObserve = false;
inline bool gestionnaireWidgetsBObserve = false;

struct ApiInstancesVues {
    void* classeTransform;
    void* (*transformObjet)(void*, const void*);
    bool (*estCanvasRacine)(void*, const void*);
    int (*modeCanvas)(void*, const void*);
    void* (*cameraCanvas)(void*, const void*);
    float (*distanceCanvas)(void*, const void*);
    void (*fixeDistanceCanvas)(void*, float, const void*);
    float (*planProche)(void*, const void*);
    float (*planLointain)(void*, const void*);
};

struct ApiCompositionVue {
    void* (*alloueTableau)(void*, size_t);
    void (*ecritElement)(void*, void**, void*);
    void (*parent)(void*, void*, bool, const void*);
};

inline ApiCompositionVue apiCompositionVue{};
inline bool apiCompositionVuePrete = false;

// Slot 0 belongs to the host. Positive slots identify account views and -1 means unknown.
inline thread_local int sessionVisuelle = SESSION_INDETERMINEE;

struct ContexteVisuelAnterieur {
    int session;
    int calquesSession;
    bool aBasculeSouris;
    bool aBasculeFabrique;
    bool aBasculeConvertisseurs;
    bool aBasculeCarteStatique;
    bool aBasculeStatiquesGeneriques;
    int fabrique;
    int convertisseurs;
    int etatCarteStatique;
    int statiquesGeneriques;
    PeripheriquesCourants peripheriques;
    PeripheriquesCourants peripheriquesPhysiques;
};

struct ParametresInstance {
    Coordonnees3 position;
    std::array<float, 4> rotation;
    void* parent;
    bool monde;
    bool place;
};
static_assert(offsetof(ParametresInstance, parent) == 0x20 && sizeof(ParametresInstance) == 0x30);

inline ApiInstancesVues apiInstancesVues{};
inline bool apiInstancesVuesPrete = false;
inline thread_local void* parentPendantActivation = nullptr;
// Parent identity survives scene removal while an Addressables request is pending.
inline std::array<void*, MAX_SESSIONS> referenceParentVues{};
inline bool canvasRacineBObserve = false;
inline bool documentPrefabBObserve = false;
inline std::atomic<bool> activationPrefabsBObservee{false};
inline std::atomic<bool> parentPrefabBObserve{false};

inline bool tooltipManipulateurBObserve = false;
inline bool tooltipBanniereBObserve = false;

struct ChampRefStatique {
    void* champ;
    void* classeType;
    bool allouePourB;
    bool seedActionBarLines = false;
    void* champCount = nullptr;
    void* champFreeCount = nullptr;
    std::array<char, 48> label{};
};

struct ChampStatiqueObserve {
    void* champ = nullptr;
    void* champCount = nullptr;
    void* champFreeCount = nullptr;
    std::array<char, 48> label{};
};

struct DictVisualElementPv {
    void* champ = nullptr;
    void* champEntries = nullptr;
    void* champCount = nullptr;
    std::int32_t tailleEntree = 0;
    std::size_t offsetHash = 0;
    std::size_t offsetKey = 0;
    const void* methodeRemove = nullptr;
};

struct CacheSpritesPv {
    void* champ = nullptr;
    void* champEntries = nullptr;
    void* champCount = nullptr;
    void* champFreeCount = nullptr;
    void* classeCle = nullptr;
    std::int32_t tailleEntree = 0;
    std::int32_t tailleCle = 0;
    std::size_t offsetHash = 0;
    std::size_t offsetKey = 0;
    std::size_t offsetValue = 0;
    std::size_t offsetKeyItem1 = 0;
    bool hasKeyItem1 = false;
    const void* methodeRemove = nullptr;
};

struct DictClesEnCoursPv {
    void* champ = nullptr;
    void* champEntries = nullptr;
    void* champCount = nullptr;
    std::int32_t tailleEntree = 0;
    std::size_t offsetHash = 0;
    std::size_t offsetKey = 0;
};

struct InspecteurSpritesUi {
    void* champVeChildren = nullptr;
    void* champListeChildrenItems = nullptr;
    void* champListeChildrenSize = nullptr;
    std::size_t offsetVeVisualDataRef = 0;
    std::size_t offsetRefVisualDataSprite = 0;
    bool styleDirectPret = false;
    void* champVeInlineStyle = nullptr;
    void* champInlineValuesManaged = nullptr;
    void* champListeSvmItems = nullptr;
    void* champListeSvmSize = nullptr;
    std::int32_t strideSvm = 0;
    std::size_t offsetSvmValue = 0;
    bool inlineStylePret = false;
    void* classeImageUi = nullptr;
    void* champImageUiSprite = nullptr;
    void* typeSpriteRenderer = nullptr;
    void* (*spriteRendererSprite)(void*, const void*) = nullptr;
};

struct ChampValStatique {
    void* champ;
    std::uint8_t taille;
    std::array<std::uint8_t, 8> defaut;
    std::array<std::array<std::uint8_t, 8>, MAX_SESSIONS> valeurs;
};

struct ApiStatiquesGeneriques {
    bool (*estTypeValeur)(void*);
    std::int32_t (*tailleValeur)(void*, std::uint32_t*);
    std::vector<void*> classes;
    std::vector<ChampRefStatique> refs;
    std::vector<ChampValStatique> vals;
    std::vector<ChampStatiqueObserve> globauxObserves;
    std::vector<DictVisualElementPv> dictsVisualElementPv;
    CacheSpritesPv cacheSpritesPv;
    std::vector<DictClesEnCoursPv> dictsSpritesEnCoursPv;
    InspecteurSpritesUi inspecteurSprites;
};

inline ApiStatiquesGeneriques apiStatiquesGeneriques{};
inline bool apiStatiquesGeneriquesPrete = false;
inline std::array<void*, MAX_SESSIONS> statiquesGeneriquesRefs{};
inline int statiquesGeneriquesActif = 0;

bool LieApiInterface(HMODULE jeu);

bool ServicesDistincts(void* premier, void* second, void* klass);
bool VueDeSessionSecondaire(int s, void* compositeur, void* panneauA, void* panneauB);

bool LieApiInstancesVues(HMODULE jeu);

bool LieApiCompositionVue(HMODULE jeu);

ContexteVisuelAnterieur EntreContexteVisuel(int demande, OrigineBascule origine = OrigineBascule::Autres);
void QuitteContexteVisuel(const ContexteVisuelAnterieur& avant);

bool LieApiStatiquesGeneriques(HMODULE jeu);
bool PrepareStatiquesGeneriques(int s);
void ChangeStatiquesGeneriques(int compte);
void LibereStatiquesGeneriques(int s = -1);
std::uint32_t PurgeDictionnairesVisualElementPanneau(void* panneauFerme);
std::uint32_t PurgeDictionnairesVisualElementDetachesSiPlanifie(std::uint64_t maintenantMs = 0, bool immediat = false);
std::uint32_t PurgeCacheSpritesPvSiPlanifie(std::uint64_t maintenantMs = 0, bool immediat = false);

void AppelAutomatePopupQuantite(void* automate, bool positionnement, const void* original, const void* methode);

std::uintptr_t AppelRacineDragAndDrop(void* manipulateur, const void* original, const void* methode);
std::uintptr_t AppelRacineMenuContextuel(void* service, const void* original, const void* methode);
void AppelAutomateDragCarteUi(void* automate, const void* original, const void* methode);
void AppelAutomateColorPicker(void* automate, const void* original, const void* methode);
void AppelAutomateFocusMenuContextuel(void* automate, const void* original, const void* methode);
void AppelAutomateVue(void* automate, AppelSession appel, const void* original, const void* methode);

void AppelInfobulleBanniereTimer(void* builder, const void* original, const void* methode);

void AppelAutomateServiceBus(void* automate, AppelSession appel, const void* original, const void* methode);
void AppelAutomateEtapePortageCombat(void* automate, const void* original, const void* methode);
void AppelAutomateAttenteJetonRelogin(void* automate, const void* original, const void* methode);
void AppelConstructeurEcranAuthBdc(void* evenement, bool autoConnect, bool showLoginUi,
                                   const void* original, const void* methode);
void AppelAjouteElementCarteUi(void* parent, void* enfant, const void* original, const void* methode);
void AppelRafraichitMarqueursCarteUi(void* carteUi, bool reconstruitTuiles, const void* original, const void* methode);
void DraineRafraichissementsCarteUi();
void AppelAfficheMinimapCarteUi(void* carteUi, bool flag, const void* original, const void* methode);
void AppelAfficheBanniereMinimap(void* carteUi, void* callback, const void* original, const void* methode);
void DraineAffichagesMinimapCarteUi();
void AppelPrepareInfobulleManipulateur(void* manipulateur, const void* original, const void* methode);

void AppelFlouPanneau(void* panneau, const void* original, const void* methode);

void AppelRafraichitSlotUi(void* slot, const void* original, const void* methode);

void AppelResetConsoleDebugEob(void* service, const void* original, const void* methode);

bool OuvreRacineVuesSecondaires(int s);
void RaccordeInstanceVue(int s, void* objet);

bool EstElementVisuel(void* cible);
bool InterfacePrendPointeur(int s, void* panneau, Coordonnees2 position);

void AppelleCycleVisuel(void* argument, void* compositeur, AppelSession appel, const void* original,
                        const void* methode);
void AppelEvenementVisuel(void* bus, std::uintptr_t suivant, void* message, AppelSession appel,
                         const void* original, const void* methode);

void* EcranAvecRacine(void* (*original)(const void*), const void* methode, void* racine);
std::uintptr_t AppelInterface(AppelSession appel, void* argument, void* proprietaire,
                             const void* original, const void* methode);
void ChargeVueAvecCalque(void* chargeur, void* asset, const void* original, const void* methode);
int SessionParentDeVue(void* interfaceVue, void** outParent = nullptr);
void ActiveVueAvecParent(void* instance, const void* original, const void* methode);
void* ParentPrefab(void* explicite);
std::uintptr_t CreePrefabVue(ParametresInstance* parametres, void* source, const void* original, const void* methode);

void PrepareInteractionAvecParent(void* automate, const void* original, const void* methode);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
