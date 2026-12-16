#pragma once

#include "runtime/runtime_state.h"
#include "engine_types.h"
#include "host/host_hooks.h"
#include "frame_sample.h"
#include "view_api.h"
#include "view_target.h"
#include "window_visibility.h"
#include "renderers/dib_buffers.h"
#include "session_abi.h"
#include "session_slots.h"
#include <array>
#include <bitset>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

struct PointeurApi {
    void* classeDonnees;
    const void* constructeurDonnees;
    void* champTypeSouris;
    void* champNombrePointeurs;
    const void* (*typesImbriques)(void*, void**);
    void* (*alloueObjet)(const void*);
    void* (*appelle)(const void*, void*, void**, void**);
    void (*litStatique)(void*, void*);
    void (*initialiseClasse)(void*);
    void* classeTypeSouris;
    void* classeIdentifiantPointeur;
    void* classeTextElement;
    bool (*texteLectureSeule)(void*, const void*);
    void* (*panneau)(void*, const void*);
    void* (*panneauRayonNatif)(void*, const void*);
    void* (*panneauDuPointeur)(int, int, const void*);
    Coordonnees3 (*versPanneau)(void*, Coordonnees2, const void*);
    void (*quittePanneau)(void*, int, const void*);
    void (*envoie)(void*, void*, int, const void*);
    void* (*controleurFocus)(void*, const void*);
    void* (*elementFocusFeuille)(void*, const void*);
    void (*cibleEvenement)(void*, void*, const void*);
    bool (*propagationArretee)(void*, const void*);
    void (*presseBouton)(int, int, const void*);
    void (*relacheBouton)(int, int, const void*);
    void (*relacheTous)(int, const void*);
    void (*type)(void*, void*, const void*);
    void (*identifiant)(void*, int, const void*);
    void (*sourisPrincipale)(void*, bool, const void*);
    void (*bouton)(void*, int, const void*);
    void (*boutons)(void*, int, const void*);
    void (*clics)(void*, int, const void*);
    void (*modificateurs)(void*, int, const void*);
    void (*position)(void*, Coordonnees3, const void*);
    void (*positionLocale)(void*, Coordonnees3, const void*);
    void (*deplacement)(void*, Coordonnees3, const void*);
    std::array<EvenementUnity, 4> evenements;
    EvenementUnity toucheAppui;
    EvenementUnity toucheRelache;
    void* (*creeMolette)(const Coordonnees3*, void*, const void*);
    const void* libereMolette;
};

constexpr size_t MAX_READBACKS = 3;

struct VueSecondaire {
    HWND window;
    HWND fenetrePrincipale;
    void* compositorHandle;
    void* textureHandle;
    void* panneauHandle;
    void* panneauPrincipalHandle;
    void* donneesPointeurHandle;
    void* cameraHandle;
    ViewTarget renderTarget;
    int identifiantPointeur;
    int boutonsWin32;
    int boutonsUnity;
    bool surveilleSortie;
    Coordonnees2 dernierePositionWin32;
    POINT dernierPointClientWin32;
    bool dernierPointClientConnu;
    ULONGLONG dernierRelacheGaucheMs;
    POINT pointRelacheGauche;
    int dernierNombreClicsGauche;
    Coordonnees3 dernierePositionUnity;
    bool positionUnityConnue;
    std::array<EvenementFenetre, 32> entrees;
    size_t nombreEntrees;
    std::uint64_t prochaineSequenceEntree;
    std::array<EvenementClavierUi, 64> entreesClavierUi;
    size_t nombreEntreesClavierUi;
    bool champTexteActif;
    bool journaliseSaisieTexte;
    BITMAPINFO bitmap;
    DibBuffers tampons;
    size_t tamponAffiche;
    size_t bytes;
    bool hasFrame;
    bool lectureEnEchec;
    std::array<Readback, MAX_READBACKS> readbacks;
    size_t readbackDebut;
    size_t readbackCompte;
    LONGLONG frequenceCompteur;
    FrameSample frameSample;
    FrameSample foregroundSample;
    int cadenceActive;
    bool cadenceActiveConnue;
    ULONGLONG ouverture;
    bool journaliseInterfaceEnCarte;
    bool initD3D12Differee;
    unsigned essaisInitD3D12;
    unsigned recuperationsD3D12;
    ULONGLONG prochainEssaiD3D12Ms;
    std::uint32_t cibleLargeurClient;
    std::uint32_t cibleHauteurClient;
    ULONGLONG dernierResizeClientMs;
    ULONGLONG prochainResizeEssaiMs;
    unsigned textureResizeRetries;
    bool viewportPending;
    unsigned viewportRetries;
    bool viewportAfterLayout;
    unsigned viewportLayoutRetries;
    void* textureRemplaceeHandle;
    ULONGLONG libereTextureRemplaceeMs;
    bool journaliseEchecD3D12;
    bool journaliseLectureIgnoree;
    bool doitRendreTrame;
    std::uint64_t dernieresImagesPresentees;
    HCURSOR dernierCurseur;
};

inline PointeurApi pointeurApi{};
inline std::array<VueSecondaire, MAX_SESSIONS> vues{};
inline std::uint64_t compteurTramesRendu = 0;
inline HWND fenetrePrincipaleUnity = nullptr;
inline int cadenceActiveUnity = -1;
inline bool cadenceActiveUnityConnue = false;
inline int dernierFocusCadence = SESSION_INDETERMINEE;

inline void* primaryHandle = nullptr;
inline bool vueApiReady = false;
inline bool pointeurApiPret = false;
inline const wchar_t* WindowClassName() { return GetHostConfig().secondaryWindowClass; }
constexpr int BGRA32 = 0x0e;
inline void* const* curseurManagerUnitySlot = nullptr;

template <class Fn>
bool BindMethod(void* klass, const char* name, int arguments, Fn& function) {
    return klass && BindMethod(vueApi.method(klass, name, arguments), function);
}

bool LiePointeurApi(HMODULE jeu);
bool BindVueApi(HMODULE game);

void MemoriseEntree(int s, const EvenementFenetre& entree);
void EnregistrePointeur(int s, HWND window, UINT message, WPARAM keys, LPARAM coordonnees);
LRESULT CALLBACK VueWndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
void* PanneauSecondaireCourant(int s);
int SessionDuPanneau(void* panneau);
bool EcarteRayonPanneauNatif(void* receveur);
bool DistribuePointeur(int s, void* panneau, void* donnees, const EvenementFenetre& entree);
void ActualiseClics(int s);
void LibereVue(int s, bool distribueAnnulation = true);
BOOL CALLBACK TrouveFenetreUnity(HWND fenetre, LPARAM resultat);
void ReprendIconesFenetre(HWND fenetreA, HWND fenetreB);
HWND CreeFenetreSecondaire(int s, int largeur, int hauteur);
bool OuvreVue(int s, void* compositeur, void* cameraA, void* panneauA, void* cameraB, void* panneauB);
void TermineRenduVue(int s);
void ArreteVueSurException(int s);

void AppelGardeCurseurDofus(std::uintptr_t arg0, std::uintptr_t arg1, AppelSession appel,
                            const void* original, const void* methode);

std::uintptr_t AppelFenetreSessionHwnd(const void* original, const void* methode);
void AppelTitreFenetreEyb(void* service, void* titre, const void* original, const void* methode);
void AppelAutomateIconeFenetreEyb(void* automate, const void* original, const void* methode);

void EnregistreClavierUi(int s, HWND window, UINT message, WPARAM wParam, LPARAM lParam);
void ActualiseSaisieClavierUi(int s);
bool EstElementTexteUi(void* cible);

void InitialiseCurseurUnity();
HCURSOR CurseurCourantUnity();

void AppelFocusApplicationCompositeur(void* compositeur, bool aLeFocus, const void* original, const void* methode);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
