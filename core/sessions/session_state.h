#pragma once

#include "runtime/runtime_state.h"
#include "session_abi.h"
#include "session_slots.h"
#include <array>
#include <string_view>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

inline std::atomic<int> nombreSessionsCibles{2};

struct ApiSession {
    void* classeCompositeur;
    void* classeDocument;
    void* classeLien;
    void* lienPrimaireStatique;
    void* champBusCompositeur;
    void* champBusConnexion;
    void* classeSecondaireConnexion;
    void* classeServiceChat;
    void* classeFournisseurChat;
    void* champBusChat;
    void* champFournisseurChat;
    void* (*objetDocument)(void*, const void*);
    void* (*reglagesDocument)(void*, const void*);
    void (*affecteReglages)(void*, void*, const void*);
    void* (*dupliqueObjet)(void*, const void*);
    bool (*lienOuvert)(void*, const void*);
    void (*fermeLien)(void*, const void*);
    void* (*ouvreLien)(void*, void*, const void*);
    void* (*jeton)(void*, void*, int, const void*);
    void* (*reglage)(void*, void*, void*, const void*);
    void* (*identite)(void*, void*, const void*);
    void* (*langue)(void*, void*, const void*);
    void* (*miseAJour)(void*, void*, const void*);
    void* (*changeLangue)(void*, void*, void*, const void*);
};

struct SessionSecondaire {
    void* compositeur;
    void* bus;
    void* lien;
    void* racine;
    void* documentA;
    void* documentB;
    // Each session owns these references until shutdown because async calls can span Unity frames.
    std::array<void*, 6> references;
};

inline ApiSession apiSession{};
inline bool apiSessionPrete = false;
inline OptionsSecondaires* optionsSecondaires = nullptr; // Shared array of MAX_SECONDAIRES slots.
inline OptionsSecondaires* OptionsDeSession(int s) {
    return (optionsSecondaires && EstSessionSecondaire(s)) ? &optionsSecondaires[s - 1] : nullptr;
}
inline std::array<SessionSecondaire, MAX_SESSIONS> sessionsSecondaires{};
inline std::array<std::atomic<const SessionSecondaire*>, MAX_SESSIONS> sessionsPubliees{};
inline thread_local void* racineChargementCourante = nullptr;
struct FournisseurChatSession { void* reference; int session; };
inline SRWLOCK verrouChat = SRWLOCK_INIT;
inline std::array<FournisseurChatSession, 64> fournisseursChat{};
inline std::atomic<bool> chatSansProprietaire{false};

// UniTask and Awaiter layouts from IL2CPP 3.7.14.18 metadata.
struct TacheZaap {
    void* source;
    std::int16_t jeton;
};
static_assert(sizeof(TacheZaap) == 16);

enum class EtatAmorcage { Disponible, Liaison, AttenteInterface, Composition, EnService, AArreter, Termine };
enum class PreparationCompositeur { Attendre, Refusee, Demarree };

struct ApiAmorcage {
    const void* (*typeClasse)(void*);
    void* (*objetType)(const void*);
    void* (*chaine)(const char*);
    void (*leveException)(void*);
    void (*ecritChamp)(void*, void*, void*);
    void (*ecritReference)(void*, void*, void*);
    const void* constructeurLien;
    void* classeParametres;
    bool (*parametresValides)(void*, const void*);
    bool (*chainesEgales)(void*, void*, const void*);
    int (*etatTache)(TacheZaap*, const void*);
    void (*resultatTache)(TacheZaap*, const void*);
    void* classeObjet;
    void* classeException;
    void* classeCanvas;
    const void* constructeurObjet;
    const void* constructeurException;
    void* (*tagInterfacePrimaire)(const void*);
    void* (*trouveObjet)(void*, const void*);
    void* (*litComposant)(void*, void*, const void*);
    void* (*ajouteComposant)(void*, void*, const void*);
    bool (*objetActif)(void*, const void*);
    void (*activeObjet)(void*, bool, const void*);
    void (*conserveObjet)(void*, const void*);
    void* (*litUxml)(void*, const void*);
    void (*affecteUxml)(void*, void*, const void*);
    void* (*cameraPrincipale)(const void*);
    void (*modeCanvas)(void*, int, const void*);
    void (*cameraCanvas)(void*, void*, const void*);
};

struct AmorcageSecondaire {
    std::atomic<EtatAmorcage> etat{EtatAmorcage::Disponible};
    ULONGLONG echeance;
    ULONGLONG prochainEssaiInterface;
    void* lien;
    void* referenceLien;
    TacheZaap tache;
    void* referenceTache;
    void* objetInterface;
    void* objetCameraB;
    void* objetCompositeur;
    void* compositeur;
    void* documentA;
    void* documentB;
    void* cameraB;
    void* panneauB;
    void* viewportHandle;
    void* texture;
    void* progression;
    void* referenceErreur;
    const char* etape;
};

struct ParametresLanceurSession {
    bool pret;
    bool tente;
    std::array<std::array<char, 256>, 5> valeurs;
};

struct AddedAccountLaunch {
    std::array<std::array<char, 256>, 5> launchFields;
    std::array<char, 65> deviceHash;
    std::array<char, 41> unityId;
};
static_assert(sizeof(AddedAccountLaunch) == 5 * 256 + 65 + 41);

inline ApiAmorcage apiAmorcage{};
inline std::array<AmorcageSecondaire, MAX_SESSIONS> amorcages{}; // Unity thread only.
inline std::array<ParametresLanceurSession, MAX_SESSIONS> parametresLanceurSessions{};
inline std::array<std::atomic<void*>, MAX_SESSIONS> erreursSessionFermee{};
inline bool apiAmorcagePrete = false;
inline std::atomic<bool> hotAttachActif{false};
inline HANDLE threadHotAttach = nullptr;
inline SRWLOCK verrouHotAttach = SRWLOCK_INIT;
constexpr ULONGLONG DELAI_LIAISON_MS = 45000;
constexpr ULONGLONG DELAI_COMPOSITION_MS = 120000;

inline SRWLOCK verrouBusPrimaire = SRWLOCK_INIT;
inline void* referenceBusPrimaire = nullptr;
inline thread_local int compteChatConstruction = -1;
inline bool pageBoutiqueBObservee = false;
inline bool contextesComptesDemandes = false;
inline std::atomic<bool> apiComptesPrete{false};

struct ParametresParTravailleur {
    void* travailleur;
    void* parametres;
};

inline thread_local void** parametresLiaisonCourante = nullptr;
inline SRWLOCK verrouParametresPrimaires = SRWLOCK_INIT;
inline ParametresParTravailleur parametresPrimaires{};

bool LieApiSession();

bool EnregistreSessionSecondaire(int s, void* compositeur, void* documentA, void* documentB, void* lien);

bool LieApiAmorcage(HMODULE jeu);

int SessionProprietaireSecondaire(void* service, void* champBus);

int SessionDuCompositeur(void* compositeur);
int SessionDuBusVisuel(void* bus);

void AppelAutomateReseauGzk(void* cible, AppelSession appel, const void* original, const void* methode);
void DraineFilesReseauDifferees();
void LibereFileReseauDifferee(int s);

void AppelEvenementReseau(void* bus, void* type, void* message, void* gyg, void* gyh, const void* original);

int CompteDuRegistreServices(void* registre);

int EntierParametre(void* parametres, const char* nom);
void LibereParametresPrimaires();
std::uintptr_t AppelParametresLiaison(void* argument, void* travailleur, AppelSession appel,
                                     const void* original, const void* methode);
void* ParametresLiaisonPrimaire();
bool ParametresDistincts(void* parametres);
bool DemarreLiaisonSecondaire(int s, void* parametres);
void DemarreServeurHotAttach();
bool StageFirstLauncherAccount(std::string_view request);
void DemarreDepuisLanceur();
bool HasPendingAccountRequest();

PreparationCompositeur PrepareCompositeurSecondaire(int s);
bool RaccordeCompositeurSecondaire(int s, void* compositeur, void* progression);
void ArreteAmorcage(int s);
void AvanceAmorcage(void* compositeur);
void AssocieFournisseurChat(void* fournisseur, int s);
int SessionFournisseurChat(void* fournisseur);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
