#pragma once

#include <cstdint>

namespace shared_engine {

struct Coordonnees2 { float x, y; };
struct Coordonnees3 { float x, y, z; };
struct RectangleUnity { float x, y, largeur, hauteur; };

enum class Entree { Appui, Relache, Deplace, Annule, Quitte, Molette };

struct EvenementFenetre {
    Entree type;
    Coordonnees2 position;
    int bouton;
    int boutons;
    int nombreClics;
    int modificateurs;
    Coordonnees2 molette{};
    std::uint64_t sequence{};
};

struct EvenementClavierUi {
    bool appui;
    std::uint16_t caractere;
    int codeTouche;
    int modificateurs;
};

struct EvenementUnity {
    const void* cree;
    const void* libere;
};

} // namespace shared_engine
