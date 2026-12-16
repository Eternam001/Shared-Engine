#include "input_state.h"
#include "presentation/renderers/gdi_presenter.h"
#include "presentation/view_state.h"
#include "sessions/ui_state.h"
#include "world/map_state.h"
#include "world/world_state.h"
#include <algorithm>
#include <cmath>
#include <windowsx.h>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

void MemoriseEntree(int s, const EvenementFenetre& entree) {
    if (!EstSessionSecondaire(s)) return;
    auto& v = vues[s];
    EvenementFenetre copie = entree;
    copie.sequence = ++v.prochaineSequenceEntree;
    // Coalesce motion so it cannot delay a button transition, without reordering across a key event.
    const bool toucheIntercalee = claviers[s].nombreTouches > 0
        && v.nombreEntrees > 0
        && claviers[s].touches[claviers[s].nombreTouches - 1].sequence > v.entrees[v.nombreEntrees - 1].sequence;
    if (copie.type == Entree::Deplace && v.nombreEntrees && !toucheIntercalee
        && v.entrees[v.nombreEntrees - 1].type == Entree::Deplace) {
        v.entrees[v.nombreEntrees - 1] = copie;
        return;
    }
    if (v.nombreEntrees == v.entrees.size()) {
        v.nombreEntrees = 1;
        v.entrees[0] = {Entree::Annule, v.dernierePositionWin32, -1, 0, 0, 0, {}, copie.sequence};
        v.boutonsWin32 = 0;
        if (GetCapture() == v.window) {
            ReleaseCapture();
        }
        return;
    }
    v.entrees[v.nombreEntrees++] = copie;
}


void EnregistrePointeur(int s, HWND window, UINT message, WPARAM keys, LPARAM coordonnees) {
    if (!EstSessionSecondaire(s)) return;
    auto& v = vues[s];
    if (window != v.window || !v.hasFrame || !v.donneesPointeurHandle) {
        return;
    }
    if (GetForegroundWindow() != window) {
        // A focus switch on the same thread can leave capture with the old window mid-click.
        if (GetCapture() == window) {
            ReleaseCapture();
        }
        v.boutonsWin32 = 0;
        return;
    }
    RECT client{};
    GetClientRect(window, &client);
    const RECT image = RectangleImage(s, client);
    POINT point{GET_X_LPARAM(coordonnees), GET_Y_LPARAM(coordonnees)};
    const bool molette = message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL;
    if (molette && !ScreenToClient(window, &point)) return;
    const bool dedans = PtInRect(&image, point) != FALSE;
    if (!dedans && !v.boutonsWin32) {
        if (message == WM_MOUSEMOVE && v.surveilleSortie) {
            v.surveilleSortie = false;
            MemoriseEntree(s, {Entree::Quitte, v.dernierePositionWin32, -1, 0, 0, 0});
        }
        return;
    }
    if (image.left == image.right || image.top == image.bottom) {
        return;
    }
    const Coordonnees2 position{
        static_cast<float>(point.x - image.left) * v.bitmap.bmiHeader.biWidth / (image.right - image.left),
        static_cast<float>(point.y - image.top) * HauteurVue(s) / (image.bottom - image.top)};
    v.dernierePositionWin32 = position;
    const int modificateurs = ((keys & MK_SHIFT) ? 1 : 0) | ((keys & MK_CONTROL) ? 2 : 0)
        | ((GetKeyState(VK_MENU) < 0) ? 4 : 0);
    if (molette) {
        if (dedans) {
            const auto delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(keys));
            MemoriseEntree(s, {Entree::Molette, position, -1, v.boutonsWin32, 0, modificateurs,
                               message == WM_MOUSEWHEEL ? Coordonnees2{0.0f, delta} : Coordonnees2{delta, 0.0f}});
        }
        return;
    }
    if (message == WM_MOUSEMOVE) {
        if (!v.surveilleSortie) {
            TRACKMOUSEEVENT suivi{sizeof(suivi), TME_LEAVE, window, 0};
            v.surveilleSortie = TrackMouseEvent(&suivi) != FALSE;
        }
        if (!v.boutonsWin32) {
            if (v.dernierPointClientConnu
                && point.x == v.dernierPointClientWin32.x
                && point.y == v.dernierPointClientWin32.y) {
                return;
            }
            if (v.dernierRelacheGaucheMs != 0) {
                const ULONGLONG ecoule = GetTickCount64() - v.dernierRelacheGaucheMs;
                const UINT dpiFenetre = GetDpiForWindow(window);
                const UINT dpi = dpiFenetre ? dpiFenetre : 96u;
                const int tolX = std::max(4, GetSystemMetricsForDpi(SM_CXDOUBLECLK, dpi) / 2);
                const int tolY = std::max(4, GetSystemMetricsForDpi(SM_CYDOUBLECLK, dpi) / 2);
                if (ecoule <= GetDoubleClickTime()
                    && std::abs(point.x - v.pointRelacheGauche.x) <= tolX
                    && std::abs(point.y - v.pointRelacheGauche.y) <= tolY) {
                    return;
                }
            }
        }
        v.dernierPointClientWin32 = point;
        v.dernierPointClientConnu = true;
        MemoriseEntree(s, {Entree::Deplace, position, -1, v.boutonsWin32, 0, modificateurs});
        return;
    }
    v.dernierPointClientWin32 = point;
    v.dernierPointClientConnu = true;
    const UINT index = message - WM_LBUTTONDOWN;
    const int bouton = static_cast<int>(index / 3);
    const UINT phase = index % 3;
    const int bit = 1 << bouton;
    const bool relache = phase == 1;
    int nombreClics = phase == 2 ? 2 : 1;
    if (relache) {
        if (!(v.boutonsWin32 & bit)) {
            return;
        }
        v.boutonsWin32 &= ~bit;
        if (bouton == 0) {
            v.dernierRelacheGaucheMs = GetTickCount64();
            v.pointRelacheGauche = point;
            nombreClics = v.dernierNombreClicsGauche > 0 ? v.dernierNombreClicsGauche : 1;
        }
    } else {
        if (!dedans) {
            return;
        }
        v.boutonsWin32 |= bit;
        if (bouton == 0) {
            v.dernierNombreClicsGauche = nombreClics;
        }
        SetCapture(window);
    }
    MemoriseEntree(s, {relache ? Entree::Relache : Entree::Appui, position, bouton, v.boutonsWin32,
                       nombreClics, modificateurs});
    if (!v.boutonsWin32 && GetCapture() == window) {
        ReleaseCapture();
    }
}

bool EcarteRayonPanneauNatif(void* receveur) {
    if (!receveur || !pointeurApiPret || GetCurrentThreadId() != mainThread) return false;
    void* panneau = pointeurApi.panneauRayonNatif(receveur, nullptr);
    if (!panneau) return false;
    if (SessionDuPanneau(panneau) >= 1) {
        static bool observe = false;
        if (!observe) {
            observe = true;
            LogVerbose("input=native_panel_raycast_skipped");
        }
        return true;
    }
    return FenetreSecondaireAuPremierPlan();
}


bool DistribuePointeur(int s, void* panneau, void* donnees, const EvenementFenetre& entree) {
    auto& v = vues[s];
    const int id = v.identifiantPointeur;
    constexpr int joueur = 0;
    if (void* actuel = pointeurApi.panneauDuPointeur(id, joueur, nullptr); actuel && actuel != panneau) {
        v.boutonsUnity = 0;
        v.positionUnityConnue = false;
        return false;
    }
    if (entree.type == Entree::Quitte) {
        pointeurApi.quittePanneau(panneau, id, nullptr);
        v.positionUnityConnue = false;
        OrienteEntreeCarte(s, nullptr, {}, entree);
        return true;
    }
    const auto pos = pointeurApi.versPanneau(panneau, entree.position, nullptr);
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y)) {
        return false;
    }
    if (entree.type == Entree::Appui) {
        pointeurApi.presseBouton(id, entree.bouton, nullptr);
    } else if (entree.type == Entree::Relache) {
        if (!(v.boutonsUnity & (1 << entree.bouton))) {
            return true;
        }
        pointeurApi.relacheBouton(id, entree.bouton, nullptr);
    } else if (entree.type == Entree::Annule) {
        pointeurApi.relacheTous(id, nullptr);
    }
    v.boutonsUnity = entree.boutons;
    const auto precedent = v.positionUnityConnue ? v.dernierePositionUnity : pos;
    pointeurApi.position(donnees, pos, nullptr);
    pointeurApi.positionLocale(donnees, pos, nullptr);
    pointeurApi.deplacement(donnees, {pos.x - precedent.x, pos.y - precedent.y, pos.z - precedent.z}, nullptr);
    pointeurApi.bouton(donnees, entree.bouton, nullptr);
    pointeurApi.boutons(donnees, entree.boutons, nullptr);
    pointeurApi.clics(donnees, entree.nombreClics, nullptr);
    pointeurApi.modificateurs(donnees, entree.modificateurs, nullptr);
    const auto type = entree.type == Entree::Molette ? Entree::Deplace : entree.type;
    const auto& fabrique = pointeurApi.evenements[static_cast<size_t>(type)];
    void* args[]{donnees};
    void* exception = nullptr;
    void* evenement = pointeurApi.appelle(fabrique.cree, nullptr, args, &exception);
    if (exception || !evenement) {
        pointeurApi.relacheTous(id, nullptr);
        v.boutonsUnity = 0;
        return false;
    }
    constexpr int immediat = 2;
    bool consommeParUi = false;
    EtatSourisUnity etatSourisAvant{};
    // UI Toolkit reads evt.position for hover, so WM_MOUSEMOVE needs no InputState.Change calls.
    const bool besoinSourisTemporaire = entree.type != Entree::Deplace || v.boutonsUnity != 0;
    const bool sourisTemporaire = besoinSourisTemporaire && AppliqueEtatSourisTemporaire(s,
        {entree.position.x, HauteurVue(s) - 1.0f - entree.position.y},
        static_cast<std::uint16_t>(v.boutonsUnity), etatSourisAvant);
    void* clavierSActif = claviers[s].peripherique ? vueApi.target(claviers[s].peripherique) : nullptr;
    void* clavierAActif = claviers[s].clavierA ? vueApi.target(claviers[s].clavierA) : nullptr;
    if (clavierSActif && apiClavierPrete) {
        apiClavier.rendCourant(clavierSActif, nullptr);
        claviers[s].restaureCourant = true;
    }
    const auto contexteAvant = EntreContexteVisuel(s, OrigineBascule::PointeurUi);
    __try {
        if (entree.type == Entree::Molette) {
            constexpr float facteurMolette = 3.0f;
            const Coordonnees3 delta{entree.molette.x * facteurMolette / WHEEL_DELTA,
                                     -entree.molette.y * facteurMolette / WHEEL_DELTA, 0.0f};
            if (void* molette = pointeurApi.creeMolette(&delta, evenement, nullptr)) {
                pointeurApi.envoie(panneau, molette, immediat, nullptr);
                if (pointeurApi.propagationArretee && pointeurApi.propagationArretee(molette, nullptr)) {
                    consommeParUi = true;
                }
                pointeurApi.appelle(pointeurApi.libereMolette, molette, nullptr, &exception);
            }
        } else {
            pointeurApi.envoie(panneau, evenement, immediat, nullptr);
            if (pointeurApi.propagationArretee && pointeurApi.propagationArretee(evenement, nullptr)) {
                consommeParUi = true;
            }
        }
    } __finally {
        QuitteContexteVisuel(contexteAvant);
        if (sourisTemporaire) RestaureEtatSouris(s, etatSourisAvant);
        if (clavierAActif && apiClavierPrete && !FocusCarteSession(s)) {
            apiClavier.rendCourant(clavierAActif, nullptr);
            claviers[s].restaureCourant = false;
        }
    }
    if (consommeParUi) {
        if (entree.type == Entree::Annule) {
            AnnuleAppuisCarte(s);
        } else if (entree.type == Entree::Relache && entree.bouton >= 0
                   && static_cast<size_t>(entree.bouton) < mondes[s].boutons.size()) {
            mondes[s].boutons[entree.bouton].Relache(apiMonde.trame());
        }
        mondes[s].pointeurSurInterface = true;
    } else {
        OrienteEntreeCarte(s, panneau, {pos.x, pos.y}, entree);
    }
    pointeurApi.appelle(fabrique.libere, evenement, nullptr, &exception);
    v.dernierePositionUnity = pos;
    v.positionUnityConnue = entree.type != Entree::Annule;
    return exception == nullptr;
}


void ActualiseClics(int s) {
    if (!EstSessionSecondaire(s)) return;
    auto& v = vues[s];
    if (!v.nombreEntrees || !v.window) {
        return;
    }
    const auto entrees = v.entrees;
    const size_t nombre = v.nombreEntrees;
    v.nombreEntrees = 0;
    void* panneau = PanneauSecondaireCourant(s);
    void* donnees = vueApi.target(v.donneesPointeurHandle);
    if (!panneau || !donnees) {
        for (size_t i = 0; v.window && i < nombre; ++i) {
            OrienteEntreeCarte(s, nullptr, {}, entrees[i]);
        }
        return;
    }
    for (size_t i = 0; v.window && i < nombre; ++i) {
        if (!DistribuePointeur(s, panneau, donnees, entrees[i])) {
            AnnuleAppuisCarte(s);
            Log("view=pointer_event_rejected");
            return;
        }
    }
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
