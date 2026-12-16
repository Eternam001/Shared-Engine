#include "input_state.h"
#include "presentation/view_state.h"
#include "host/host_hooks.h"
#include <client_symbols_generated.h>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

bool BindKeyboardApi(HMODULE gameModule) {
    auto& keyboard = keyboardApi;
    auto inputType = [](const char* nameStr) { return FindClass("UnityEngine.InputSystem", nameStr); };
    auto lowLevelType = [](const char* nameStr) { return FindClass("UnityEngine.InputSystem.LowLevel", nameStr); };
    void* service = FindClass("", symbols::Input_ServiceClass);
    void* entryItem = inputType("InputSystem");
    void* str = FindClass("System", "String");
    void* stateType = lowLevelType("InputState");
    void* deviceType = inputType("InputDevice");
    void* stateObj = lowLevelType("KeyboardState");
    void* user = FindClass("UnityEngine.InputSystem.Users", "InputUser");
    keyboard.keyboardClass = inputType("Keyboard");
    keyboard.readerClass = inputType("PlayerInput");
    if (!service || !entryItem || !str || !stateType || !deviceType || !stateObj || !user
        || !keyboard.keyboardClass || !keyboard.readerClass) return false;

    keyboard.busField = api.classGetFieldFromName(service, symbols::Input_ServiceBusField);
    keyboard.userField = api.classGetFieldFromName(keyboard.readerClass, "m_InputUser");
    void* iterCursor = nullptr;
    while (const void* methodInfo = viewApi.methods(entryItem, &iterCursor)) {
        const char* nameStr = viewApi.methodName(methodInfo);
        if (std::strcmp(nameStr, "RegisterLayout") == 0 && viewApi.paramCount(methodInfo) == 3
            && viewApi.classFromType(viewApi.parameter(methodInfo, 0)) == str) {
            BindMethod(methodInfo, keyboard.registerLayout);
            break;
        }
    }
    iterCursor = nullptr;
    while (const void* methodInfo = viewApi.methods(stateType, &iterCursor)) {
        if (std::strcmp(viewApi.methodName(methodInfo), "Change") == 0 && viewApi.paramCount(methodInfo) == 3
            && viewApi.classFromType(viewApi.parameter(methodInfo, 0)) == deviceType) {
            BindMethod(methodInfo, keyboard.applyState);
            break;
        }
    }
    std::int32_t (*valueSize)(void*, std::uint32_t*) = nullptr;
    std::uint32_t alignBytes = 0;
    std::uint32_t (*stateSize)(void*, const void*) = nullptr;
    std::uint32_t (*stateFormat)(const void*) = nullptr;
    UnityKeyboardEvent sampleObj{};
    // Keyboard and text focus synchronization are optional.
    BindMethod(keyboard.keyboardClass, "get_current", 0, keyboard.currentKeyboard);
    BindMethod(entryItem, "EnableDevice", 1, keyboard.enableDevice);
    keyboard.inputCustomEventClass = FindClass("Core.Engine.Inputs.Events", "InputCustomEvent");
    if (keyboard.inputCustomEventClass) {
        keyboard.textInputFocusField = api.classGetFieldFromName(keyboard.inputCustomEventClass, "s_isFocusedOnTextInput");
        BindMethod(keyboard.inputCustomEventClass, "get_isFocusedOnTextInput", 0, keyboard.textFocusActive);
    }
    return keyboard.busField && keyboard.userField && keyboard.applyState && keyboard.registerLayout
        && Resolve(gameModule, "il2cpp_class_value_size", valueSize)
        && valueSize(stateObj, &alignBytes) == static_cast<std::int32_t>(sampleObj.stateObj.size())
        && BindMethod(lowLevelType("StateEvent"), "get_stateSizeInBytes", 0, stateSize)
        && stateSize(&sampleObj, nullptr) == sampleObj.stateObj.size()
        && BindMethod(stateObj, "get_Format", 0, stateFormat) && stateFormat(nullptr) == sampleObj.header.format
        && BindMethod(keyboard.readerClass, "get_actions", 0, keyboard.actions)
        && BindMethod(keyboard.readerClass, "set_neverAutoSwitchControlSchemes", 1, keyboard.autoSwitch)
        && BindMethod(keyboard.readerClass, "get_user", 0, keyboard.user)
        && BindMethod(inputType("InputActionAsset"), "get_devices", 0, keyboard.previousDevices)
        && BindMethod(user, "get_valid", 0, keyboard.userValid)
        && BindMethod(user, "PerformPairingWithDevice", 3, keyboard.pairDevice)
        && BindMethod(user, "AssociateActionsWithUser", 1, keyboard.associateActions)
        && BindMethod(entryItem, "AddDevice", 3, keyboard.addDevice)
        && BindMethod(entryItem, "RemoveDevice", 1, keyboard.removeDevice)
        && BindMethod(inputType("InputDevice"), "get_deviceId", 0, keyboard.deviceId)
        && BindMethod(inputType("InputDevice"), "get_enabled", 0, keyboard.activeDevice)
        && BindMethod(inputType("InputDevice"), "get_canRunInBackground", 0, keyboard.stayActiveWithoutUnityFocus)
        && BindMethod(keyboard.keyboardClass, "MakeCurrent", 0, keyboard.makeCurrent)
        && BindMethod(keyboard.keyboardClass, "get_Item", 1, keyboard.keyControl)
        && BindMethod(FindClass("UnityEngine.InputSystem.Controls", "ButtonControl"), "get_isPressed", 0, keyboard.keyDown)
        && BindMethod(stateObj, "Set", 2, keyboard.keyState)
        && BindMethod(lowLevelType("InputEvent"), "set_time", 1, keyboard.eventTime)
        && BindMethod(stateType, "get_currentTime", 0, keyboard.inputTime);
}


bool BindMouseApi(HMODULE gameModule) {
    mouseApi.clsPtr = FindClass("UnityEngine.InputSystem", "Mouse");
    void* pointer = FindClass("UnityEngine.InputSystem", "Pointer");
    void* stateObj = FindClass("UnityEngine.InputSystem.LowLevel", "MouseState");
    std::int32_t (*valueSize)(void*, std::uint32_t*) = nullptr;
    std::uint32_t (*stateSize)(void*, const void*) = nullptr;
    std::uint32_t (*stateFormat)(const void*) = nullptr;
    if (!stateObj || !Resolve(gameModule, "il2cpp_class_value_size", valueSize)
        || !BindMethod(FindClass("UnityEngine.InputSystem.LowLevel", "StateEvent"), "get_stateSizeInBytes", 0, stateSize)
        || !BindMethod(stateObj, "get_Format", 0, stateFormat)
        || !BindMethod(mouseApi.clsPtr, "get_current", 0, mouseApi.current)
        || !BindMethod(mouseApi.clsPtr, "set_current", 1, mouseApi.setCurrent)
        || !BindMethod(pointer, "get_current", 0, mouseApi.currentPointer)
        || !BindMethod(pointer, "set_current", 1, mouseApi.setCurrentPointer)) return false;
    std::uint32_t alignBytes = 0;
    const auto byteSize = valueSize(stateObj, &alignBytes);
    constexpr auto fieldsEnd = offsetof(UnityMouseState, clicks) + sizeof(std::uint16_t);
    if (byteSize < static_cast<int>(fieldsEnd) || byteSize > static_cast<int>(sizeof(UnityMouseState))) return false;
    UnityMouseEvent sampleObj{};
    sampleObj.header.byteSize = static_cast<std::uint16_t>(sizeof(UnityStateHeader) + byteSize);
    if (stateSize(&sampleObj, nullptr) != static_cast<std::uint32_t>(byteSize) || stateFormat(nullptr) != sampleObj.header.format) {
        return false;
    }
    mouseApi.eventSize = sampleObj.header.byteSize;
    return true;
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
