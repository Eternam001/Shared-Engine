#include "input/input_state.h"
#include "presentation/renderers/gdi_presenter.h"
#include "presentation/view_state.h"
#include "sessions/ui_state.h"
#include "world/map_state.h"
#include "world/world_state.h"
#include "test_check.h"
#include "input_desktop.h"

#include <vector>

namespace {
using namespace shared_engine;

constexpr int slot = MAX_SESSIONS - 1;
constexpr EvenementFenetre press{Entree::Appui, {4, 5}, 0, 1, 1, 0};
constexpr EvenementFenetre release{Entree::Relache, {6, 7}, 0, 0, 1, 0};
constexpr EvenementFenetre move{Entree::Deplace, {8, 9}, -1, 0, 0, 0};
std::vector<Entree> delivered;

void VerifyDesktopInput() {
    auto& view = vues[slot];
    view = {};
    view.window = reinterpret_cast<HWND>(&view);
    view.bitmap.bmiHeader.biWidth = 400;
    view.donneesPointeurHandle = &view;
    desktop.foreground = view.window;
    auto send = [&](UINT message, int x, int y, WPARAM state = 0) {
        EnregistrePointeur(slot, view.window, message, state, MAKELPARAM(x, y));
    };
    const auto& events = view.entrees;
    send(WM_LBUTTONDOWN, 30, 20);
    view.hasFrame = true;
    send(WM_LBUTTONDOWN, 10, 5);
    send(WM_LBUTTONUP, 30, 20);
    CHECK(!view.nombreEntrees && !desktop.capture);
    send(WM_MOUSEMOVE, 40, 35, MK_CONTROL | MK_SHIFT);
    CHECK(view.surveilleSortie && view.nombreEntrees == 1);
    CHECK(events[0].position.x == 40 && events[0].position.y == 50 && events[0].modificateurs == 3);
    send(WM_MOUSEMOVE, 40, 35);
    CHECK(events[0].modificateurs == 3);
    send(WM_MOUSEMOVE, 220, 35);
    CHECK(!view.surveilleSortie && view.nombreEntrees == 2 && events[1].type == Entree::Quitte);

    view.nombreEntrees = 0;
    send(WM_LBUTTONDOWN, 40, 35);
    send(WM_RBUTTONDOWN, 50, 30);
    CHECK(desktop.capture == view.window && events[1].boutons == 3);
    send(WM_MOUSEMOVE, -5, 35);
    CHECK(events[2].position.x == -50 && events[2].boutons == 3);
    send(WM_RBUTTONUP, -5, 35);
    CHECK(desktop.capture == view.window && events[3].boutons == 1);
    send(WM_LBUTTONUP, -5, 35);
    CHECK(!desktop.capture && !view.boutonsWin32 && view.nombreEntrees == 5);

    view.nombreEntrees = 0;
    send(WM_LBUTTONDBLCLK, 55, 60);
    send(WM_LBUTTONUP, 55, 60);
    CHECK(events[0].nombreClics == 2 && events[1].nombreClics == 2);
    desktop.now += 500;
    send(WM_MOUSEMOVE, 59, 64);
    CHECK(view.nombreEntrees == 2);
    ++desktop.now;
    send(WM_MOUSEMOVE, 59, 64);
    CHECK(view.nombreEntrees == 3 && events[2].type == Entree::Deplace);

    // The same motion leaves the double-click rectangle only on the lower-DPI screen.
    view.nombreEntrees = 0;
    send(WM_LBUTTONDOWN, 55, 60);
    send(WM_LBUTTONUP, 55, 60);
    desktop.dpi = 192;
    send(WM_MOUSEMOVE, 63, 68);
    CHECK(view.nombreEntrees == 2);
    desktop.dpi = 96;
    send(WM_MOUSEMOVE, 63, 68);
    CHECK(view.nombreEntrees == 3 && events[2].type == Entree::Deplace);

    view.nombreEntrees = 0;
    desktop.keys[VK_MENU] = -1;
    send(WM_MOUSEWHEEL, 340, 235, MAKEWPARAM(0, -WHEEL_DELTA));
    send(WM_MOUSEHWHEEL, 340, 235, MAKEWPARAM(0, WHEEL_DELTA));
    desktop.conversionFails = true;
    send(WM_MOUSEWHEEL, 340, 235);
    CHECK(view.nombreEntrees == 2 && events[0].type == Entree::Molette);
    CHECK(events[0].position.x == 40 && events[0].position.y == 50 && events[0].modificateurs == 4);
    CHECK(events[0].molette.y == -120 && !events[0].molette.x);
    CHECK(events[1].molette.x == 120 && !events[1].molette.y);
    send(WM_MBUTTONDOWN, 55, 60);
    CHECK(view.boutonsWin32 == 4 && desktop.capture == view.window);
    desktop.foreground = nullptr;
    send(WM_MOUSEMOVE, 55, 62);
    CHECK(!desktop.capture && !view.boutonsWin32 && view.nombreEntrees == 3);
}

void MotionPreservesButtonTransitions() {
    auto& view = vues[slot];
    view = {};
    vues[1] = {};
    for (int invalid : {-1, 0, MAX_SESSIONS}) MemoriseEntree(invalid, press);
    for (const auto& other : vues) CHECK(other.nombreEntrees == 0);

    MemoriseEntree(1, press);
    MemoriseEntree(slot, move);
    MemoriseEntree(slot, {Entree::Deplace, {14, 15}, -1, 0, 0, 2});
    MemoriseEntree(slot, press);
    MemoriseEntree(slot, move);
    MemoriseEntree(slot, release);
    CHECK(view.nombreEntrees == 4);
    CHECK(view.entrees[0].position.x == 14 && view.entrees[0].modificateurs == 2);
    CHECK(view.entrees[1].type == Entree::Appui && view.entrees[2].type == Entree::Deplace);
    CHECK(view.entrees[3].type == Entree::Relache);
    CHECK(vues[1].nombreEntrees == 1 && vues[1].entrees[0].type == Entree::Appui);
}

void OverflowCancelsOnlyTheAffectedView() {
    auto& view = vues[slot];
    view = {};
    vues[1] = {};
    MemoriseEntree(1, press);
    view.dernierePositionWin32 = {17, 18};
    view.boutonsWin32 = 1;
    for (size_t i = 1; i < view.entrees.size(); ++i) MemoriseEntree(slot, press);
    MemoriseEntree(slot, move);
    MemoriseEntree(slot, move);
    CHECK(view.nombreEntrees == view.entrees.size() && view.boutonsWin32 == 1);
    MemoriseEntree(slot, release);
    CHECK(view.nombreEntrees == 1 && view.boutonsWin32 == 0);
    const auto& cancel = view.entrees[0];
    CHECK(cancel.type == Entree::Annule && cancel.bouton == -1 && cancel.boutons == 0);
    CHECK(cancel.position.x == 17 && cancel.position.y == 18);
    CHECK(vues[1].nombreEntrees == 1 && vues[1].entrees[0].type == Entree::Appui);
    MemoriseEntree(slot, press);
    CHECK(view.nombreEntrees == 2 && view.entrees[1].type == Entree::Appui);
}

void PanelLossDefersReentrantEventsToTheNextDrain() {
    auto& view = vues[slot];
    view = {};
    delivered.clear();
    // The fallback only checks for a non-null window. No OS messages are sent.
    view.window = reinterpret_cast<HWND>(&view);
    vueApi.target = [](void*) -> void* { return nullptr; };
    MemoriseEntree(slot, press);
    MemoriseEntree(slot, move);
    ActualiseClics(slot);
    CHECK(delivered.size() == 2 && delivered[0] == Entree::Appui && delivered[1] == Entree::Deplace);
    CHECK(view.nombreEntrees == 1);
    ActualiseClics(slot);
    CHECK(delivered.size() == 3 && delivered.back() == Entree::Relache);
    ActualiseClics(slot);
    CHECK(delivered.size() == 3);
    CHECK(view.nombreEntrees == 0);
}
} // namespace

namespace shared_engine {
void* PanneauSecondaireCourant(int s) { CHECK(s == slot); return nullptr; }
void OrienteEntreeCarte(int s, void* panel, Coordonnees2, const EvenementFenetre& event) {
    CHECK(s == slot && !panel);
    delivered.push_back(event.type);
    if (event.type == Entree::Appui) MemoriseEntree(s, release);
}
void AnnuleAppuisCarte(int) { CHECK(false); }
void Log(const char*) { CHECK(false); }
bool FocusCarteSession(int) { CHECK(false); return false; }
bool FenetreSecondaireAuPremierPlan() { CHECK(false); return false; }
int SessionDuPanneau(void*) { CHECK(false); return 0; }
RECT RectangleImage(int s, const RECT& client) {
    CHECK(s == slot && desktop.foreground && client.right == 240 && client.bottom == 120);
    return {20, 10, 220, 110};
}
LONG HauteurVue(int s) { CHECK(s == slot && desktop.foreground); return 200; }
bool AppliqueEtatSourisTemporaire(int, Coordonnees2, std::uint16_t, EtatSourisUnity&) { CHECK(false); return false; }
void RestaureEtatSouris(int, const EtatSourisUnity&) { CHECK(false); }
ContexteVisuelAnterieur EntreContexteVisuel(int, OrigineBascule) { CHECK(false); return {}; }
void QuitteContexteVisuel(const ContexteVisuelAnterieur&) { CHECK(false); }
} // namespace shared_engine

void MotionDoesNotCoalesceAcrossKeyboardEvent() {
    auto& view = vues[slot];
    auto& kb = claviers[slot];
    view = {};
    kb = {};
    MemoriseEntree(slot, move);
    CHECK(view.nombreEntrees == 1 && view.entrees[0].sequence == 1);
    kb.touches[0] = {94, true, ++view.prochaineSequenceEntree};
    kb.nombreTouches = 1;
    MemoriseEntree(slot, {Entree::Deplace, {20, 21}, -1, 0, 0, 0});
    CHECK(view.nombreEntrees == 2);
    CHECK(view.entrees[0].sequence == 1 && kb.touches[0].sequence == 2 && view.entrees[1].sequence == 3);
    kb = {};
}

void MapButtonPendingBarrierAndReleasePosition() {
    BoutonCarte btn{};
    btn.Presse(10, {100.0f, 200.0f, 0.0f});
    btn.Relache(10, {104.0f, 205.0f, 0.0f});
    // Before InteractiveCellManager polls on frame 10: press and release are both unread.
    CHECK(btn.EnAttenteLecture(10));
    // InteractiveCellManager reads press on frame 10, LitRelache defers release to frame 11.
    CHECK(btn.appui.Lire(10));
    CHECK(!btn.LitRelache(10));
    // Still waiting for frame 11's release.
    CHECK(btn.EnAttenteLecture(10));
    CHECK(btn.EnAttenteLecture(11));
    CHECK(btn.relache.Disponible(11));
    CHECK(btn.positionRelache.x == 104.0f && btn.positionRelache.y == 205.0f);
    // InteractiveCellManager reads deferred release on frame 11.
    CHECK(btn.LitRelache(11));
    // Immediately after LitSourisGrille on frame 11: barrier clears so F1 can fire.
    CHECK(!btn.EnAttenteLecture(11));

    // If the grid is not polled (modal UI), unread impulses auto-expire on frame +2.
    BoutonCarte modalBtn{};
    modalBtn.Presse(20, {10.0f, 20.0f, 0.0f});
    modalBtn.Relache(20, {10.0f, 20.0f, 0.0f});
    CHECK(modalBtn.EnAttenteLecture(20));
    CHECK(modalBtn.EnAttenteLecture(21));
    CHECK(!modalBtn.EnAttenteLecture(22));
}

int main() {
    MotionPreservesButtonTransitions();
    MotionDoesNotCoalesceAcrossKeyboardEvent();
    MapButtonPendingBarrierAndReleasePosition();
    OverflowCancelsOnlyTheAffectedView();
    PanelLossDefersReentrantEventsToTheNextDrain();
    VerifyDesktopInput();
}
