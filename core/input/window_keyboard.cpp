#include "presentation/view_state.h"
#include "sessions/ui_state.h"
#include "world/map_state.h"
#include "world/world_state.h"

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

namespace {

int UnityUiKeyCode(WPARAM keyValCode, LPARAM details) {
    const bool extentPx = (details & (1L << 24)) != 0;
    if (keyValCode >= 'A' && keyValCode <= 'Z') return static_cast<int>('a' + (keyValCode - 'A'));
    if (keyValCode >= '0' && keyValCode <= '9') return static_cast<int>(keyValCode);
    switch (keyValCode) {
    case VK_BACK: return 8;
    case VK_TAB: return 9;
    case VK_RETURN: return extentPx ? 271 : 13;
    case VK_ESCAPE: return 27;
    case VK_SPACE: return 32;
    case VK_DELETE: return 127;
    case VK_UP: return 273;
    case VK_DOWN: return 274;
    case VK_RIGHT: return 275;
    case VK_LEFT: return 276;
    case VK_INSERT: return 277;
    case VK_HOME: return 278;
    case VK_END: return 279;
    case VK_PRIOR: return 280;
    case VK_NEXT: return 281;
    default: return 0;
    }
}

int Win32KeyboardModifiers() {
    int mods = 0;
    if (GetKeyState(VK_SHIFT) < 0) mods |= 1;
    if (GetKeyState(VK_CONTROL) < 0) mods |= 2;
    if (GetKeyState(VK_MENU) < 0) mods |= 4;
    if (GetKeyState(VK_CAPITAL) & 1) mods |= 32;
    return mods;
}

void QueueUiKeyboardEvent(int s, const UiKeyEvent& evt) {
    auto& v = views[s];
    if (v.uiKeyEventCount >= v.uiKeyEvents.size()) {
        std::memmove(v.uiKeyEvents.data(), v.uiKeyEvents.data() + 1,
                     (v.uiKeyEvents.size() - 1) * sizeof(UiKeyEvent));
        --v.uiKeyEventCount;
    }
    v.uiKeyEvents[v.uiKeyEventCount++] = evt;
}

} // namespace


bool IsUiTextElement(void* destTarget) {
    if (!destTarget || !pointerApi.textElementClass) return false;
    bool isText = false;
    for (void* type = api.objectGetClass(destTarget); type; type = api.classGetParent(type)) {
        if (type == pointerApi.textElementClass) {
            isText = true;
            break;
        }
    }
    if (!isText) return false;
    // Read-only TextElements include buttons and labels. They must leave shortcuts enabled.
    if (pointerApi.isTextReadOnly && pointerApi.isTextReadOnly(destTarget, nullptr)) {
        return false;
    }
    return true;
}


void RecordUiKeyEvent(int s, HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (!IsSecondarySession(s)) return;
    auto& v = views[s];
    if (window != v.window || !v.hasFrame || GetForegroundWindow() != window) return;
    if (message == WM_CHAR) {
        const auto ch = static_cast<std::uint16_t>(wParam);
        if (ch < 0x20 || ch == 0x7F) return;
        int mods = Win32KeyboardModifiers();
        if ((mods & 6) == 6) mods &= ~6;
        if (mods & 2) return;
        QueueUiKeyboardEvent(s, {true, ch, 0, mods});
        return;
    }
    const bool pressed = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
    const int code = UnityUiKeyCode(wParam, lParam);
    if (!code) return;
    // TextEditingUtilities expects FunctionKey for Delete, Backspace and navigation
    // keys even when combined with Ctrl or Shift.
    const bool fnKey = code == 8 || code == 127 || (code >= 273 && code <= 281);
    constexpr int fnModifier = 1 << 6;
    const int mods = Win32KeyboardModifiers() | (fnKey ? fnModifier : 0);
    if (pressed) {
        const bool editShortcut = (mods & 2) != 0 && ((mods & 4) == 0);
        const bool ctrlKey = fnKey || code == 9 || code == 13 || code == 27 || code == 271;
        if (ctrlKey || editShortcut) {
            QueueUiKeyboardEvent(s, {true, 0, code, mods});
        }
    } else {
        QueueUiKeyboardEvent(s, {false, 0, code, mods});
    }
}


void UpdateUiKeyboardInput(int s) {
    if (!IsSecondarySession(s)) return;
    auto& v = views[s];
    if (!SessionMapFocus(s) && !v.uiKeyEventCount) {
        v.textFieldActive = false;
        return;
    }
    if (!v.window || !v.hasFrame || !pointerApiReady
        || !pointerApi.focusController || !pointerApi.leafFocusedElement
        || !pointerApi.eventTarget || !pointerApi.keyDownEvent.created || !pointerApi.keyUpEvent.created) {
        v.textFieldActive = false;
        v.uiKeyEventCount = 0;
        return;
    }
    void* panelObj = CurrentSecondaryPanel(s);
    if (!panelObj) {
        v.textFieldActive = false;
        v.uiKeyEventCount = 0;
        return;
    }
    void* controller = pointerApi.focusController(panelObj, nullptr);
    void* focus = controller ? pointerApi.leafFocusedElement(controller, nullptr) : nullptr;
    v.textFieldActive = SessionMapFocus(s) && IsUiTextElement(focus);
    if (!v.uiKeyEventCount) return;
    const auto inputEvents = v.uiKeyEvents;
    const size_t itemCount = v.uiKeyEventCount;
    v.uiKeyEventCount = 0;
    void* destTarget = focus ? focus : (worldApiReady ? worldApi.panelRootElement(panelObj, nullptr) : nullptr);
    if (!destTarget) return;
    const auto prevVal = EnterVisualContext(s, SwitchOrigin::UiPointer);
    __try {
        for (size_t i = 0; i < itemCount && v.window; ++i) {
            const auto& e = inputEvents[i];
            const auto& previousFactory = e.pressed ? pointerApi.keyDownEvent : pointerApi.keyUpEvent;
            std::uint16_t ch = e.character;
            int code = e.keyCode;
            int mods = e.modifiers;
            void* args[]{&ch, &code, &mods};
            void* exception = nullptr;
            void* evt = pointerApi.invoke(previousFactory.created, nullptr, args, &exception);
            if (exception || !evt) continue;
            pointerApi.eventTarget(evt, destTarget, nullptr);
            pointerApi.sendEvent(panelObj, evt, 1, nullptr);
            pointerApi.invoke(previousFactory.released, evt, nullptr, &exception);
            if (!v.loggedTextInput && e.character != 0) {
                v.loggedTextInput = true;
                LogVerbose("ui=keyboard_text_input_active");
            }
            controller = pointerApi.focusController(panelObj, nullptr);
            focus = controller ? pointerApi.leafFocusedElement(controller, nullptr) : nullptr;
            v.textFieldActive = SessionMapFocus(s) && IsUiTextElement(focus);
            destTarget = focus ? focus : destTarget;
        }
    } __finally {
        LeaveVisualContext(prevVal);
    }
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
