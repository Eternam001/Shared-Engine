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

void RecordWindowInput(int s, const WindowEvent& entryItem) {
    if (!IsSecondarySession(s)) return;
    auto& v = views[s];
    WindowEvent copyVal = entryItem;
    copyVal.sequence = ++v.nextInputSequence;
    // Coalesce motion so it cannot delay a button transition, without reordering across a key event.
    const bool interleavedKey = secondaryKeyboards[s].keyCount > 0
        && v.inputEventCount > 0
        && secondaryKeyboards[s].keyBuffer[secondaryKeyboards[s].keyCount - 1].sequence > v.inputEvents[v.inputEventCount - 1].sequence;
    if (copyVal.type == InputKind::Move && v.inputEventCount && !interleavedKey
        && v.inputEvents[v.inputEventCount - 1].type == InputKind::Move) {
        v.inputEvents[v.inputEventCount - 1] = copyVal;
        return;
    }
    if (v.inputEventCount == v.inputEvents.size()) {
        v.inputEventCount = 1;
        v.inputEvents[0] = {InputKind::Cancel, v.lastWin32Position, -1, 0, 0, 0, {}, copyVal.sequence};
        v.win32Buttons = 0;
        if (GetCapture() == v.window) {
            ReleaseCapture();
        }
        return;
    }
    v.inputEvents[v.inputEventCount++] = copyVal;
}


void RecordPointerEvent(int s, HWND window, UINT message, WPARAM keys, LPARAM coords) {
    if (!IsSecondarySession(s)) return;
    auto& v = views[s];
    if (window != v.window || !v.hasFrame || !v.pointerDataHandle) {
        return;
    }
    if (GetForegroundWindow() != window) {
        // A focus switch on the same thread can leave capture with the old window mid-click.
        if (GetCapture() == window) {
            ReleaseCapture();
        }
        v.win32Buttons = 0;
        return;
    }
    RECT client{};
    GetClientRect(window, &client);
    const RECT image = ImageRect(s, client);
    POINT point{GET_X_LPARAM(coords), GET_Y_LPARAM(coords)};
    const bool wheel = message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL;
    if (wheel && !ScreenToClient(window, &point)) return;
    const bool isInside = PtInRect(&image, point) != FALSE;
    if (!isInside && !v.win32Buttons) {
        if (message == WM_MOUSEMOVE && v.trackingLeave) {
            v.trackingLeave = false;
            RecordWindowInput(s, {InputKind::Leave, v.lastWin32Position, -1, 0, 0, 0});
        }
        return;
    }
    if (image.left == image.right || image.top == image.bottom) {
        return;
    }
    const Vec2 position{
        static_cast<float>(point.x - image.left) * v.bitmap.bmiHeader.biWidth / (image.right - image.left),
        static_cast<float>(point.y - image.top) * ViewHeight(s) / (image.bottom - image.top)};
    v.lastWin32Position = position;
    const int modifiers = ((keys & MK_SHIFT) ? 1 : 0) | ((keys & MK_CONTROL) ? 2 : 0)
        | ((GetKeyState(VK_MENU) < 0) ? 4 : 0);
    if (wheel) {
        if (isInside) {
            const auto delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(keys));
            RecordWindowInput(s, {InputKind::Wheel, position, -1, v.win32Buttons, 0, modifiers,
                               message == WM_MOUSEWHEEL ? Vec2{0.0f, delta} : Vec2{delta, 0.0f}});
        }
        return;
    }
    if (message == WM_MOUSEMOVE) {
        if (!v.trackingLeave) {
            TRACKMOUSEEVENT tracked{sizeof(tracked), TME_LEAVE, window, 0};
            v.trackingLeave = TrackMouseEvent(&tracked) != FALSE;
        }
        if (!v.win32Buttons) {
            if (v.lastClientPointKnown
                && point.x == v.lastWin32ClientPoint.x
                && point.y == v.lastWin32ClientPoint.y) {
                return;
            }
            if (v.lastLeftReleaseMs != 0) {
                const ULONGLONG elapsedUs = GetTickCount64() - v.lastLeftReleaseMs;
                const UINT windowDpi = GetDpiForWindow(window);
                const UINT dpi = windowDpi ? windowDpi : 96u;
                const int tolX = std::max(4, GetSystemMetricsForDpi(SM_CXDOUBLECLK, dpi) / 2);
                const int tolY = std::max(4, GetSystemMetricsForDpi(SM_CYDOUBLECLK, dpi) / 2);
                if (elapsedUs <= GetDoubleClickTime()
                    && std::abs(point.x - v.leftReleasePoint.x) <= tolX
                    && std::abs(point.y - v.leftReleasePoint.y) <= tolY) {
                    return;
                }
            }
        }
        v.lastWin32ClientPoint = point;
        v.lastClientPointKnown = true;
        RecordWindowInput(s, {InputKind::Move, position, -1, v.win32Buttons, 0, modifiers});
        return;
    }
    v.lastWin32ClientPoint = point;
    v.lastClientPointKnown = true;
    const UINT index = message - WM_LBUTTONDOWN;
    const int mouseBtn = static_cast<int>(index / 3);
    const UINT phase = index % 3;
    const int bit = 1 << mouseBtn;
    const bool releaseFlag = phase == 1;
    int clickCount = phase == 2 ? 2 : 1;
    if (releaseFlag) {
        if (!(v.win32Buttons & bit)) {
            return;
        }
        v.win32Buttons &= ~bit;
        if (mouseBtn == 0) {
            v.lastLeftReleaseMs = GetTickCount64();
            v.leftReleasePoint = point;
            clickCount = v.lastLeftClickCount > 0 ? v.lastLeftClickCount : 1;
        }
    } else {
        if (!isInside) {
            return;
        }
        v.win32Buttons |= bit;
        if (mouseBtn == 0) {
            v.lastLeftClickCount = clickCount;
        }
        SetCapture(window);
    }
    RecordWindowInput(s, {releaseFlag ? InputKind::Release : InputKind::Press, position, mouseBtn, v.win32Buttons,
                       clickCount, modifiers});
    if (!v.win32Buttons && GetCapture() == window) {
        ReleaseCapture();
    }
}

bool SkipNativePanelRaycast(void* receiver) {
    if (!receiver || !pointerApiReady || GetCurrentThreadId() != mainThread) return false;
    void* panelObj = pointerApi.nativeRaycastPanel(receiver, nullptr);
    if (!panelObj) return false;
    if (SessionFromPanel(panelObj) >= 1) {
        static bool observe = false;
        if (!observe) {
            observe = true;
            LogVerbose("input=native_panel_raycast_skipped");
        }
        return true;
    }
    return BringSecondaryWindowToFront();
}


bool DispatchPointer(int s, void* panelObj, void* dataBuf, const WindowEvent& entryItem) {
    auto& v = views[s];
    const int id = v.pointerId;
    constexpr int playerObj = 0;
    if (void* currItem = pointerApi.panelFromPointer(id, playerObj, nullptr); currItem && currItem != panelObj) {
        v.unityButtons = 0;
        v.unityPositionKnown = false;
        return false;
    }
    if (entryItem.type == InputKind::Leave) {
        pointerApi.leavePanel(panelObj, id, nullptr);
        v.unityPositionKnown = false;
        RouteMapInput(s, nullptr, {}, entryItem);
        return true;
    }
    const auto pos = pointerApi.screenToPanel(panelObj, entryItem.position, nullptr);
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y)) {
        return false;
    }
    if (entryItem.type == InputKind::Press) {
        pointerApi.pressButton(id, entryItem.mouseBtn, nullptr);
    } else if (entryItem.type == InputKind::Release) {
        if (!(v.unityButtons & (1 << entryItem.mouseBtn))) {
            return true;
        }
        pointerApi.releaseButton(id, entryItem.mouseBtn, nullptr);
    } else if (entryItem.type == InputKind::Cancel) {
        pointerApi.releaseAllButtons(id, nullptr);
    }
    v.unityButtons = entryItem.buttons;
    const auto prevItem = v.unityPositionKnown ? v.lastUnityPosition : pos;
    pointerApi.position(dataBuf, pos, nullptr);
    pointerApi.localPosition(dataBuf, pos, nullptr);
    pointerApi.moveEvent(dataBuf, {pos.x - prevItem.x, pos.y - prevItem.y, pos.z - prevItem.z}, nullptr);
    pointerApi.mouseBtn(dataBuf, entryItem.mouseBtn, nullptr);
    pointerApi.buttons(dataBuf, entryItem.buttons, nullptr);
    pointerApi.clicks(dataBuf, entryItem.clickCount, nullptr);
    pointerApi.modifiers(dataBuf, entryItem.modifiers, nullptr);
    const auto type = entryItem.type == InputKind::Wheel ? InputKind::Move : entryItem.type;
    const auto& previousFactory = pointerApi.events[static_cast<size_t>(type)];
    void* args[]{dataBuf};
    void* exception = nullptr;
    void* evt = pointerApi.invoke(previousFactory.created, nullptr, args, &exception);
    if (exception || !evt) {
        pointerApi.releaseAllButtons(id, nullptr);
        v.unityButtons = 0;
        return false;
    }
    constexpr int immediate = 2;
    bool consumedByUi = false;
    UnityMouseState prevMouseState{};
    // UI Toolkit reads evt.position for hover, so WM_MOUSEMOVE needs no InputState.Change calls.
    const bool needsTempMouse = entryItem.type != InputKind::Move || v.unityButtons != 0;
    const bool tempMouse = needsTempMouse && ApplyTemporaryMouseState(s,
        {entryItem.position.x, ViewHeight(s) - 1.0f - entryItem.position.y},
        static_cast<std::uint16_t>(v.unityButtons), prevMouseState);
    void* sessionKeyboardActive = secondaryKeyboards[s].device ? viewApi.target(secondaryKeyboards[s].device) : nullptr;
    void* hostKeyboardActive = secondaryKeyboards[s].hostKeyboard ? viewApi.target(secondaryKeyboards[s].hostKeyboard) : nullptr;
    if (sessionKeyboardActive && keyboardApiReady) {
        keyboardApi.makeCurrent(sessionKeyboardActive, nullptr);
        secondaryKeyboards[s].restoreCurrent = true;
    }
    const auto prevContext = EnterVisualContext(s, SwitchOrigin::UiPointer);
    __try {
        if (entryItem.type == InputKind::Wheel) {
            constexpr float wheelFactor = 3.0f;
            const Vec3 delta{entryItem.wheel.x * wheelFactor / WHEEL_DELTA,
                                     -entryItem.wheel.y * wheelFactor / WHEEL_DELTA, 0.0f};
            if (void* wheel = pointerApi.createWheelEvent(&delta, evt, nullptr)) {
                pointerApi.sendEvent(panelObj, wheel, immediate, nullptr);
                if (pointerApi.isPropagationStopped && pointerApi.isPropagationStopped(wheel, nullptr)) {
                    consumedByUi = true;
                }
                pointerApi.invoke(pointerApi.releaseWheelEvent, wheel, nullptr, &exception);
            }
        } else {
            pointerApi.sendEvent(panelObj, evt, immediate, nullptr);
            if (pointerApi.isPropagationStopped && pointerApi.isPropagationStopped(evt, nullptr)) {
                consumedByUi = true;
            }
        }
    } __finally {
        LeaveVisualContext(prevContext);
        if (tempMouse) RestoreMouseState(s, prevMouseState);
        if (hostKeyboardActive && keyboardApiReady && !SessionMapFocus(s)) {
            keyboardApi.makeCurrent(hostKeyboardActive, nullptr);
            secondaryKeyboards[s].restoreCurrent = false;
        }
    }
    if (consumedByUi) {
        if (entryItem.type == InputKind::Cancel) {
            CancelMapPresses(s);
        } else if (entryItem.type == InputKind::Release && entryItem.mouseBtn >= 0
                   && static_cast<size_t>(entryItem.mouseBtn) < worlds[s].buttons.size()) {
            worlds[s].buttons[entryItem.mouseBtn].Release(worldApi.frameCount());
        }
        worlds[s].pointerOverUi = true;
    } else {
        RouteMapInput(s, panelObj, {pos.x, pos.y}, entryItem);
    }
    pointerApi.invoke(previousFactory.released, evt, nullptr, &exception);
    v.lastUnityPosition = pos;
    v.unityPositionKnown = entryItem.type != InputKind::Cancel;
    return exception == nullptr;
}


void UpdateClicks(int s) {
    if (!IsSecondarySession(s)) return;
    auto& v = views[s];
    if (!v.inputEventCount || !v.window) {
        return;
    }
    const auto inputEvents = v.inputEvents;
    const size_t itemCount = v.inputEventCount;
    v.inputEventCount = 0;
    void* panelObj = CurrentSecondaryPanel(s);
    void* dataBuf = viewApi.target(v.pointerDataHandle);
    if (!panelObj || !dataBuf) {
        for (size_t i = 0; v.window && i < itemCount; ++i) {
            RouteMapInput(s, nullptr, {}, inputEvents[i]);
        }
        return;
    }
    for (size_t i = 0; v.window && i < itemCount; ++i) {
        if (!DispatchPointer(s, panelObj, dataBuf, inputEvents[i])) {
            CancelMapPresses(s);
            Log("view=pointer_event_rejected");
            return;
        }
    }
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
