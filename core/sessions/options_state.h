#pragma once

#include "runtime/runtime_state.h"
#include "session_slots.h"
#include <array>
#include <vector>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

enum class TypeOptionPartagee : std::uint8_t { Booleen, Entier, Slider };

struct ChampOptionPartagee {
    void* champConteneur;
    void* champValeur;
    void* champNotify;
    const void* methodeSet;
    TypeOptionPartagee type;
    bool estFps;
    bool estAudio;
};

struct ApiEtatOptions {
    void* cache;
    void* bus;
    std::array<void*, 2> conteneurs;
    std::array<void*, 3> champsTemoins;
    void* (*champSuivant)(void*, void**);
    const void* (*typeChamp)(const void*);
    int (*drapeauxChamp)(const void*);
    size_t (*offsetChamp)(void*);
    void* classeSliderValue;
    void* champSliderMute;
    void* champSliderValue;
    size_t offsetSliderMute;
    size_t offsetSliderValue;
    const void* methodeSaveAll;
    std::vector<ChampOptionPartagee> optionsPartagees;
};

constexpr size_t OFFSET_PORTEE_OPTION = 0x10;

struct ReferenceOption {
    std::uintptr_t adresse;
    void* reference;
};

struct ConteneurOptionsB {
    void* reference;
    std::vector<ReferenceOption> options;
};

inline ApiEtatOptions apiEtatOptions{};
inline bool apiEtatOptionsPrete = false;
inline std::array<std::array<ConteneurOptionsB, 2>, MAX_SESSIONS> conteneursOptionsSessions{};
inline std::array<void*, MAX_SESSIONS> cacheOptionsSessions{};
inline std::array<std::uint8_t, 3> temoinsOptionsA{};
inline std::array<std::uint8_t, 3> derniersTemoinsOptionsEcrits{};
inline int temoinsOptionsActifs = 0;
inline bool temoinsOptionsSynchronises = false;
inline bool optionBObservee = false;
inline bool sauvegardeConteneurBObservee = false;
inline bool synchroOptionsPartageesObservee = false;
inline bool synchroOptionDirecteObservee = false;

bool LieApiEtatOptions(HMODULE jeu);
void SuitConteneurOptionsB(ConteneurOptionsB& suivi, void* conteneur);
void SuitOptionsDeSession(void* cache);
int SessionDeOption(void* option);
int SessionDeConteneurOptions(void* conteneur);
void SauvegardeOptionsSessionFermee(int s);

void SynchroniseTemoinsOptions(int cible);
void ReinitialiseOptionsSession(int s);

std::uintptr_t AppelChargeConteneursOptions(void* cache, int portee, const void* original, const void* methode);
void AppelSauvegardeOptions(void* cache, bool createBackup, const void* original, const void* methode);
void AppelSauvegardeConteneurOptionsJson(void* conteneur, const void* original, const void* methode);
void AppelEcritOptionJson(void* option, std::uintptr_t valeur, const void* original, const void* methode);

void AppelArretJeuOptions(void* cache, const void* original, const void* methode);
void AppelInitOngletOptions(void* onglet, bool force, bool joueurConnecte, int categorie,
                            const void* original, const void* methode);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
