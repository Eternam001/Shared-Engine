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
constexpr WindowEvent press{InputKind::Press, {4, 5}, 0, 1, 1, 0};
constexpr WindowEvent release{InputKind::Release, {6, 7}, 0, 0, 1, 0};
constexpr WindowEvent move{InputKind::Move, {8, 9}, -1, 0, 0, 0};
std::vector<InputKind> delivered;

void VerifyDesktopInput() {
    auto& view = views[slot];
    view = {};
    view.window = reinterpret_cast<HWND>(&view);
    view.bitmap.bmiHeader.biWidth = 400;
    view.pointerDataHandle = &view;
    desktop.foreground = view.window;
    auto send = [&](UINT message, int x, int y, WPARAM state = 0) {
        RecordPointerEvent(slot, view.window, message, state, MAKELPARAM(x, y));
    };
    const auto& events = view.inputEvents;
    send(WM_LBUTTONDOWN, 30, 20);
    view.hasFrame = true;
    send(WM_LBUTTONDOWN, 10, 5);
    send(WM_LBUTTONUP, 30, 20);
    CHECK(!view.inputEventCount && !desktop.capture);
    send(WM_MOUSEMOVE, 40, 35, MK_CONTROL | MK_SHIFT);
    CHECK(view.trackingLeave && view.inputEventCount == 1);
    CHECK(events[0].position.x == 40 && events[0].position.y == 50 && events[0].modifiers == 3);
    send(WM_MOUSEMOVE, 40, 35);
    CHECK(events[0].modifiers == 3);
    send(WM_MOUSEMOVE, 220, 35);
    CHECK(!view.trackingLeave && view.inputEventCount == 2 && events[1].type == InputKind::Leave);

    view.inputEventCount = 0;
    send(WM_LBUTTONDOWN, 40, 35);
    send(WM_RBUTTONDOWN, 50, 30);
    CHECK(desktop.capture == view.window && events[1].buttons == 3);
    send(WM_MOUSEMOVE, -5, 35);
    CHECK(events[2].position.x == -50 && events[2].buttons == 3);
    send(WM_RBUTTONUP, -5, 35);
    CHECK(desktop.capture == view.window && events[3].buttons == 1);
    send(WM_LBUTTONUP, -5, 35);
    CHECK(!desktop.capture && !view.win32Buttons && view.inputEventCount == 5);

    view.inputEventCount = 0;
    send(WM_LBUTTONDBLCLK, 55, 60);
    send(WM_LBUTTONUP, 55, 60);
    CHECK(events[0].clickCount == 2 && events[1].clickCount == 2);
    desktop.now += 500;
    send(WM_MOUSEMOVE, 59, 64);
    CHECK(view.inputEventCount == 2);
    ++desktop.now;
    send(WM_MOUSEMOVE, 59, 64);
    CHECK(view.inputEventCount == 3 && events[2].type == InputKind::Move);

    // The same motion leaves the double-click rectangle only on the lower-DPI screen.
    view.inputEventCount = 0;
    send(WM_LBUTTONDOWN, 55, 60);
    send(WM_LBUTTONUP, 55, 60);
    desktop.dpi = 192;
    send(WM_MOUSEMOVE, 63, 68);
    CHECK(view.inputEventCount == 2);
    desktop.dpi = 96;
    send(WM_MOUSEMOVE, 63, 68);
    CHECK(view.inputEventCount == 3 && events[2].type == InputKind::Move);

    view.inputEventCount = 0;
    desktop.keys[VK_MENU] = -1;
    send(WM_MOUSEWHEEL, 340, 235, MAKEWPARAM(0, -WHEEL_DELTA));
    send(WM_MOUSEHWHEEL, 340, 235, MAKEWPARAM(0, WHEEL_DELTA));
    desktop.conversionFails = true;
    send(WM_MOUSEWHEEL, 340, 235);
    CHECK(view.inputEventCount == 2 && events[0].type == InputKind::Wheel);
    CHECK(events[0].position.x == 40 && events[0].position.y == 50 && events[0].modifiers == 4);
    CHECK(events[0].wheel.y == -120 && !events[0].wheel.x);
    CHECK(events[1].wheel.x == 120 && !events[1].wheel.y);
    send(WM_MBUTTONDOWN, 55, 60);
    CHECK(view.win32Buttons == 4 && desktop.capture == view.window);
    desktop.foreground = nullptr;
    send(WM_MOUSEMOVE, 55, 62);
    CHECK(!desktop.capture && !view.win32Buttons && view.inputEventCount == 3);
}

void MotionPreservesButtonTransitions() {
    auto& view = views[slot];
    view = {};
    views[1] = {};
    for (int invalid : {-1, 0, MAX_SESSIONS}) RecordWindowInput(invalid, press);
    for (const auto& other : views) CHECK(other.inputEventCount == 0);

    RecordWindowInput(1, press);
    RecordWindowInput(slot, move);
    RecordWindowInput(slot, {InputKind::Move, {14, 15}, -1, 0, 0, 2});
    RecordWindowInput(slot, press);
    RecordWindowInput(slot, move);
    RecordWindowInput(slot, release);
    CHECK(view.inputEventCount == 4);
    CHECK(view.inputEvents[0].position.x == 14 && view.inputEvents[0].modifiers == 2);
    CHECK(view.inputEvents[1].type == InputKind::Press && view.inputEvents[2].type == InputKind::Move);
    CHECK(view.inputEvents[3].type == InputKind::Release);
    CHECK(views[1].inputEventCount == 1 && views[1].inputEvents[0].type == InputKind::Press);
}

void OverflowCancelsOnlyTheAffectedView() {
    auto& view = views[slot];
    view = {};
    views[1] = {};
    RecordWindowInput(1, press);
    view.lastWin32Position = {17, 18};
    view.win32Buttons = 1;
    for (size_t i = 1; i < view.inputEvents.size(); ++i) RecordWindowInput(slot, press);
    RecordWindowInput(slot, move);
    RecordWindowInput(slot, move);
    CHECK(view.inputEventCount == view.inputEvents.size() && view.win32Buttons == 1);
    RecordWindowInput(slot, release);
    CHECK(view.inputEventCount == 1 && view.win32Buttons == 0);
    const auto& cancel = view.inputEvents[0];
    CHECK(cancel.type == InputKind::Cancel && cancel.mouseBtn == -1 && cancel.buttons == 0);
    CHECK(cancel.position.x == 17 && cancel.position.y == 18);
    CHECK(views[1].inputEventCount == 1 && views[1].inputEvents[0].type == InputKind::Press);
    RecordWindowInput(slot, press);
    CHECK(view.inputEventCount == 2 && view.inputEvents[1].type == InputKind::Press);
}

void PanelLossDefersReentrantEventsToTheNextDrain() {
    auto& view = views[slot];
    view = {};
    delivered.clear();
    // The fallback only checks for a non-null window. No OS messages are sent.
    view.window = reinterpret_cast<HWND>(&view);
    viewApi.target = [](void*) -> void* { return nullptr; };
    RecordWindowInput(slot, press);
    RecordWindowInput(slot, move);
    UpdateClicks(slot);
    CHECK(delivered.size() == 2 && delivered[0] == InputKind::Press && delivered[1] == InputKind::Move);
    CHECK(view.inputEventCount == 1);
    UpdateClicks(slot);
    CHECK(delivered.size() == 3 && delivered.back() == InputKind::Release);
    UpdateClicks(slot);
    CHECK(delivered.size() == 3);
    CHECK(view.inputEventCount == 0);
}
} // namespace

namespace shared_engine {
void* CurrentSecondaryPanel(int s) { CHECK(s == slot); return nullptr; }
void RouteMapInput(int s, void* panel, Vec2, const WindowEvent& event) {
    CHECK(s == slot && !panel);
    delivered.push_back(event.type);
    if (event.type == InputKind::Press) RecordWindowInput(s, release);
}
void CancelMapPresses(int) { CHECK(false); }
void Log(const char*) { CHECK(false); }
bool SessionMapFocus(int) { CHECK(false); return false; }
bool BringSecondaryWindowToFront() { CHECK(false); return false; }
int SessionFromPanel(void*) { CHECK(false); return 0; }
RECT ImageRect(int s, const RECT& client) {
    CHECK(s == slot && desktop.foreground && client.right == 240 && client.bottom == 120);
    return {20, 10, 220, 110};
}
LONG ViewHeight(int s) { CHECK(s == slot && desktop.foreground); return 200; }
bool ApplyTemporaryMouseState(int, Vec2, std::uint16_t, UnityMouseState&) { CHECK(false); return false; }
void RestoreMouseState(int, const UnityMouseState&) { CHECK(false); }
PreviousVisualContext EnterVisualContext(int, SwitchOrigin) { CHECK(false); return {}; }
void LeaveVisualContext(const PreviousVisualContext&) { CHECK(false); }
} // namespace shared_engine

void MotionDoesNotCoalesceAcrossKeyboardEvent() {
    auto& view = views[slot];
    auto& kb = secondaryKeyboards[slot];
    view = {};
    kb = {};
    RecordWindowInput(slot, move);
    CHECK(view.inputEventCount == 1 && view.inputEvents[0].sequence == 1);
    kb.keyBuffer[0] = {94, true, ++view.nextInputSequence};
    kb.keyCount = 1;
    RecordWindowInput(slot, {InputKind::Move, {20, 21}, -1, 0, 0, 0});
    CHECK(view.inputEventCount == 2);
    CHECK(view.inputEvents[0].sequence == 1 && kb.keyBuffer[0].sequence == 2 && view.inputEvents[1].sequence == 3);
    kb = {};
}

void MapButtonPendingBarrierAndReleasePosition() {
    MapButton btn{};
    btn.Pressed(10, {100.0f, 200.0f, 0.0f});
    btn.Release(10, {104.0f, 205.0f, 0.0f});
    // Before InteractiveCellManager polls on frame 10: press and release are both unread.
    CHECK(btn.PendingRead(10));
    // InteractiveCellManager reads press on frame 10, LitRelache defers release to frame 11.
    CHECK(btn.pressed.Read(10));
    CHECK(!btn.ReadRelease(10));
    // Still waiting for frame 11's release.
    CHECK(btn.PendingRead(10));
    CHECK(btn.PendingRead(11));
    CHECK(btn.releaseFlag.Available(11));
    CHECK(btn.releasePosition.x == 104.0f && btn.releasePosition.y == 205.0f);
    // InteractiveCellManager reads deferred release on frame 11.
    CHECK(btn.ReadRelease(11));
    // Immediately after LitSourisGrille on frame 11: barrier clears so F1 can fire.
    CHECK(!btn.PendingRead(11));

    // If the grid is not polled (modal UI), unread impulses auto-expire on frame +2.
    MapButton modalBtn{};
    modalBtn.Pressed(20, {10.0f, 20.0f, 0.0f});
    modalBtn.Release(20, {10.0f, 20.0f, 0.0f});
    CHECK(modalBtn.PendingRead(20));
    CHECK(modalBtn.PendingRead(21));
    CHECK(!modalBtn.PendingRead(22));
}

int main() {
    MotionPreservesButtonTransitions();
    MotionDoesNotCoalesceAcrossKeyboardEvent();
    MapButtonPendingBarrierAndReleasePosition();
    OverflowCancelsOnlyTheAffectedView();
    PanelLossDefersReentrantEventsToTheNextDrain();
    VerifyDesktopInput();
}
