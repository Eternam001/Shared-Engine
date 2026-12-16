#include "input_state.h"
#include "presentation/renderers/gdi_presenter.h"
#include "world/map_state.h"
#include "sessions/session_state.h"
#include "sessions/session_cleanup_policy.h"
#include "sessions/ui_state.h"
#include "presentation/view_state.h"
#include "world/world_state.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <windowsx.h>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

void AnnuleClavier(int s) {
    if (!EstSessionSecondaire(s)) return;
    auto& cl = claviers[s];
    cl.nombreTouches = 0;
    const auto& etat = cl.evenement.etat;
    cl.efface = std::any_of(etat.begin(), etat.end(), [](std::uint8_t bits) { return bits != 0; });
}


std::uint8_t ToucheUnity(WPARAM touche, LPARAM details) {
    const auto code = static_cast<unsigned>((static_cast<UINT_PTR>(details) >> 16) & 0x7f);
    const bool etendue = (details & (1L << 24)) != 0;
    if (touche == VK_PAUSE) return 76;
    if (touche == VK_SNAPSHOT) return 74;
    // Unity Key uses physical positions. Set 1 scan codes preserve bindings across layouts.
    constexpr std::array<std::uint8_t, 89> normales{
        0, 60, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 13, 14, 65, 3,
        31, 37, 19, 32, 34, 39, 35, 23, 29, 30, 11, 12, 2, 55, 15, 33,
        18, 20, 21, 22, 24, 25, 26, 6, 5, 4, 51, 10, 40, 38, 17, 36,
        16, 28, 27, 7, 8, 9, 52, 79, 53, 1, 72, 94, 95, 96, 97, 98,
        99, 100, 101, 102, 103, 73, 75, 91, 92, 93, 81, 88, 89, 90, 80, 85,
        86, 87, 84, 82, 0, 0, 106, 104, 105,
    };
    if (!etendue) {
        if (touche >= VK_F13 && touche <= VK_F24) return static_cast<std::uint8_t>(112 + touche - VK_F13);
        return code < normales.size() ? normales[code] : 0;
    }
    switch (code) {
    case 0x1c: return 77; // Numpad Enter
    case 0x1d: return 56;
    case 0x35: return 78;
    case 0x38: return 54;
    case 0x47: return 68;
    case 0x48: return 63;
    case 0x49: return 67;
    case 0x4b: return 61;
    case 0x4d: return 62;
    case 0x4f: return 69;
    case 0x50: return 64;
    case 0x51: return 66;
    case 0x52: return 70;
    case 0x53: return 71;
    case 0x5b: return 57;
    case 0x5c: return 58;
    case 0x5d: return 59;
    default: return 0;
    }
}


void EnregistreClavier(int s, HWND window, UINT message, WPARAM touche, LPARAM details) {
    if (!EstSessionSecondaire(s)) return;
    auto& v = vues[s];
    auto& cl = claviers[s];
    if (window != v.window || !v.hasFrame || GetForegroundWindow() != window || !cl.peripherique) return;
    if (touche == VK_F4 && (details & (1L << 29))) return; // Windows handles Alt+F4.
    const bool appui = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
    // Keep printable keys out of game shortcuts while editing text. ChatView
    // still needs the Up and Down shortcuts for message history.
    if (appui && v.champTexteActif
        && touche != VK_ESCAPE && touche != VK_RETURN
        && touche != VK_UP && touche != VK_DOWN
        && touche != VK_SHIFT && touche != VK_LSHIFT && touche != VK_RSHIFT
        && touche != VK_CONTROL && touche != VK_LCONTROL && touche != VK_RCONTROL
        && touche != VK_MENU && touche != VK_LMENU && touche != VK_RMENU) {
        return;
    }
    if (appui && (details & (1L << 30))) return;
    const std::uint8_t code = ToucheUnity(touche, details);
    if (!code) return;
    if (cl.nombreTouches == cl.touches.size()) AnnuleClavier(s);
    cl.touches[cl.nombreTouches++] = {code, appui, ++v.prochaineSequenceEntree};
}


void** ElementsPeripheriques(FiltrePeripheriques filtre) {
    const auto& liste = filtre.liste;
    if (!filtre.present || !liste.tableau || liste.debut < 0 || liste.longueur <= 0
        || static_cast<std::uint64_t>(liste.debut) + liste.longueur > apiMonde.tailleTableau(liste.tableau)) return nullptr;
    return reinterpret_cast<void**>(static_cast<char*>(liste.tableau) + apiMonde.enteteTableau()) + liste.debut;
}


static void* ActionsDuLecteur(void* reference) {
    void* lecteur = reference ? vueApi.target(reference) : nullptr;
    return InstanceVivante(lecteur, apiClavier.classeLecteur) ? apiClavier.actions(lecteur, nullptr) : nullptr;
}


static bool LecteursDistincts(int s, void* actions, void* clavier = nullptr, void* souris = nullptr) {
    const bool neutre = HoteUnityNeutre();
    // A neutral host may have no PlayerInput. Check isolation between account windows.
    for (int k = 0; k < (neutre ? MAX_SESSIONS : 1); ++k) {
        if (k == s) continue;
        void* autres = ActionsDuLecteur(k == 0 ? lecteurEntreesA : claviers[k].lecteurB);
        if (!autres) {
            if (!neutre) return false;
            continue;
        }
        if (actions == autres) return false;
        if (!clavier) continue;
        const auto filtre = apiClavier.peripheriques(autres, nullptr);
        void** peripheriques = ElementsPeripheriques(filtre);
        if (!peripheriques) {
            if (!neutre) return false;
            continue;
        }
        void** fin = peripheriques + filtre.liste.longueur;
        if (std::find(peripheriques, fin, clavier) != fin || (souris && std::find(peripheriques, fin, souris) != fin))
            return false;
    }
    return true;
}


static bool PeripheriquesIsoles(int s, void* clavier, void* souris) {
    void* actions = ActionsDuLecteur(claviers[s].lecteurB);
    if (!clavier || !actions) return false;
    const auto filtre = apiClavier.peripheriques(actions, nullptr);
    void** peripheriques = ElementsPeripheriques(filtre);
    return peripheriques && filtre.liste.longueur == (souris ? 2 : 1) && peripheriques[0] == clavier
        && (!souris || peripheriques[1] == souris) && LecteursDistincts(s, actions, clavier, souris);
}


PeripheriquesCourants LitPeripheriquesCourants() {
    return {apiSouris.courante(nullptr), apiSouris.pointeurCourant(nullptr)};
}


void FixePeripheriquesCourants(PeripheriquesCourants peripheriques) {
    apiSouris.fixeCourante(peripheriques.souris, nullptr);
    apiSouris.fixePointeurCourant(peripheriques.pointeur, nullptr);
}


void ApparieSouris(int s, void* clavier, UtilisateurEntrees utilisateur) {
    if (!apiSourisPrete || !EstSessionSecondaire(s)) return;
    auto& cl = claviers[s];
    auto& sou = sourisSecondaires[s];
    const char* disposition = GetHostConfig().inputMouseLayoutName;
    if (!dispositionSourisBEnregistree) {
        void* json = apiAmorcage.chaine(GetHostConfig().inputMouseLayoutJson);
        apiClavier.enregistreDisposition(json, nullptr, {}, nullptr);
        dispositionSourisBEnregistree = true;
    }
    const auto peripheriquesAvant = LitPeripheriquesCourants();
    void* souris = nullptr;
    {
        ScopedBoolFlag gardeAjoutPrive(ajoutPeripheriquePriveEnCours);
        souris = apiClavier.ajoutePeripherique(apiAmorcage.chaine(disposition), nullptr, nullptr, nullptr);
    }
    FixePeripheriquesCourants(peripheriquesAvant);
    if (!souris) return;
    const int id = apiClavier.identifiantPeripherique(souris, nullptr);
    void* handle = vueApi.keep(souris, false);
    if (handle && id > 0 && id <= UINT16_MAX && apiClavier.resteActifSansFocusUnity(souris, nullptr)) {
        constexpr int sansSelectionCompte = 2;
        apiClavier.associePeripherique(souris, utilisateur, sansSelectionCompte, nullptr);
        if (PeripheriquesIsoles(s, clavier, souris)) {
            cl.souris = handle;
            sou.evenement.entete.taille = apiSouris.tailleEvenement;
            sou.evenement.entete.peripherique = static_cast<std::uint16_t>(id);
            LogVerbose("input=mouse_paired");
            return;
        }
    }
    apiClavier.retirePeripherique(souris, nullptr);
    if (handle) vueApi.release(handle);
    Log("input=mouse_pairing_rejected");
}


bool ApparieClavier(int s) {
    if (!EstSessionSecondaire(s)) return false;
    auto& cl = claviers[s];
    if (!cl.lecteurB || cl.appariementRefuse) return false;
    if (cl.prochainEssaiAppariement && GetTickCount64() < cl.prochainEssaiAppariement) return false;
    auto& apiEntrees = apiClavier;
    void* lecteurS = vueApi.target(cl.lecteurB);
    if (!InstanceVivante(lecteurS, apiEntrees.classeLecteur)) return false;
    void* actionsS = apiEntrees.actions(lecteurS, nullptr);
    if (!actionsS || !LecteursDistincts(s, actionsS)) return false;

    void* clavierA = nullptr;
    if (void* actionsA = ActionsDuLecteur(lecteurEntreesA)) {
        const auto filtreA = apiEntrees.peripheriques(actionsA, nullptr);
        if (void** peripheriquesA = ElementsPeripheriques(filtreA)) {
            for (int i = 0; !clavierA && i < filtreA.liste.longueur; ++i) {
                void* peripherique = peripheriquesA[i];
                for (void* classe = peripherique ? api.objectGetClass(peripherique) : nullptr;
                     classe; classe = api.classGetParent(classe)) {
                    if (classe != apiEntrees.classeClavier) continue;
                    clavierA = peripherique;
                    break;
                }
            }
        }
    }
    const bool neutre = HoteUnityNeutre();
    if (!clavierA && !neutre) return false;
    void* clavierAvant = clavierA ? clavierA : (apiEntrees.clavierCourant ? apiEntrees.clavierCourant(nullptr) : nullptr);
    const char* disposition = GetHostConfig().inputKeyboardLayoutName;
    if (!dispositionClavierBEnregistree) {
        void* json = apiAmorcage.chaine(GetHostConfig().inputKeyboardLayoutJson);
        apiEntrees.enregistreDisposition(json, nullptr, {}, nullptr);
        dispositionClavierBEnregistree = true;
    }
    void* clavier = nullptr;
    {
        ScopedBoolFlag gardeAjoutPrive(ajoutPeripheriquePriveEnCours);
        clavier = apiEntrees.ajoutePeripherique(apiAmorcage.chaine(disposition), nullptr, nullptr, nullptr);
    }
    if (!clavier) return false;
    if (clavierAvant) apiEntrees.rendCourant(clavierAvant, nullptr);
    const int id = apiEntrees.identifiantPeripherique(clavier, nullptr);
    if (!apiEntrees.resteActifSansFocusUnity(clavier, nullptr) || id <= 0 || id > UINT16_MAX) {
        cl.appariementRefuse = true;
        apiEntrees.retirePeripherique(clavier, nullptr);
        Log("input=keyboard_layout_rejected");
        return false;
    }
    if (clavierA && (!clavierPhysiqueA || vueApi.target(clavierPhysiqueA) != clavierA)) {
        if (clavierPhysiqueA) vueApi.release(clavierPhysiqueA);
        clavierPhysiqueA = vueApi.keepWeak(clavierA, false);
    }
    cl.clavierA = clavierA ? vueApi.keepWeak(clavierA, false) : nullptr;
    cl.peripherique = vueApi.keep(clavier, false);
    if ((!neutre && !cl.clavierA) || !cl.peripherique) {
        apiEntrees.retirePeripherique(clavier, nullptr);
        if (cl.clavierA) vueApi.release(cl.clavierA);
        if (cl.peripherique) vueApi.release(cl.peripherique);
        cl.clavierA = cl.peripherique = nullptr;
        cl.appariementRefuse = true;
        return false;
    }
    constexpr int sansSelectionCompte = 2, retirePeripheriquesPrecedents = 8;
    auto utilisateur = apiEntrees.utilisateur(lecteurS, nullptr);
    if (!apiEntrees.utilisateurValide(&utilisateur, nullptr)) utilisateur = {};
    utilisateur = apiEntrees.associePeripherique(clavier, utilisateur,
        sansSelectionCompte | retirePeripheriquesPrecedents, nullptr);
    apiAmorcage.ecritChamp(lecteurS, apiEntrees.champUtilisateur, &utilisateur);
    apiEntrees.associeActions(&utilisateur, actionsS, nullptr);
    if (!PeripheriquesIsoles(s, clavier, nullptr)) {
        LibereClavier(s, true);
        // PlayerInput recreation can temporarily leave a session without a keyboard.
        cl.prochainEssaiAppariement = GetTickCount64() + 500;
        LogVerbose("input=keyboard_pairing_retry");
        return false;
    }
    cl.prochainEssaiAppariement = 0;
    cl.evenement.entete.peripherique = static_cast<std::uint16_t>(id);
    ApparieSouris(s, clavier, utilisateur);
    LogVerbose("input=keyboard_paired");
    return true;
}


void AppliqueEtatClavier(int s, void* clavier, EvenementClavierUnity& evenement) {
    apiClavier.tempsEvenement(&evenement, apiClavier.tempsEntrees(nullptr), nullptr);
    const int precedent = traiteToucheDeSession;
    traiteToucheDeSession = s;
    // Synchronous InputSystem shortcut handlers (e.g. F1 skip turn, spell hotkeys)
    // clear combat previews and access per-session entity/zone statics.
    const int cible = (GetCurrentThreadId() == mainThread && EstSessionSecondaire(s))
        ? s : SESSION_INDETERMINEE;
    const auto avant = EntreContexteVisuel(cible, OrigineBascule::PointeurUi);
    __try {
        constexpr int miseAJourParDefaut = 0;
        apiClavier.appliqueEtat(clavier, &evenement, miseAJourParDefaut, nullptr);
    } __finally {
        QuitteContexteVisuel(avant);
        traiteToucheDeSession = precedent;
    }
}


static void* PrepareClavierSession(int s, void*& referenceClavier) {
    referenceClavier = nullptr;
    if (!apiClavierPrete || !EstSessionSecondaire(s)) return nullptr;
    auto& v = vues[s];
    auto& cl = claviers[s];
    if (!v.window || !v.hasFrame || !cl.lecteurB) return nullptr;
    if (!cl.peripherique && !ApparieClavier(s)) {
        if (!cl.journaliseLecteurs && mondes[s].affiche) {
            cl.journaliseLecteurs = true;
            Log("input=keyboard_devices_unavailable");
        }
        return nullptr;
    }

    auto& evenement = cl.evenement;
    const bool focus = GetForegroundWindow() == v.window;
    if (!focus) AnnuleClavier(s);
    if (cl.restaureCourant && !focus) {
        if (cl.clavierA) {
            void* clavierA = vueApi.target(cl.clavierA);
            if (clavierA) apiClavier.rendCourant(clavierA, nullptr);
        }
        cl.restaureCourant = false;
    }
    if (!cl.nombreTouches && !cl.efface) return nullptr;
    if (!cl.peripherique) return nullptr;
    void* clavier = vueApi.target(cl.peripherique);
    if (!PeripheriquesIsoles(s, clavier, cl.souris ? vueApi.target(cl.souris) : nullptr)) {
        LibereClavier(s, true);
        LogVerbose("input=keyboard_pairing_reset");
        return nullptr;
    }
    if (!apiClavier.peripheriqueActif(clavier, nullptr)) {
        if (apiClavier.activePeripherique) {
            apiClavier.activePeripherique(clavier, nullptr);
        }
    }
    if (!apiClavier.peripheriqueActif(clavier, nullptr)) {
        cl.nombreTouches = 0;
        cl.evenement.etat = {};
        cl.efface = false;
        if (!cl.journaliseInactif) {
            cl.journaliseInactif = true;
            Log("input=keyboard_suspended_by_unity");
        }
        return nullptr;
    }
    referenceClavier = cl.peripherique;
    if (cl.efface) {
        cl.efface = false;
        evenement.etat = {};
        AppliqueEtatClavier(s, clavier, evenement);
        if (cl.peripherique != referenceClavier) return nullptr;
        if (!focus && SessionFenetrePremierPlan() == 0) {
            if (cl.clavierA) {
                if (void* clavierA = vueApi.target(cl.clavierA)) {
                    apiClavier.rendCourant(clavierA, nullptr);
                    cl.restaureCourant = false;
                }
            } else {
                cl.restaureCourant = false;
            }
        } else {
            cl.restaureCourant = true;
        }
    }
    return focus ? clavier : nullptr;
}


static bool TraiteToucheClavier(int s, void* clavier, void* referenceClavier, const ToucheFenetre& entree) {
    auto& v = vues[s];
    auto& cl = claviers[s];
    if (!v.window || GetForegroundWindow() != v.window || cl.peripherique != referenceClavier) {
        return false;
    }
    apiClavier.rendCourant(clavier, nullptr);
    apiClavier.etatTouche(cl.evenement.etat.data(), entree.touche, entree.appui, nullptr);
    AppliqueEtatClavier(s, clavier, cl.evenement);
    if (cl.peripherique != referenceClavier) return false;
    if (entree.appui && !cl.journaliseUneTouche) {
        cl.journaliseUneTouche = true;
        void* controle = apiClavier.controleTouche(clavier, entree.touche, nullptr);
        LogVerbose(controle && apiClavier.toucheEnfoncee(controle, nullptr)
            ? "input=keyboard_press_verified"
            : "input=keyboard_press_missing");
    }
    cl.restaureCourant = true;
    return true;
}


bool AClicCarteEnAttente(int s) {
    if (!EstSessionSecondaire(s) || !apiMondePrete || !mondes[s].affiche || !FocusCarteSession(s)) {
        return false;
    }
    const int trame = apiMonde.trame();
    // Only left (0) and right (1) buttons are consumed by InteractiveCellManager.
    return mondes[s].boutons[0].EnAttenteLecture(trame)
        || mondes[s].boutons[1].EnAttenteLecture(trame);
}


void ActualiseClavier(int s) {
    void* referenceClavier = nullptr;
    void* clavier = PrepareClavierSession(s, referenceClavier);
    if (!clavier) return;
    auto& cl = claviers[s];
    const auto touches = cl.touches;
    const size_t nombre = cl.nombreTouches;
    cl.nombreTouches = 0;
    for (size_t i = 0; i < nombre; ++i) {
        if (!TraiteToucheClavier(s, clavier, referenceClavier, touches[i])) return;
    }
}


void ActualiseEntreesFenetre(int s) {
    static thread_local bool enCours = false;
    if (enCours || !EstSessionSecondaire(s)) return;
    auto& v = vues[s];
    auto& cl = claviers[s];
    if (!v.window) return;

    enCours = true;
    __try {
        void* referenceClavier = nullptr;
        void* clavier = apiClavierPrete ? PrepareClavierSession(s, referenceClavier) : nullptr;
        const size_t nbPtr = v.nombreEntrees;
        const size_t nbKey = clavier ? cl.nombreTouches : 0;
        if (!nbPtr && !nbKey) return;

        void* panneau = nbPtr ? PanneauSecondaireCourant(s) : nullptr;
        void* donnees = (nbPtr && v.donneesPointeurHandle) ? vueApi.target(v.donneesPointeurHandle) : nullptr;
        size_t iPtr = 0;
        size_t iKey = 0;

        while (v.window && (iPtr < nbPtr || iKey < nbKey)) {
            const bool aPtr = iPtr < nbPtr && iPtr < v.nombreEntrees;
            const bool aKey = clavier && iKey < nbKey && iKey < cl.nombreTouches
                && cl.peripherique == referenceClavier && GetForegroundWindow() == v.window;
            if (!aPtr && !aKey) break;

            const bool suivantClavier = aKey && (!aPtr || cl.touches[iKey].sequence < v.entrees[iPtr].sequence);
            if (suivantClavier) {
                // Keep shortcuts (F1, spell hotkeys) strictly behind any unread map click so
                // F1 cannot cancel or overtake a fast spell click before InteractiveCellManager reads it.
                if (AClicCarteEnAttente(s)) break;
                const ToucheFenetre touche = cl.touches[iKey];
                ++iKey;
                if (!TraiteToucheClavier(s, clavier, referenceClavier, touche)) {
                    clavier = nullptr;
                }
            } else {
                const EvenementFenetre entree = v.entrees[iPtr];
                if (AClicCarteEnAttente(s)) {
                    const bool relacheBoutonEnfonce = entree.type == Entree::Relache
                        && entree.bouton >= 0 && entree.bouton < 2
                        && mondes[s].boutons[entree.bouton].enfonce;
                    if (!relacheBoutonEnfonce && entree.type != Entree::Annule && entree.type != Entree::Quitte) {
                        break;
                    }
                }
                ++iPtr;
                if (!panneau || !donnees) {
                    OrienteEntreeCarte(s, nullptr, {}, entree);
                } else if (!DistribuePointeur(s, panneau, donnees, entree)) {
                    AnnuleAppuisCarte(s);
                    Log("view=pointer_event_rejected");
                    iPtr = nbPtr;
                    break;
                }
                if (!v.window) break;
                if (iPtr < nbPtr) {
                    panneau = PanneauSecondaireCourant(s);
                    donnees = v.donneesPointeurHandle ? vueApi.target(v.donneesPointeurHandle) : nullptr;
                }
            }
        }

        if (iPtr > 0) {
            const size_t restant = v.nombreEntrees > iPtr ? v.nombreEntrees - iPtr : 0;
            if (restant > 0) {
                std::memmove(v.entrees.data(), v.entrees.data() + iPtr, restant * sizeof(EvenementFenetre));
            }
            v.nombreEntrees = restant;
        }
        if (iKey > 0) {
            const size_t restant = cl.nombreTouches > iKey ? cl.nombreTouches - iKey : 0;
            if (restant > 0) {
                std::memmove(cl.touches.data(), cl.touches.data() + iKey, restant * sizeof(ToucheFenetre));
            }
            cl.nombreTouches = restant;
        }
    } __finally {
        enCours = false;
    }
}


namespace {

void* PanneauPrincipalCourant() {
    if (!pointeurApiPret) return nullptr;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (!vues[s].panneauPrincipalHandle) continue;
        void* reglages = vueApi.target(vues[s].panneauPrincipalHandle);
        if (InstanceVivante(reglages, vueApi.panelClass)) {
            return pointeurApi.panneau(reglages, nullptr);
        }
    }
    return nullptr;
}

bool FenetreFocusAUnChampTexteEditable(int focusS) {
    if (!pointeurApiPret || !pointeurApi.controleurFocus || !pointeurApi.elementFocusFeuille) {
        return false;
    }
    void* panneau = nullptr;
    if (EstSessionSecondaire(focusS)) {
        panneau = PanneauSecondaireCourant(focusS);
    } else if (focusS == 0) {
        panneau = PanneauPrincipalCourant();
    }
    if (!panneau) return false;
    void* controleur = pointeurApi.controleurFocus(panneau, nullptr);
    void* focus = controleur ? pointeurApi.elementFocusFeuille(controleur, nullptr) : nullptr;
    return EstElementTexteUi(focus);
}

} // namespace


void SynchroniseFocusClavierPartage() {
    if (!apiClavierPrete) return;

    const int focusS = SessionFenetrePremierPlan();
    static int dernierFocusS = SESSION_INDETERMINEE;
    const bool focusAChange = focusS != dernierFocusS;
    dernierFocusS = focusS;

    // CheckEventValidity reads modifiers from Keyboard.current across all sessions.
    void* clavierAttendu = nullptr;
    if (focusS == 0 && clavierPhysiqueA) {
        clavierAttendu = vueApi.target(clavierPhysiqueA);
    } else if (EstSessionSecondaire(focusS) && claviers[focusS].peripherique) {
        clavierAttendu = vueApi.target(claviers[focusS].peripherique);
    }
    if (clavierAttendu) {
        if (!apiClavier.clavierCourant || apiClavier.clavierCourant(nullptr) != clavierAttendu) {
            apiClavier.rendCourant(clavierAttendu, nullptr);
        }
    }

    // Closing a popup or switching windows can drop FocusOutEvent and block shortcuts.
    // Clear the stale flag only after checking the active view for an editable field.
    if (!apiClavier.focusTexteActif || !apiClavier.champFocusTexteInput || !apiInterfacePrete) {
        return;
    }
    static ULONGLONG debutDesyncMs = 0;
    static bool journaliseDeblocage = false;
    if (!apiClavier.focusTexteActif(nullptr)) {
        debutDesyncMs = 0;
        return;
    }
    if (EstSessionValide(focusS) && FenetreFocusAUnChampTexteEditable(focusS)) {
        debutDesyncMs = 0;
        return;
    }
    const ULONGLONG maintenant = GetTickCount64();
    if (focusAChange || (debutDesyncMs != 0 && maintenant - debutDesyncMs >= 250)) {
        std::uint8_t faux = 0;
        apiInterface.ecritStatique(apiClavier.champFocusTexteInput, &faux);
        debutDesyncMs = 0;
        if (!journaliseDeblocage) {
            journaliseDeblocage = true;
            LogVerbose("input=text_focus_unblocked");
        }
    } else if (debutDesyncMs == 0) {
        debutDesyncMs = maintenant;
    }
}


void LibereClavier(int s, bool gardeLecteurs) {
    if (!EstSessionSecondaire(s)) return;
    auto& cl = claviers[s];
    if (cl.souris) {
        if (void* souris = vueApi.target(cl.souris)) apiClavier.retirePeripherique(souris, nullptr);
    }
    if (cl.peripherique) {
        if (void* clavier = vueApi.target(cl.peripherique)) apiClavier.retirePeripherique(clavier, nullptr);
    }
    if (cl.clavierA) {
        if (void* clavier = vueApi.target(cl.clavierA)) apiClavier.rendCourant(clavier, nullptr);
    }
    for (void* handle : {cl.clavierA, cl.peripherique, cl.souris}) {
        if (handle) vueApi.release(handle);
    }
    void* lecteurS = cl.lecteurB;
    void* serviceS = cl.serviceB;
    cl = {};
    sourisSecondaires[s] = {};
    if (gardeLecteurs) {
        cl.lecteurB = lecteurS;
        cl.serviceB = serviceS;
    } else {
        if (lecteurS) vueApi.release(lecteurS);
        if (serviceS) vueApi.release(serviceS);
    }
}


bool FocusCarteSession(int s) {
    return EstSessionSecondaire(s) && vues[s].window && vues[s].hasFrame
        && GetForegroundWindow() == vues[s].window;
}


bool CarteSecondaireVisible(int s) {
    return EstSessionSecondaire(s) && mondes[s].affiche;
}


void AnnuleAppuisCarte(int s) {
    if (!EstSessionSecondaire(s)) return;
    mondes[s].boutons = {};
    mondes[s].molette = {};
    mondes[s].pointeurSurInterface = false;
}


bool EstElementVisuel(void* cible) {
    for (void* type = cible ? api.objectGetClass(cible) : nullptr; type; type = api.classGetParent(type)) {
        if (type == apiMonde.classeVisuel) return true;
    }
    return false;
}


bool InterfacePrendPointeur(int s, void* panneau, Coordonnees2 position) {
    if (!panneau || !EstSessionSecondaire(s)) return false;
    void* racine = apiMonde.racinePanneau(panneau, nullptr);
    if (!racine) return false;
    const auto cadre = apiMonde.limitesElement(racine, nullptr);
    if (!(cadre.largeur > 0.0f && cadre.hauteur > 0.0f)) return false;
    const auto couvrePanneau = [cadre](RectangleUnity zone) {
        constexpr float marge = 1.0f;
        return zone.x <= cadre.x + marge && zone.y <= cadre.y + marge
            && zone.x + zone.largeur >= cadre.x + cadre.largeur - marge
            && zone.y + zone.hauteur >= cadre.y + cadre.hauteur - marge;
    };
    const int idPointeur = vues[s].identifiantPointeur;
    void* capture = apiMonde.capturePointeur(panneau, idPointeur, nullptr);
    if (EstElementVisuel(capture) && !couvrePanneau(apiMonde.limitesElement(capture, nullptr))) return true;
    constexpr int pickingPosition = 0;
    void* feuille = apiMonde.choisitElement(panneau, position, idPointeur, nullptr);
    int profondeur = 0;
    for (void* p = feuille; p && p != racine && profondeur < 4; p = apiMonde.parentVisuel(p, nullptr)) {
        ++profondeur;
    }
    for (void* cible = feuille;
         cible && cible != racine;
         cible = apiMonde.parentVisuel(cible, nullptr)) {
        if (apiMonde.modeSelection(cible, nullptr) == pickingPosition
            && (profondeur >= 3 || !couvrePanneau(apiMonde.limitesElement(cible, nullptr)))) {
            return true;
        }
        if (profondeur > 0) --profondeur;
    }
    return false;
}


void OrienteEntreeCarte(int s, void* panneau, Coordonnees2 positionPanneau, const EvenementFenetre& entree) {
    if (!EstSessionSecondaire(s)) return;
    auto& m = mondes[s];
    if (entree.type == Entree::Annule) {
        AnnuleAppuisCarte(s);
        return;
    }
    if (entree.type == Entree::Quitte) {
        m.pointeurSurInterface = false;
        return;
    }
    if (!m.affiche || !FocusCarteSession(s)) return;
    m.pointeurSurInterface = InterfacePrendPointeur(s, panneau, positionPanneau);
    if (entree.type == Entree::Molette && !m.pointeurSurInterface) {
        m.molette.x += entree.molette.x;
        m.molette.y += entree.molette.y;
    }
    if (entree.bouton < 0 || static_cast<size_t>(entree.bouton) >= m.boutons.size()) return;
    const int trame = apiMonde.trame();
    auto& bouton = m.boutons[entree.bouton];
    if (entree.type == Entree::Relache) {
        bouton.Relache(trame, {entree.position.x, HauteurVue(s) - 1.0f - entree.position.y, 0.0f});
    } else if (entree.type == Entree::Appui) {
        if (m.pointeurSurInterface) {
            if (!appuiBRetenuParInterfaceObserve) {
                appuiBRetenuParInterfaceObserve = true;
                LogVerbose("input=click_consumed_by_ui");
            }
            return;
        }
        bouton.Presse(trame, {entree.position.x, HauteurVue(s) - 1.0f - entree.position.y, 0.0f});
        if (!appuiSolBObserve) {
            appuiSolBObserve = true;
            LogVerbose("input=click_forwarded_to_map");
        }
    }
}


bool PositionFenetreSession(int s, Coordonnees3& position) {
    if (!EstSessionSecondaire(s)) return false;
    auto& v = vues[s];
    POINT souris{};
    RECT client{};
    if (!FocusCarteSession(s) || !GetCursorPos(&souris)
        || WindowFromPoint(souris) != v.window || !ScreenToClient(v.window, &souris)
        || !GetClientRect(v.window, &client)) {
        return false;
    }
    const RECT image = RectangleImage(s, client);
    if (!PtInRect(&image, souris) || image.left == image.right || image.top == image.bottom) {
        return false;
    }
    // Unity uses a bottom-left origin even over UI elements.
    position = {
        static_cast<float>(souris.x - image.left) * v.bitmap.bmiHeader.biWidth / (image.right - image.left),
        static_cast<float>(image.bottom - 1 - souris.y) * HauteurVue(s) / (image.bottom - image.top),
        0.0f};
    return true;
}


bool AppliqueEtatSourisTemporaire(int s, Coordonnees2 position, std::uint16_t boutons, EtatSourisUnity& precedent) {
    if (!EstSessionSecondaire(s)) return false;
    void* souris = claviers[s].souris ? vueApi.target(claviers[s].souris) : nullptr;
    if (!souris || !apiSourisPrete || !apiClavierPrete || !apiClavier.peripheriqueActif(souris, nullptr)) {
        return false;
    }
    auto& sou = sourisSecondaires[s];
    precedent = sou.evenement.etat;
    auto temporaire = precedent;
    temporaire.position = position;
    temporaire.delta = {};
    temporaire.boutons = boutons;
    temporaire.clics = boutons ? 1 : 0;
    const auto courants = LitPeripheriquesCourants();
    auto& evenement = sou.evenement;
    evenement.etat = temporaire;
    apiClavier.tempsEvenement(&evenement, apiClavier.tempsEntrees(nullptr), nullptr);
    __try {
        apiClavier.appliqueEtat(souris, &evenement, 0, nullptr);
    } __finally {
        FixePeripheriquesCourants(courants);
    }
    return true;
}


bool AppliquePositionSourisTemporaire(int s, Coordonnees2 position, EtatSourisUnity& precedent) {
    if (!EstSessionSecondaire(s)) return false;
    return AppliqueEtatSourisTemporaire(s, position, sourisSecondaires[s].evenement.etat.boutons, precedent);
}


void RestaureEtatSouris(int s, const EtatSourisUnity& precedent) {
    if (!EstSessionSecondaire(s)) return;
    void* souris = claviers[s].souris ? vueApi.target(claviers[s].souris) : nullptr;
    if (!souris || !apiSourisPrete || !apiClavierPrete || !apiClavier.peripheriqueActif(souris, nullptr)) {
        return;
    }
    const auto courants = LitPeripheriquesCourants();
    auto& evenement = sourisSecondaires[s].evenement;
    evenement.etat = precedent;
    apiClavier.tempsEvenement(&evenement, apiClavier.tempsEntrees(nullptr), nullptr);
    __try {
        apiClavier.appliqueEtat(souris, &evenement, 0, nullptr);
    } __finally {
        FixePeripheriquesCourants(courants);
    }
}


bool PositionCarteSession(int s, Coordonnees3& position) {
    if (!EstSessionSecondaire(s) || !mondes[s].affiche || !FocusCarteSession(s)) {
        return false;
    }
    const int trame = apiMonde.trame();
    for (const auto& bouton : mondes[s].boutons) {
        if (bouton.appui.Disponible(trame)) {
            position = bouton.position;
            return true;
        }
        if (bouton.relache.Disponible(trame)) {
            position = bouton.positionRelache;
            return true;
        }
    }
    if (mondes[s].pointeurSurInterface) {
        return false;
    }
    return PositionFenetreSession(s, position);
}


void ActualiseSouris(int s) {
    if (!EstSessionSecondaire(s)) return;
    auto& m = mondes[s];
    auto& cl = claviers[s];
    auto& sou = sourisSecondaires[s];
    const auto molette = m.molette;
    m.molette = {};
    void* souris = cl.souris ? vueApi.target(cl.souris) : nullptr;
    if (!souris || !apiClavier.peripheriqueActif(souris, nullptr)) return;
    void* clavier = cl.peripherique ? vueApi.target(cl.peripherique) : nullptr;
    if (!PeripheriquesIsoles(s, clavier, souris)) {
        LibereClavier(s, true);
        LogVerbose("input=mouse_pairing_reset");
        return;
    }
    EtatSourisUnity etat{};
    Coordonnees3 curseur{};
    const bool terrain = PositionCarteSession(s, curseur);
    etat.position = terrain ? Coordonnees2{curseur.x, curseur.y} : Coordonnees2{-1.0f, -1.0f};
    const auto& precedent = sou.evenement.etat;
    if (terrain && sou.positionConnue) {
        etat.delta = {etat.position.x - precedent.position.x, etat.position.y - precedent.position.y};
    }
    sou.positionConnue = terrain;
    if (FocusCarteSession(s) && m.affiche) {
        etat.molette = molette;
        if (terrain) {
            const int trame = apiMonde.trame();
            for (size_t i = 0; i < m.boutons.size(); ++i) {
                if (m.boutons[i].Maintenu(trame)) etat.boutons |= static_cast<std::uint16_t>(1u << i);
            }
            etat.clics = etat.boutons ? 1 : 0;
        }
    }
    if (etat.position.x == precedent.position.x && etat.position.y == precedent.position.y
        && etat.delta.x == precedent.delta.x && etat.delta.y == precedent.delta.y
        && etat.molette.x == precedent.molette.x && etat.molette.y == precedent.molette.y
        && etat.boutons == precedent.boutons) return;
    const auto courants = LitPeripheriquesCourants();
    auto& evenement = sou.evenement;
    evenement.etat = etat;
    apiClavier.tempsEvenement(&evenement, apiClavier.tempsEntrees(nullptr), nullptr);
    __try {
        apiClavier.appliqueEtat(souris, &evenement, 0, nullptr);
    } __finally {
        FixePeripheriquesCourants(courants);
    }
    if (!sou.journaliseMolette && (etat.molette.x != 0.0f || etat.molette.y != 0.0f)) {
        sou.journaliseMolette = true;
        LogVerbose("input=mouse_wheel_forwarded");
    }
}


void AppelleLecteurSouris(void* service, std::uintptr_t suivant, AppelSession appel, const void* original,
                         const void* methode) {
    if (appel == AppelSession::LitSourisGrille) {
        reinterpret_cast<void (*)(void*, std::uintptr_t, const void*)>(original)(service, suivant, methode);
    } else {
        reinterpret_cast<void (*)(void*, const void*)>(original)(service, methode);
    }
}


void AppelSourisCarte(void* service, std::uintptr_t suivant, AppelSession appel, const void* original,
                     const void* methode) {
    if (!service || mainThread != GetCurrentThreadId() || !MondeSecondaireActif()) {
        AppelleLecteurSouris(service, suivant, appel, original, methode);
        return;
    }
    const int s = SessionDuServiceCarte(appel == AppelSession::LitSourisGrille ? apiCarte.cellules : apiCarte.curseur,
                                        service);
    if (!EstSessionValide(s)) {
        AppelleLecteurSouris(service, suivant, appel, original, methode);
        return;
    }
    // Only the foreground view controls the shared DofusCursor layers.
    const int focus = SessionFenetrePremierPlan();
    if (appel == AppelSession::LitSourisCurseur && focus >= 0 && s != focus) {
        return;
    }
    const auto avant = EntreContexteVisuel(s);
    __try {
        if (EstSessionSecondaire(s) && claviers[s].souris && !sourisSecondaires[s].journaliseLecture
            && sourisSecondaires[s].positionConnue) {
            sourisSecondaires[s].journaliseLecture = true;
            LogVerbose("input=mouse_map_read_active");
        }
        AppelleLecteurSouris(service, suivant, appel, original, methode);
        // InteractiveCellManager just consumed any pending map press/release for this frame.
        // Immediately flush queued shortcuts (e.g. F1, next spell) once the click barrier clears.
        if (appel == AppelSession::LitSourisGrille && EstSessionSecondaire(s) && vues[s].textureHandle
            && (vues[s].nombreEntrees > 0 || claviers[s].nombreTouches > 0)
            && !AClicCarteEnAttente(s)) {
            ActualiseEntreesFenetre(s);
            if (apiClavierPrete) ActualiseSouris(s);
        }
    } __finally {
        QuitteContexteVisuel(avant);
    }
}


void AppelNotifieChangementPeripheriqueEntree(void* peripherique, int changement, const void* original,
                                             const void* methode) {
    if (ShouldSkipPrivateDeviceChangeNotification(
            GetCurrentThreadId() == mainThread, ajoutPeripheriquePriveEnCours, changement)) {
        static bool journalise = false;
        if (!journalise) {
            journalise = true;
            LogVerbose("input=private_device_notification_skipped");
        }
        return;
    }
    reinterpret_cast<void (*)(void*, int, const void*)>(original)(peripherique, changement, methode);
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
