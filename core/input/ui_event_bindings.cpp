#include "presentation/view_state.h"
#include <cstring>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

namespace {

UnityEvent FindUiEvent(const char* nameStr) {
    void* clsPtr = FindClass("UnityEngine.UIElements", nameStr);
    if (!clsPtr) {
        return {};
    }
    const void* released = viewApi.method(clsPtr, "Dispose", 0);
    for (void* type = clsPtr; type; type = api.classGetParent(type)) {
        void* iterCursor = nullptr;
        while (const void* methodInfo = viewApi.methods(type, &iterCursor)) {
            if (std::strcmp(viewApi.methodName(methodInfo), "GetPooled") == 0 && viewApi.paramCount(methodInfo) == 1) {
                void* paramVal = viewApi.classFromType(viewApi.parameter(methodInfo, 0));
                if (paramVal && std::strcmp(api.classGetName(paramVal), "IPointerEvent") == 0) {
                    return {methodInfo, released};
                }
            }
        }
    }
    return {};
}


UnityEvent FindUiKeyEvent(const char* nameStr) {
    void* clsPtr = FindClass("UnityEngine.UIElements", nameStr);
    if (!clsPtr) return {};
    const void* released = viewApi.method(clsPtr, "Dispose", 0);
    for (void* type = clsPtr; type; type = api.classGetParent(type)) {
        void* iterCursor = nullptr;
        while (const void* methodInfo = viewApi.methods(type, &iterCursor)) {
            if (std::strcmp(viewApi.methodName(methodInfo), "GetPooled") == 0 && viewApi.paramCount(methodInfo) == 3) {
                return {methodInfo, released};
            }
        }
    }
    return {};
}

} // namespace

bool BindPointerApi(HMODULE gameModule) {
    if (!Resolve(gameModule, "il2cpp_class_get_nested_types", pointerApi.nestedTypes)
        || !Resolve(gameModule, "il2cpp_object_new", pointerApi.allocObject)
        || !Resolve(gameModule, "il2cpp_runtime_invoke", pointerApi.invoke)
        || !Resolve(gameModule, "il2cpp_runtime_class_init", pointerApi.initClass)
        || !Resolve(gameModule, "il2cpp_field_static_get_value", pointerApi.readStatic)) {
        return false;
    }
    auto uiClass = [](const char* nameStr) { return FindClass("UnityEngine.UIElements", nameStr); };
    void* panelObj = uiClass("BaseRuntimePanel");
    void* focusCtrl = uiClass("FocusController");
    void* eventBase = uiClass("EventBase");
    void* device = uiClass("PointerDeviceState");
    void* pointerType = uiClass("PointerType");
    void* ptrId = uiClass("PointerId");
    void* dataBuf = NestedType(uiClass("PanelEventHandler"), "PointerEvent");
    if (!pointerType || !ptrId || !dataBuf) {
        return false;
    }
    pointerApi.dataClass = dataBuf;
    pointerApi.mouseTypeClass = pointerType;
    pointerApi.pointerIdClass = ptrId;
    pointerApi.textElementClass = uiClass("TextElement");
    // UI Toolkit buttons and labels also derive from TextElement. Check isReadOnly.
    BindMethod(pointerApi.textElementClass, "get_isReadOnly", 0, pointerApi.isTextReadOnly);
    pointerApi.dataCtor = viewApi.method(dataBuf, ".ctor", 0);
    pointerApi.mouseTypeField = api.classGetFieldFromName(pointerType, "mouse");
    pointerApi.pointerCountField = api.classGetFieldFromName(ptrId, "maxPointers");
    pointerApi.events = {FindUiEvent("PointerDownEvent"), FindUiEvent("PointerUpEvent"),
                              FindUiEvent("PointerMoveEvent"), FindUiEvent("PointerCancelEvent")};
    pointerApi.keyDownEvent = FindUiKeyEvent("KeyDownEvent");
    pointerApi.keyUpEvent = FindUiKeyEvent("KeyUpEvent");
    if (void* wheel = uiClass("WheelEvent")) {
        pointerApi.releaseWheelEvent = viewApi.method(wheel, "Dispose", 0);
        void* iterCursor = nullptr;
        while (const void* methodInfo = viewApi.methods(wheel, &iterCursor)) {
            if (std::strcmp(viewApi.methodName(methodInfo), "GetPooled") != 0 || viewApi.paramCount(methodInfo) != 2) continue;
            void* pointerEvtType = viewApi.classFromType(viewApi.parameter(methodInfo, 1));
            if (pointerEvtType && std::strcmp(api.classGetName(pointerEvtType), "IPointerEvent") == 0) {
                BindMethod(methodInfo, pointerApi.createWheelEvent);
                break;
            }
        }
    }
    for (const auto& evt : pointerApi.events) {
        if (!evt.created || !evt.released) {
            return false;
        }
    }
    // BaseVisualElementPanel.get_focusController is abstract. Resolve it on the concrete panel.
    BindMethod(panelObj, "get_focusController", 0, pointerApi.focusController);
    BindMethod(focusCtrl, "GetLeafFocusedElement", 0, pointerApi.leafFocusedElement);
    BindMethod(eventBase, "set_target", 1, pointerApi.eventTarget);
    BindMethod(eventBase, "get_isPropagationStopped", 0, pointerApi.isPropagationStopped);
    return pointerApi.dataCtor && pointerApi.mouseTypeField && pointerApi.pointerCountField
        && pointerApi.createWheelEvent && pointerApi.releaseWheelEvent
        && BindMethod(viewApi.panelClass, "get_panel", 0, pointerApi.panelObj)
        && BindMethod(uiClass("PanelRaycaster"), "get_panel", 0, pointerApi.nativeRaycastPanel)
        && BindMethod(panelObj, "ScreenToPanel", 1, pointerApi.screenToPanel)
        && BindMethod(panelObj, "PointerLeavesPanel", 1, pointerApi.leavePanel)
        && BindMethod(panelObj, "SendEvent", 2, pointerApi.sendEvent)
        && BindMethod(device, "GetPanel", 2, pointerApi.panelFromPointer)
        && BindMethod(device, "PressButton", 2, pointerApi.pressButton)
        && BindMethod(device, "ReleaseButton", 2, pointerApi.releaseButton)
        && BindMethod(device, "ReleaseAllButtons", 1, pointerApi.releaseAllButtons)
        && BindMethod(dataBuf, "set_pointerType", 1, pointerApi.type)
        && BindMethod(dataBuf, "set_pointerId", 1, pointerApi.identVal)
        && BindMethod(dataBuf, "set_isPrimary", 1, pointerApi.primaryMouseId)
        && BindMethod(dataBuf, "set_button", 1, pointerApi.mouseBtn)
        && BindMethod(dataBuf, "set_pressedButtons", 1, pointerApi.buttons)
        && BindMethod(dataBuf, "set_clickCount", 1, pointerApi.clicks)
        && BindMethod(dataBuf, "set_modifiers", 1, pointerApi.modifiers)
        && BindMethod(dataBuf, "set_position", 1, pointerApi.position)
        && BindMethod(dataBuf, "set_localPosition", 1, pointerApi.localPosition)
        && BindMethod(dataBuf, "set_deltaPosition", 1, pointerApi.moveEvent);
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
