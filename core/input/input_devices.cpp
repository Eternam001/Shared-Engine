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

void CancelKeyboard(int s) {
    if (!IsSecondarySession(s)) return;
    auto& cl = secondaryKeyboards[s];
    cl.keyCount = 0;
    const auto& stateObj = cl.evt.stateObj;
    cl.clearFn = std::any_of(stateObj.begin(), stateObj.end(), [](std::uint8_t bits) { return bits != 0; });
}


std::uint8_t UnityKey(WPARAM keyValCode, LPARAM details) {
    const auto code = static_cast<unsigned>((static_cast<UINT_PTR>(details) >> 16) & 0x7f);
    const bool extentPx = (details & (1L << 24)) != 0;
    if (keyValCode == VK_PAUSE) return 76;
    if (keyValCode == VK_SNAPSHOT) return 74;
    // Unity Key uses physical positions. Set 1 scan codes preserve bindings across layouts.
    constexpr std::array<std::uint8_t, 89> normalCount{
        0, 60, 41, 42, 43, 44, 45, 46, 47, 48, 49, 50, 13, 14, 65, 3,
        31, 37, 19, 32, 34, 39, 35, 23, 29, 30, 11, 12, 2, 55, 15, 33,
        18, 20, 21, 22, 24, 25, 26, 6, 5, 4, 51, 10, 40, 38, 17, 36,
        16, 28, 27, 7, 8, 9, 52, 79, 53, 1, 72, 94, 95, 96, 97, 98,
        99, 100, 101, 102, 103, 73, 75, 91, 92, 93, 81, 88, 89, 90, 80, 85,
        86, 87, 84, 82, 0, 0, 106, 104, 105,
    };
    if (!extentPx) {
        if (keyValCode >= VK_F13 && keyValCode <= VK_F24) return static_cast<std::uint8_t>(112 + keyValCode - VK_F13);
        return code < normalCount.size() ? normalCount[code] : 0;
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


void RecordKeyboardEvent(int s, HWND window, UINT message, WPARAM keyValCode, LPARAM details) {
    if (!IsSecondarySession(s)) return;
    auto& v = views[s];
    auto& cl = secondaryKeyboards[s];
    if (window != v.window || !v.hasFrame || GetForegroundWindow() != window || !cl.device) return;
    if (keyValCode == VK_F4 && (details & (1L << 29))) return; // Windows handles Alt+F4.
    const bool pressed = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
    // Keep printable keys out of game shortcuts while editing text. ChatView
    // still needs the Up and Down shortcuts for message history.
    if (pressed && v.textFieldActive
        && keyValCode != VK_ESCAPE && keyValCode != VK_RETURN
        && keyValCode != VK_UP && keyValCode != VK_DOWN
        && keyValCode != VK_SHIFT && keyValCode != VK_LSHIFT && keyValCode != VK_RSHIFT
        && keyValCode != VK_CONTROL && keyValCode != VK_LCONTROL && keyValCode != VK_RCONTROL
        && keyValCode != VK_MENU && keyValCode != VK_LMENU && keyValCode != VK_RMENU) {
        return;
    }
    if (pressed && (details & (1L << 30))) return;
    const std::uint8_t code = UnityKey(keyValCode, details);
    if (!code) return;
    if (cl.keyCount == cl.keyBuffer.size()) CancelKeyboard(s);
    cl.keyBuffer[cl.keyCount++] = {code, pressed, ++v.nextInputSequence};
}


void** DeviceElements(FilterDevices filter) {
    const auto& listPtr = filter.listPtr;
    if (!filter.present || !listPtr.arrObj || listPtr.start < 0 || listPtr.lenVal <= 0
        || static_cast<std::uint64_t>(listPtr.start) + listPtr.lenVal > worldApi.arrayLength(listPtr.arrObj)) return nullptr;
    return reinterpret_cast<void**>(static_cast<char*>(listPtr.arrObj) + worldApi.arrayHeaderBytes()) + listPtr.start;
}


static void* ReaderActions(void* reference) {
    void* readerObj = reference ? viewApi.target(reference) : nullptr;
    return IsInstanceAlive(readerObj, keyboardApi.readerClass) ? keyboardApi.actions(readerObj, nullptr) : nullptr;
}


static bool DistinctReaders(int s, void* actions, void* keyboard = nullptr, void* mouse = nullptr) {
    const bool isNeutral = IsNeutralUnityHost();
    // A neutral host may have no PlayerInput. Check isolation between account windows.
    for (int k = 0; k < (isNeutral ? MAX_SESSIONS : 1); ++k) {
        if (k == s) continue;
        void* otherDevices = ReaderActions(k == 0 ? hostInputReader : secondaryKeyboards[k].secondaryReader);
        if (!otherDevices) {
            if (!isNeutral) return false;
            continue;
        }
        if (actions == otherDevices) return false;
        if (!keyboard) continue;
        const auto filter = keyboardApi.previousDevices(otherDevices, nullptr);
        void** previousDevices = DeviceElements(filter);
        if (!previousDevices) {
            if (!isNeutral) return false;
            continue;
        }
        void** endPos = previousDevices + filter.listPtr.lenVal;
        if (std::find(previousDevices, endPos, keyboard) != endPos || (mouse && std::find(previousDevices, endPos, mouse) != endPos))
            return false;
    }
    return true;
}


static bool IsolatedDevices(int s, void* keyboard, void* mouse) {
    void* actions = ReaderActions(secondaryKeyboards[s].secondaryReader);
    if (!keyboard || !actions) return false;
    const auto filter = keyboardApi.previousDevices(actions, nullptr);
    void** previousDevices = DeviceElements(filter);
    return previousDevices && filter.listPtr.lenVal == (mouse ? 2 : 1) && previousDevices[0] == keyboard
        && (!mouse || previousDevices[1] == mouse) && DistinctReaders(s, actions, keyboard, mouse);
}


CurrentDevices ReadCurrentDevices() {
    return {mouseApi.current(nullptr), mouseApi.currentPointer(nullptr)};
}


void SetCurrentDevices(CurrentDevices previousDevices) {
    mouseApi.setCurrent(previousDevices.mouse, nullptr);
    mouseApi.setCurrentPointer(previousDevices.pointer, nullptr);
}


void PairMouse(int s, void* keyboard, InputUser user) {
    if (!mouseApiReady || !IsSecondarySession(s)) return;
    auto& cl = secondaryKeyboards[s];
    auto& sou = secondaryMice[s];
    const char* layout = GetHostConfig().inputMouseLayoutName;
    if (!secondaryMouseLayoutRegistered) {
        void* json = bootstrapApi.str(GetHostConfig().inputMouseLayoutJson);
        keyboardApi.registerLayout(json, nullptr, {}, nullptr);
        secondaryMouseLayoutRegistered = true;
    }
    const auto prevDevices = ReadCurrentDevices();
    void* mouse = nullptr;
    {
        ScopedBoolFlag privateAddGuard(addingPrivateDeviceInProgress);
        mouse = keyboardApi.addDevice(bootstrapApi.str(layout), nullptr, nullptr, nullptr);
    }
    SetCurrentDevices(prevDevices);
    if (!mouse) return;
    const int id = keyboardApi.deviceId(mouse, nullptr);
    void* handle = viewApi.keep(mouse, false);
    if (handle && id > 0 && id <= UINT16_MAX && keyboardApi.stayActiveWithoutUnityFocus(mouse, nullptr)) {
        constexpr int noAccountSelected = 2;
        keyboardApi.pairDevice(mouse, user, noAccountSelected, nullptr);
        if (IsolatedDevices(s, keyboard, mouse)) {
            cl.mouse = handle;
            sou.evt.header.byteSize = mouseApi.eventSize;
            sou.evt.header.device = static_cast<std::uint16_t>(id);
            LogVerbose("input=mouse_paired");
            return;
        }
    }
    keyboardApi.removeDevice(mouse, nullptr);
    if (handle) viewApi.release(handle);
    Log("input=mouse_pairing_rejected");
}


bool PairKeyboard(int s) {
    if (!IsSecondarySession(s)) return false;
    auto& cl = secondaryKeyboards[s];
    if (!cl.secondaryReader || cl.pairingRejected) return false;
    if (cl.nextPairingRetryMs && GetTickCount64() < cl.nextPairingRetryMs) return false;
    auto& inputApi = keyboardApi;
    void* sessionReader = viewApi.target(cl.secondaryReader);
    if (!IsInstanceAlive(sessionReader, inputApi.readerClass)) return false;
    void* actionsS = inputApi.actions(sessionReader, nullptr);
    if (!actionsS || !DistinctReaders(s, actionsS)) return false;

    void* hostKeyboard = nullptr;
    if (void* actionsA = ReaderActions(hostInputReader)) {
        const auto hostFilter = inputApi.previousDevices(actionsA, nullptr);
        if (void** hostDevices = DeviceElements(hostFilter)) {
            for (int i = 0; !hostKeyboard && i < hostFilter.listPtr.lenVal; ++i) {
                void* device = hostDevices[i];
                for (void* clsPtr = device ? api.objectGetClass(device) : nullptr;
                     clsPtr; clsPtr = api.classGetParent(clsPtr)) {
                    if (clsPtr != inputApi.keyboardClass) continue;
                    hostKeyboard = device;
                    break;
                }
            }
        }
    }
    const bool isNeutral = IsNeutralUnityHost();
    if (!hostKeyboard && !isNeutral) return false;
    void* prevKeyboard = hostKeyboard ? hostKeyboard : (inputApi.currentKeyboard ? inputApi.currentKeyboard(nullptr) : nullptr);
    const char* layout = GetHostConfig().inputKeyboardLayoutName;
    if (!secondaryKeyboardLayoutRegistered) {
        void* json = bootstrapApi.str(GetHostConfig().inputKeyboardLayoutJson);
        inputApi.registerLayout(json, nullptr, {}, nullptr);
        secondaryKeyboardLayoutRegistered = true;
    }
    void* keyboard = nullptr;
    {
        ScopedBoolFlag privateAddGuard(addingPrivateDeviceInProgress);
        keyboard = inputApi.addDevice(bootstrapApi.str(layout), nullptr, nullptr, nullptr);
    }
    if (!keyboard) return false;
    if (prevKeyboard) inputApi.makeCurrent(prevKeyboard, nullptr);
    const int id = inputApi.deviceId(keyboard, nullptr);
    if (!inputApi.stayActiveWithoutUnityFocus(keyboard, nullptr) || id <= 0 || id > UINT16_MAX) {
        cl.pairingRejected = true;
        inputApi.removeDevice(keyboard, nullptr);
        Log("input=keyboard_layout_rejected");
        return false;
    }
    if (hostKeyboard && (!hostPhysicalKeyboard || viewApi.target(hostPhysicalKeyboard) != hostKeyboard)) {
        if (hostPhysicalKeyboard) viewApi.release(hostPhysicalKeyboard);
        hostPhysicalKeyboard = viewApi.keepWeak(hostKeyboard, false);
    }
    cl.hostKeyboard = hostKeyboard ? viewApi.keepWeak(hostKeyboard, false) : nullptr;
    cl.device = viewApi.keep(keyboard, false);
    if ((!isNeutral && !cl.hostKeyboard) || !cl.device) {
        inputApi.removeDevice(keyboard, nullptr);
        if (cl.hostKeyboard) viewApi.release(cl.hostKeyboard);
        if (cl.device) viewApi.release(cl.device);
        cl.hostKeyboard = cl.device = nullptr;
        cl.pairingRejected = true;
        return false;
    }
    constexpr int noAccountSelected = 2, removePrevDevices = 8;
    auto user = inputApi.user(sessionReader, nullptr);
    if (!inputApi.userValid(&user, nullptr)) user = {};
    user = inputApi.pairDevice(keyboard, user,
        noAccountSelected | removePrevDevices, nullptr);
    bootstrapApi.writeField(sessionReader, inputApi.userField, &user);
    inputApi.associateActions(&user, actionsS, nullptr);
    if (!IsolatedDevices(s, keyboard, nullptr)) {
        ReleaseKeyboard(s, true);
        // PlayerInput recreation can temporarily leave a session without a keyboard.
        cl.nextPairingRetryMs = GetTickCount64() + 500;
        LogVerbose("input=keyboard_pairing_retry");
        return false;
    }
    cl.nextPairingRetryMs = 0;
    cl.evt.header.device = static_cast<std::uint16_t>(id);
    PairMouse(s, keyboard, user);
    LogVerbose("input=keyboard_paired");
    return true;
}


void ApplyKeyboardState(int s, void* keyboard, UnityKeyboardEvent& evt) {
    keyboardApi.eventTime(&evt, keyboardApi.inputTime(nullptr), nullptr);
    const int prevItem = processSessionKey;
    processSessionKey = s;
    // Synchronous InputSystem shortcut handlers (e.g. F1 skip turn, spell hotkeys)
    // clear combat previews and access per-session entity/zone statics.
    const int destTarget = (GetCurrentThreadId() == mainThread && IsSecondarySession(s))
        ? s : UNKNOWN_SESSION;
    const auto prevVal = EnterVisualContext(destTarget, SwitchOrigin::UiPointer);
    __try {
        constexpr int defaultUpdate = 0;
        keyboardApi.applyState(keyboard, &evt, defaultUpdate, nullptr);
    } __finally {
        LeaveVisualContext(prevVal);
        processSessionKey = prevItem;
    }
}


static void* PrepareSessionKeyboard(int s, void*& keyboardRef) {
    keyboardRef = nullptr;
    if (!keyboardApiReady || !IsSecondarySession(s)) return nullptr;
    auto& v = views[s];
    auto& cl = secondaryKeyboards[s];
    if (!v.window || !v.hasFrame || !cl.secondaryReader) return nullptr;
    if (!cl.device && !PairKeyboard(s)) {
        if (!cl.loggedReaders && worlds[s].show) {
            cl.loggedReaders = true;
            Log("input=keyboard_devices_unavailable");
        }
        return nullptr;
    }

    auto& evt = cl.evt;
    const bool focus = GetForegroundWindow() == v.window;
    if (!focus) CancelKeyboard(s);
    if (cl.restoreCurrent && !focus) {
        if (cl.hostKeyboard) {
            void* hostKeyboard = viewApi.target(cl.hostKeyboard);
            if (hostKeyboard) keyboardApi.makeCurrent(hostKeyboard, nullptr);
        }
        cl.restoreCurrent = false;
    }
    if (!cl.keyCount && !cl.clearFn) return nullptr;
    if (!cl.device) return nullptr;
    void* keyboard = viewApi.target(cl.device);
    if (!IsolatedDevices(s, keyboard, cl.mouse ? viewApi.target(cl.mouse) : nullptr)) {
        ReleaseKeyboard(s, true);
        LogVerbose("input=keyboard_pairing_reset");
        return nullptr;
    }
    if (!keyboardApi.activeDevice(keyboard, nullptr)) {
        if (keyboardApi.enableDevice) {
            keyboardApi.enableDevice(keyboard, nullptr);
        }
    }
    if (!keyboardApi.activeDevice(keyboard, nullptr)) {
        cl.keyCount = 0;
        cl.evt.stateObj = {};
        cl.clearFn = false;
        if (!cl.loggedInactive) {
            cl.loggedInactive = true;
            Log("input=keyboard_suspended_by_unity");
        }
        return nullptr;
    }
    keyboardRef = cl.device;
    if (cl.clearFn) {
        cl.clearFn = false;
        evt.stateObj = {};
        ApplyKeyboardState(s, keyboard, evt);
        if (cl.device != keyboardRef) return nullptr;
        if (!focus && ForegroundWindowSession() == 0) {
            if (cl.hostKeyboard) {
                if (void* hostKeyboard = viewApi.target(cl.hostKeyboard)) {
                    keyboardApi.makeCurrent(hostKeyboard, nullptr);
                    cl.restoreCurrent = false;
                }
            } else {
                cl.restoreCurrent = false;
            }
        } else {
            cl.restoreCurrent = true;
        }
    }
    return focus ? keyboard : nullptr;
}


static bool ProcessKeyboardKey(int s, void* keyboard, void* keyboardRef, const WindowKey& entryItem) {
    auto& v = views[s];
    auto& cl = secondaryKeyboards[s];
    if (!v.window || GetForegroundWindow() != v.window || cl.device != keyboardRef) {
        return false;
    }
    keyboardApi.makeCurrent(keyboard, nullptr);
    keyboardApi.keyState(cl.evt.stateObj.data(), entryItem.keyValCode, entryItem.pressed, nullptr);
    ApplyKeyboardState(s, keyboard, cl.evt);
    if (cl.device != keyboardRef) return false;
    if (entryItem.pressed && !cl.loggedKey) {
        cl.loggedKey = true;
        void* ctrlObj = keyboardApi.keyControl(keyboard, entryItem.keyValCode, nullptr);
        LogVerbose(ctrlObj && keyboardApi.keyDown(ctrlObj, nullptr)
            ? "input=keyboard_press_verified"
            : "input=keyboard_press_missing");
    }
    cl.restoreCurrent = true;
    return true;
}


bool HasPendingMapClick(int s) {
    if (!IsSecondarySession(s) || !worldApiReady || !worlds[s].show || !SessionMapFocus(s)) {
        return false;
    }
    const int frameCount = worldApi.frameCount();
    // Only left (0) and right (1) buttons are consumed by InteractiveCellManager.
    return worlds[s].buttons[0].PendingRead(frameCount)
        || worlds[s].buttons[1].PendingRead(frameCount);
}


void UpdateKeyboard(int s) {
    void* keyboardRef = nullptr;
    void* keyboard = PrepareSessionKeyboard(s, keyboardRef);
    if (!keyboard) return;
    auto& cl = secondaryKeyboards[s];
    const auto keyBuffer = cl.keyBuffer;
    const size_t itemCount = cl.keyCount;
    cl.keyCount = 0;
    for (size_t i = 0; i < itemCount; ++i) {
        if (!ProcessKeyboardKey(s, keyboard, keyboardRef, keyBuffer[i])) return;
    }
}


void UpdateWindowInput(int s) {
    static thread_local bool inProgressFlag = false;
    if (inProgressFlag || !IsSecondarySession(s)) return;
    auto& v = views[s];
    auto& cl = secondaryKeyboards[s];
    if (!v.window) return;

    inProgressFlag = true;
    __try {
        void* keyboardRef = nullptr;
        void* keyboard = keyboardApiReady ? PrepareSessionKeyboard(s, keyboardRef) : nullptr;
        const size_t ptrCount = v.inputEventCount;
        const size_t kbCount = keyboard ? cl.keyCount : 0;
        if (!ptrCount && !kbCount) return;

        void* panelObj = ptrCount ? CurrentSecondaryPanel(s) : nullptr;
        void* dataBuf = (ptrCount && v.pointerDataHandle) ? viewApi.target(v.pointerDataHandle) : nullptr;
        size_t iPtr = 0;
        size_t iKey = 0;

        while (v.window && (iPtr < ptrCount || iKey < kbCount)) {
            const bool aPtr = iPtr < ptrCount && iPtr < v.inputEventCount;
            const bool aKey = keyboard && iKey < kbCount && iKey < cl.keyCount
                && cl.device == keyboardRef && GetForegroundWindow() == v.window;
            if (!aPtr && !aKey) break;

            const bool nextKeyboard = aKey && (!aPtr || cl.keyBuffer[iKey].sequence < v.inputEvents[iPtr].sequence);
            if (nextKeyboard) {
                // Keep shortcuts (F1, spell hotkeys) strictly behind any unread map click so
                // F1 cannot cancel or overtake a fast spell click before InteractiveCellManager reads it.
                if (HasPendingMapClick(s)) break;
                const WindowKey keyValCode = cl.keyBuffer[iKey];
                ++iKey;
                if (!ProcessKeyboardKey(s, keyboard, keyboardRef, keyValCode)) {
                    keyboard = nullptr;
                }
            } else {
                const WindowEvent entryItem = v.inputEvents[iPtr];
                if (HasPendingMapClick(s)) {
                    const bool releaseHeldButton = entryItem.type == InputKind::Release
                        && entryItem.mouseBtn >= 0 && entryItem.mouseBtn < 2
                        && worlds[s].buttons[entryItem.mouseBtn].isDown;
                    if (!releaseHeldButton && entryItem.type != InputKind::Cancel && entryItem.type != InputKind::Leave) {
                        break;
                    }
                }
                ++iPtr;
                if (!panelObj || !dataBuf) {
                    RouteMapInput(s, nullptr, {}, entryItem);
                } else if (!DispatchPointer(s, panelObj, dataBuf, entryItem)) {
                    CancelMapPresses(s);
                    Log("view=pointer_event_rejected");
                    iPtr = ptrCount;
                    break;
                }
                if (!v.window) break;
                if (iPtr < ptrCount) {
                    panelObj = CurrentSecondaryPanel(s);
                    dataBuf = v.pointerDataHandle ? viewApi.target(v.pointerDataHandle) : nullptr;
                }
            }
        }

        if (iPtr > 0) {
            const size_t remainingVal = v.inputEventCount > iPtr ? v.inputEventCount - iPtr : 0;
            if (remainingVal > 0) {
                std::memmove(v.inputEvents.data(), v.inputEvents.data() + iPtr, remainingVal * sizeof(WindowEvent));
            }
            v.inputEventCount = remainingVal;
        }
        if (iKey > 0) {
            const size_t remainingVal = cl.keyCount > iKey ? cl.keyCount - iKey : 0;
            if (remainingVal > 0) {
                std::memmove(cl.keyBuffer.data(), cl.keyBuffer.data() + iKey, remainingVal * sizeof(WindowKey));
            }
            cl.keyCount = remainingVal;
        }
    } __finally {
        inProgressFlag = false;
    }
}


namespace {

void* CurrentPrimaryPanel() {
    if (!pointerApiReady) return nullptr;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (!views[s].primaryPanelHandle) continue;
        void* panelSettings = viewApi.target(views[s].primaryPanelHandle);
        if (IsInstanceAlive(panelSettings, viewApi.panelClass)) {
            return pointerApi.panelObj(panelSettings, nullptr);
        }
    }
    return nullptr;
}

bool FocusedWindowHasEditableText(int focusS) {
    if (!pointerApiReady || !pointerApi.focusController || !pointerApi.leafFocusedElement) {
        return false;
    }
    void* panelObj = nullptr;
    if (IsSecondarySession(focusS)) {
        panelObj = CurrentSecondaryPanel(focusS);
    } else if (focusS == 0) {
        panelObj = CurrentPrimaryPanel();
    }
    if (!panelObj) return false;
    void* controller = pointerApi.focusController(panelObj, nullptr);
    void* focus = controller ? pointerApi.leafFocusedElement(controller, nullptr) : nullptr;
    return IsUiTextElement(focus);
}

} // namespace


void SyncSharedKeyboardFocus() {
    if (!keyboardApiReady) return;

    const int focusS = ForegroundWindowSession();
    static int lastFocusedSlot = UNKNOWN_SESSION;
    const bool focusAChange = focusS != lastFocusedSlot;
    lastFocusedSlot = focusS;

    // CheckEventValidity reads modifiers from Keyboard.current across all sessions.
    void* expectedKeyboard = nullptr;
    if (focusS == 0 && hostPhysicalKeyboard) {
        expectedKeyboard = viewApi.target(hostPhysicalKeyboard);
    } else if (IsSecondarySession(focusS) && secondaryKeyboards[focusS].device) {
        expectedKeyboard = viewApi.target(secondaryKeyboards[focusS].device);
    }
    if (expectedKeyboard) {
        if (!keyboardApi.currentKeyboard || keyboardApi.currentKeyboard(nullptr) != expectedKeyboard) {
            keyboardApi.makeCurrent(expectedKeyboard, nullptr);
        }
    }

    // Closing a popup or switching windows can drop FocusOutEvent and block shortcuts.
    // Clear the stale flag only after checking the active view for an editable field.
    if (!keyboardApi.textFocusActive || !keyboardApi.textInputFocusField || !uiApiReady) {
        return;
    }
    static ULONGLONG desyncStartMs = 0;
    static bool loggedUnblock = false;
    if (!keyboardApi.textFocusActive(nullptr)) {
        desyncStartMs = 0;
        return;
    }
    if (IsValidSession(focusS) && FocusedWindowHasEditableText(focusS)) {
        desyncStartMs = 0;
        return;
    }
    const ULONGLONG nowTick = GetTickCount64();
    if (focusAChange || (desyncStartMs != 0 && nowTick - desyncStartMs >= 250)) {
        std::uint8_t falseVal = 0;
        uiApi.writeStatic(keyboardApi.textInputFocusField, &falseVal);
        desyncStartMs = 0;
        if (!loggedUnblock) {
            loggedUnblock = true;
            LogVerbose("input=text_focus_unblocked");
        }
    } else if (desyncStartMs == 0) {
        desyncStartMs = nowTick;
    }
}


void ReleaseKeyboard(int s, bool readerGuards) {
    if (!IsSecondarySession(s)) return;
    auto& cl = secondaryKeyboards[s];
    if (cl.mouse) {
        if (void* mouse = viewApi.target(cl.mouse)) keyboardApi.removeDevice(mouse, nullptr);
    }
    if (cl.device) {
        if (void* keyboard = viewApi.target(cl.device)) keyboardApi.removeDevice(keyboard, nullptr);
    }
    if (cl.hostKeyboard) {
        if (void* keyboard = viewApi.target(cl.hostKeyboard)) keyboardApi.makeCurrent(keyboard, nullptr);
    }
    for (void* handle : {cl.hostKeyboard, cl.device, cl.mouse}) {
        if (handle) viewApi.release(handle);
    }
    void* sessionReader = cl.secondaryReader;
    void* serviceS = cl.secondaryService;
    cl = {};
    secondaryMice[s] = {};
    if (readerGuards) {
        cl.secondaryReader = sessionReader;
        cl.secondaryService = serviceS;
    } else {
        if (sessionReader) viewApi.release(sessionReader);
        if (serviceS) viewApi.release(serviceS);
    }
}


bool SessionMapFocus(int s) {
    return IsSecondarySession(s) && views[s].window && views[s].hasFrame
        && GetForegroundWindow() == views[s].window;
}


bool IsSecondaryMapVisible(int s) {
    return IsSecondarySession(s) && worlds[s].show;
}


void CancelMapPresses(int s) {
    if (!IsSecondarySession(s)) return;
    worlds[s].buttons = {};
    worlds[s].wheel = {};
    worlds[s].pointerOverUi = false;
}


bool IsVisualElement(void* destTarget) {
    for (void* type = destTarget ? api.objectGetClass(destTarget) : nullptr; type; type = api.classGetParent(type)) {
        if (type == worldApi.visualClass) return true;
    }
    return false;
}


bool UiConsumesPointer(int s, void* panelObj, Vec2 position) {
    if (!panelObj || !IsSecondarySession(s)) return false;
    void* rootNode = worldApi.panelRootElement(panelObj, nullptr);
    if (!rootNode) return false;
    const auto frameRect = worldApi.elementWorldBound(rootNode, nullptr);
    if (!(frameRect.widthPx > 0.0f && frameRect.heightPx > 0.0f)) return false;
    const auto coversPanel = [frameRect](UnityRect zone) {
        constexpr float marginPx = 1.0f;
        return zone.x <= frameRect.x + marginPx && zone.y <= frameRect.y + marginPx
            && zone.x + zone.widthPx >= frameRect.x + frameRect.widthPx - marginPx
            && zone.y + zone.heightPx >= frameRect.y + frameRect.heightPx - marginPx;
    };
    const int ptrId = views[s].pointerId;
    void* capture = worldApi.pointerCaptured(panelObj, ptrId, nullptr);
    if (IsVisualElement(capture) && !coversPanel(worldApi.elementWorldBound(capture, nullptr))) return true;
    constexpr int pickingPosition = 0;
    void* leafElem = worldApi.pickElement(panelObj, position, ptrId, nullptr);
    int depthVal = 0;
    for (void* p = leafElem; p && p != rootNode && depthVal < 4; p = worldApi.visualElementParent(p, nullptr)) {
        ++depthVal;
    }
    for (void* destTarget = leafElem;
         destTarget && destTarget != rootNode;
         destTarget = worldApi.visualElementParent(destTarget, nullptr)) {
        if (worldApi.selectionMode(destTarget, nullptr) == pickingPosition
            && (depthVal >= 3 || !coversPanel(worldApi.elementWorldBound(destTarget, nullptr)))) {
            return true;
        }
        if (depthVal > 0) --depthVal;
    }
    return false;
}


void RouteMapInput(int s, void* panelObj, Vec2 panelPosition, const WindowEvent& entryItem) {
    if (!IsSecondarySession(s)) return;
    auto& m = worlds[s];
    if (entryItem.type == InputKind::Cancel) {
        CancelMapPresses(s);
        return;
    }
    if (entryItem.type == InputKind::Leave) {
        m.pointerOverUi = false;
        return;
    }
    if (!m.show || !SessionMapFocus(s)) return;
    m.pointerOverUi = UiConsumesPointer(s, panelObj, panelPosition);
    if (entryItem.type == InputKind::Wheel && !m.pointerOverUi) {
        m.wheel.x += entryItem.wheel.x;
        m.wheel.y += entryItem.wheel.y;
    }
    if (entryItem.mouseBtn < 0 || static_cast<size_t>(entryItem.mouseBtn) >= m.buttons.size()) return;
    const int frameCount = worldApi.frameCount();
    auto& mouseBtn = m.buttons[entryItem.mouseBtn];
    if (entryItem.type == InputKind::Release) {
        mouseBtn.Release(frameCount, {entryItem.position.x, ViewHeight(s) - 1.0f - entryItem.position.y, 0.0f});
    } else if (entryItem.type == InputKind::Press) {
        if (m.pointerOverUi) {
            if (!secondaryPressBlockedByUiObserved) {
                secondaryPressBlockedByUiObserved = true;
                LogVerbose("input=click_consumed_by_ui");
            }
            return;
        }
        mouseBtn.Pressed(frameCount, {entryItem.position.x, ViewHeight(s) - 1.0f - entryItem.position.y, 0.0f});
        if (!secondaryGroundPressObserved) {
            secondaryGroundPressObserved = true;
            LogVerbose("input=click_forwarded_to_map");
        }
    }
}


bool SessionWindowPosition(int s, Vec3& position) {
    if (!IsSecondarySession(s)) return false;
    auto& v = views[s];
    POINT mouse{};
    RECT client{};
    if (!SessionMapFocus(s) || !GetCursorPos(&mouse)
        || WindowFromPoint(mouse) != v.window || !ScreenToClient(v.window, &mouse)
        || !GetClientRect(v.window, &client)) {
        return false;
    }
    const RECT image = ImageRect(s, client);
    if (!PtInRect(&image, mouse) || image.left == image.right || image.top == image.bottom) {
        return false;
    }
    // Unity uses a bottom-left origin even over UI elements.
    position = {
        static_cast<float>(mouse.x - image.left) * v.bitmap.bmiHeader.biWidth / (image.right - image.left),
        static_cast<float>(image.bottom - 1 - mouse.y) * ViewHeight(s) / (image.bottom - image.top),
        0.0f};
    return true;
}


bool ApplyTemporaryMouseState(int s, Vec2 position, std::uint16_t buttons, UnityMouseState& prevItem) {
    if (!IsSecondarySession(s)) return false;
    void* mouse = secondaryKeyboards[s].mouse ? viewApi.target(secondaryKeyboards[s].mouse) : nullptr;
    if (!mouse || !mouseApiReady || !keyboardApiReady || !keyboardApi.activeDevice(mouse, nullptr)) {
        return false;
    }
    auto& sou = secondaryMice[s];
    prevItem = sou.evt.stateObj;
    auto tempObj = prevItem;
    tempObj.position = position;
    tempObj.delta = {};
    tempObj.buttons = buttons;
    tempObj.clicks = buttons ? 1 : 0;
    const auto currDevices = ReadCurrentDevices();
    auto& evt = sou.evt;
    evt.stateObj = tempObj;
    keyboardApi.eventTime(&evt, keyboardApi.inputTime(nullptr), nullptr);
    __try {
        keyboardApi.applyState(mouse, &evt, 0, nullptr);
    } __finally {
        SetCurrentDevices(currDevices);
    }
    return true;
}


bool ApplyTemporaryMousePosition(int s, Vec2 position, UnityMouseState& prevItem) {
    if (!IsSecondarySession(s)) return false;
    return ApplyTemporaryMouseState(s, position, secondaryMice[s].evt.stateObj.buttons, prevItem);
}


void RestoreMouseState(int s, const UnityMouseState& prevItem) {
    if (!IsSecondarySession(s)) return;
    void* mouse = secondaryKeyboards[s].mouse ? viewApi.target(secondaryKeyboards[s].mouse) : nullptr;
    if (!mouse || !mouseApiReady || !keyboardApiReady || !keyboardApi.activeDevice(mouse, nullptr)) {
        return;
    }
    const auto currDevices = ReadCurrentDevices();
    auto& evt = secondaryMice[s].evt;
    evt.stateObj = prevItem;
    keyboardApi.eventTime(&evt, keyboardApi.inputTime(nullptr), nullptr);
    __try {
        keyboardApi.applyState(mouse, &evt, 0, nullptr);
    } __finally {
        SetCurrentDevices(currDevices);
    }
}


bool SessionMapPosition(int s, Vec3& position) {
    if (!IsSecondarySession(s) || !worlds[s].show || !SessionMapFocus(s)) {
        return false;
    }
    const int frameCount = worldApi.frameCount();
    for (const auto& mouseBtn : worlds[s].buttons) {
        if (mouseBtn.pressed.Available(frameCount)) {
            position = mouseBtn.position;
            return true;
        }
        if (mouseBtn.releaseFlag.Available(frameCount)) {
            position = mouseBtn.releasePosition;
            return true;
        }
    }
    if (worlds[s].pointerOverUi) {
        return false;
    }
    return SessionWindowPosition(s, position);
}


void UpdateMouse(int s) {
    if (!IsSecondarySession(s)) return;
    auto& m = worlds[s];
    auto& cl = secondaryKeyboards[s];
    auto& sou = secondaryMice[s];
    const auto wheel = m.wheel;
    m.wheel = {};
    void* mouse = cl.mouse ? viewApi.target(cl.mouse) : nullptr;
    if (!mouse || !keyboardApi.activeDevice(mouse, nullptr)) return;
    void* keyboard = cl.device ? viewApi.target(cl.device) : nullptr;
    if (!IsolatedDevices(s, keyboard, mouse)) {
        ReleaseKeyboard(s, true);
        LogVerbose("input=mouse_pairing_reset");
        return;
    }
    UnityMouseState stateObj{};
    Vec3 iterCursor{};
    const bool terrain = SessionMapPosition(s, iterCursor);
    stateObj.position = terrain ? Vec2{iterCursor.x, iterCursor.y} : Vec2{-1.0f, -1.0f};
    const auto& prevItem = sou.evt.stateObj;
    if (terrain && sou.positionKnown) {
        stateObj.delta = {stateObj.position.x - prevItem.position.x, stateObj.position.y - prevItem.position.y};
    }
    sou.positionKnown = terrain;
    if (SessionMapFocus(s) && m.show) {
        stateObj.wheel = wheel;
        if (terrain) {
            const int frameCount = worldApi.frameCount();
            for (size_t i = 0; i < m.buttons.size(); ++i) {
                if (m.buttons[i].Held(frameCount)) stateObj.buttons |= static_cast<std::uint16_t>(1u << i);
            }
            stateObj.clicks = stateObj.buttons ? 1 : 0;
        }
    }
    if (stateObj.position.x == prevItem.position.x && stateObj.position.y == prevItem.position.y
        && stateObj.delta.x == prevItem.delta.x && stateObj.delta.y == prevItem.delta.y
        && stateObj.wheel.x == prevItem.wheel.x && stateObj.wheel.y == prevItem.wheel.y
        && stateObj.buttons == prevItem.buttons) return;
    const auto currDevices = ReadCurrentDevices();
    auto& evt = sou.evt;
    evt.stateObj = stateObj;
    keyboardApi.eventTime(&evt, keyboardApi.inputTime(nullptr), nullptr);
    __try {
        keyboardApi.applyState(mouse, &evt, 0, nullptr);
    } __finally {
        SetCurrentDevices(currDevices);
    }
    if (!sou.loggedWheel && (stateObj.wheel.x != 0.0f || stateObj.wheel.y != 0.0f)) {
        sou.loggedWheel = true;
        LogVerbose("input=mouse_wheel_forwarded");
    }
}


void InvokeMouseReader(void* service, std::uintptr_t next, SessionCall call, const void* original,
                         const void* methodInfo) {
    if (call == SessionCall::ReadGridMouse) {
        reinterpret_cast<void (*)(void*, std::uintptr_t, const void*)>(original)(service, next, methodInfo);
    } else {
        reinterpret_cast<void (*)(void*, const void*)>(original)(service, methodInfo);
    }
}


void HandleMapMouse(void* service, std::uintptr_t next, SessionCall call, const void* original,
                     const void* methodInfo) {
    if (!service || mainThread != GetCurrentThreadId() || !IsSecondaryWorldActive()) {
        InvokeMouseReader(service, next, call, original, methodInfo);
        return;
    }
    const int s = SessionFromMapService(call == SessionCall::ReadGridMouse ? mapApi.cells : mapApi.iterCursor,
                                        service);
    if (!IsValidSession(s)) {
        InvokeMouseReader(service, next, call, original, methodInfo);
        return;
    }
    // Only the foreground view controls the shared DofusCursor layers.
    const int focus = ForegroundWindowSession();
    if (call == SessionCall::ReadCursorMouse && focus >= 0 && s != focus) {
        return;
    }
    const auto prevVal = EnterVisualContext(s);
    __try {
        if (IsSecondarySession(s) && secondaryKeyboards[s].mouse && !secondaryMice[s].loggedRead
            && secondaryMice[s].positionKnown) {
            secondaryMice[s].loggedRead = true;
            LogVerbose("input=mouse_map_read_active");
        }
        InvokeMouseReader(service, next, call, original, methodInfo);
        // InteractiveCellManager just consumed any pending map press/release for this frame.
        // Immediately flush queued shortcuts (e.g. F1, next spell) once the click barrier clears.
        if (call == SessionCall::ReadGridMouse && IsSecondarySession(s) && views[s].textureHandle
            && (views[s].inputEventCount > 0 || secondaryKeyboards[s].keyCount > 0)
            && !HasPendingMapClick(s)) {
            UpdateWindowInput(s);
            if (keyboardApiReady) UpdateMouse(s);
        }
    } __finally {
        LeaveVisualContext(prevVal);
    }
}


void HandleInputDeviceChangeNotification(void* device, int change, const void* original,
                                             const void* methodInfo) {
    if (ShouldSkipPrivateDeviceChangeNotification(
            GetCurrentThreadId() == mainThread, addingPrivateDeviceInProgress, change)) {
        static bool log = false;
        if (!log) {
            log = true;
            LogVerbose("input=private_device_notification_skipped");
        }
        return;
    }
    reinterpret_cast<void (*)(void*, int, const void*)>(original)(device, change, methodInfo);
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
