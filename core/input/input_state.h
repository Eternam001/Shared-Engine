#pragma once

#include "runtime/runtime_state.h"
#include "engine_types.h"
#include "session_abi.h"
#include "session_slots.h"
#include <array>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

// InputSystem value type layouts verified against 3.7.14.18.
using UtilisateurEntrees = std::uint32_t;
struct ListePeripheriques { void* tableau; int debut; int longueur; };
struct FiltrePeripheriques { bool present; ListePeripheriques liste; };
struct CorrespondancePeripherique { bool presente; void* motifs; };
struct EnteteEtatUnity {
    std::uint32_t type{0x53544154}; // STAT
    std::uint16_t taille;
    std::uint16_t peripherique;
    double temps;
    std::int32_t evenement;
    std::uint32_t format;
};

struct EvenementClavierUnity {
    EnteteEtatUnity entete{0x53544154, 40, 0, 0.0, 0, 0x4b455953}; // KEYS
    std::array<std::uint8_t, 16> etat;
};

struct EtatSourisUnity {
    Coordonnees2 position;
    Coordonnees2 delta;
    Coordonnees2 molette;
    std::uint16_t boutons;
    std::uint16_t affichage;
    std::uint16_t clics;
};

struct EvenementSourisUnity {
    EnteteEtatUnity entete{0x53544154, 0, 0, 0.0, 0, 0x4d4f5553}; // MOUS
    EtatSourisUnity etat;
};

static_assert(sizeof(ListePeripheriques) == 16 && sizeof(FiltrePeripheriques) == 24
    && sizeof(CorrespondancePeripherique) == 16 && sizeof(EvenementClavierUnity) == 40
    && sizeof(EnteteEtatUnity) == 24 && offsetof(EvenementClavierUnity, etat) == 24
    && offsetof(EvenementSourisUnity, etat) == 24 && sizeof(EtatSourisUnity) == 32
    && offsetof(EtatSourisUnity, boutons) == 24 && offsetof(EtatSourisUnity, clics) == 28);

struct ApiClavier {
    void* classeClavier;
    void* classeLecteur;
    void* champBus;
    void* champUtilisateur;
    void* (*actions)(void*, const void*);
    void (*basculeAutomatique)(void*, bool, const void*);
    UtilisateurEntrees (*utilisateur)(void*, const void*);
    FiltrePeripheriques (*peripheriques)(void*, const void*);
    bool (*utilisateurValide)(UtilisateurEntrees*, const void*);
    UtilisateurEntrees (*associePeripherique)(void*, UtilisateurEntrees, int, const void*);
    void (*associeActions)(UtilisateurEntrees*, void*, const void*);
    void (*enregistreDisposition)(void*, void*, CorrespondancePeripherique, const void*);
    void* (*ajoutePeripherique)(void*, void*, void*, const void*);
    void (*retirePeripherique)(void*, const void*);
    int (*identifiantPeripherique)(void*, const void*);
    bool (*peripheriqueActif)(void*, const void*);
    bool (*resteActifSansFocusUnity)(void*, const void*);
    void (*activePeripherique)(void*, const void*);
    void* (*clavierCourant)(const void*);
    void (*rendCourant)(void*, const void*);
    void (*appliqueEtat)(void*, void*, int, const void*);
    void (*etatTouche)(void*, int, bool, const void*);
    void* (*controleTouche)(void*, int, const void*);
    bool (*toucheEnfoncee)(void*, const void*);
    void (*tempsEvenement)(void*, double, const void*);
    double (*tempsEntrees)(const void*);
    void* classeInputCustomEvent;
    void* champFocusTexteInput;
    bool (*focusTexteActif)(const void*);
};

struct ToucheFenetre { std::uint8_t touche; bool appui; std::uint64_t sequence{}; };
struct ClavierSecondaire {
    void* lecteurA;
    void* lecteurB;
    void* peripherique;
    void* clavierA;
    void* serviceB;
    void* souris;
    std::array<ToucheFenetre, 64> touches;
    size_t nombreTouches;
    EvenementClavierUnity evenement;
    bool efface;
    bool restaureCourant;
    bool appariementRefuse;
    ULONGLONG prochainEssaiAppariement;
    bool journaliseUneTouche;
    bool journaliseLecteurs;
    bool journaliseInactif;
    bool journaliseInventaire;
};

struct ApiSouris {
    void* classe;
    void* (*courante)(const void*);
    void (*fixeCourante)(void*, const void*);
    void* (*pointeurCourant)(const void*);
    void (*fixePointeurCourant)(void*, const void*);
    std::uint16_t tailleEvenement;
};

struct PeripheriquesCourants {
    void* souris;
    void* pointeur;
};

struct SourisSecondaire {
    EvenementSourisUnity evenement;
    bool positionConnue;
    bool journaliseMolette;
    bool journaliseLecture;
};

inline ApiClavier apiClavier{};
inline void* lecteurEntreesA = nullptr;
inline void* clavierPhysiqueA = nullptr;
inline std::array<ClavierSecondaire, MAX_SESSIONS> claviers{};
inline ApiSouris apiSouris{};
inline std::array<SourisSecondaire, MAX_SESSIONS> sourisSecondaires{};
inline bool apiClavierPrete = false;
inline bool apiSourisPrete = false;
inline bool dispositionClavierBEnregistree = false;
inline bool dispositionSourisBEnregistree = false;
inline thread_local int traiteToucheDeSession = 0;
inline thread_local bool ajoutPeripheriquePriveEnCours = false;
inline thread_local PeripheriquesCourants peripheriquesHorsContexte{};

bool LieApiClavier(HMODULE jeu);
bool LieApiSouris(HMODULE jeu);
void AnnuleClavier(int s);
std::uint8_t ToucheUnity(WPARAM touche, LPARAM details);
void EnregistreClavier(int s, HWND window, UINT message, WPARAM touche, LPARAM details);
void** ElementsPeripheriques(FiltrePeripheriques filtre);
PeripheriquesCourants LitPeripheriquesCourants();
void FixePeripheriquesCourants(PeripheriquesCourants peripheriques);

bool ApparieClavier(int s);
void AppliqueEtatClavier(int s, void* clavier, EvenementClavierUnity& evenement);
void ActualiseClavier(int s);
bool AClicCarteEnAttente(int s);
void ActualiseEntreesFenetre(int s);
void SynchroniseFocusClavierPartage();
void LibereClavier(int s, bool gardeLecteurs = false);

bool PositionFenetreSession(int s, Coordonnees3& position);
bool AppliquePositionSourisTemporaire(int s, Coordonnees2 position, EtatSourisUnity& precedent);
bool AppliqueEtatSourisTemporaire(int s, Coordonnees2 position, std::uint16_t boutons, EtatSourisUnity& precedent);
void RestaureEtatSouris(int s, const EtatSourisUnity& precedent);

void ActualiseSouris(int s);
void AppelleLecteurSouris(void* service, std::uintptr_t suivant, AppelSession appel, const void* original,
                         const void* methode);
void AppelSourisCarte(void* service, std::uintptr_t suivant, AppelSession appel, const void* original,
                     const void* methode);

void AppelDistributionSouris(void* evenement, void* panneau, int identifiantPointeur, std::uintptr_t position,
                             AppelSession appel, const void* original, const void* methode);
void AppelNotifieChangementPeripheriqueEntree(void* peripherique, int changement, const void* original,
                                             const void* methode);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
