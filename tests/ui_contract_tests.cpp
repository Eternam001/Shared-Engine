#include "ui_fixtures/ui_metadata.h"
#include "sessions/session_state.h"
#include "sessions/ui_state.h"
#include <set>
#include <string>

namespace shared_engine {
namespace fixture {
std::string_view missingClass, missingMethod;
int mouseSize = 32, keyboardSize = 16;
bool invalidFormat = false, wrongWheel = false;
size_t parentOffset = 48;
std::set<std::string> classes;

std::string_view Type(void* item) { return static_cast<const char*>(item); }
void UnexpectedCall() { CHECK(false); }

const void* Method(void* type, const char* method, int count) {
    std::string_view name(method);
    if (missingMethod == name) return nullptr;
    if (name == "get_stateSizeInBytes") {
        CHECK(Type(type) == "StateEvent" && count == 0);
        static auto size = +[](void* item, const void*) -> std::uint32_t {
            return static_cast<UnityStateHeader*>(item)->byteSize - static_cast<std::uint32_t>(sizeof(UnityStateHeader));
        };
        return &size;
    }
    if (name == "get_Format") {
        CHECK(count == 0);
        static auto keys = +[](const void*) { return invalidFormat ? 0u : 0x4b455953u; };
        static auto mouse = +[](const void*) { return invalidFormat ? 0u : 0x4d4f5553u; };
        return Type(type) == "KeyboardState" ? &keys : &mouse;
    }
    if (name == "RenderPanel") CHECK(Type(type) == "UIElementsRuntimeUtility" && count == 2);
    if (name == "get_focusController") CHECK(Type(type) == "BaseRuntimePanel" && !count);
    if (name == "SetParent") CHECK(Type(type) == "Transform" && count == 2);
    static auto unused = &UnexpectedCall;
    return &unused;
}

struct Overload {
    void (*entry)();
    const char* name;
    std::uint32_t count;
    const char* parameter;
};

const void* Next(void* item, void** cursor) {
    static const Overload pointer{UnexpectedCall, "GetPooled", 1, "IPointerEvent"};
    static const Overload keyboard{UnexpectedCall, "GetPooled", 3, nullptr};
    static const Overload wheel{UnexpectedCall, "GetPooled", 2, "IPointerEvent"};
    static const Overload incompatible{UnexpectedCall, "GetPooled", 2, "Event"};
    static const Overload layout{UnexpectedCall, "RegisterLayout", 3, "String"};
    static const Overload change{UnexpectedCall, "Change", 3, "InputDevice"};
    if (*cursor) return nullptr;
    *cursor = item;
    auto type = Type(item);
    if (type == "InputSystem") return &layout;
    if (type == "InputState") return &change;
    if (type == "WheelEvent") return wrongWheel ? &incompatible : &wheel;
    if (type == "KeyDownEvent" || type == "KeyUpEvent") return &keyboard;
    if (type.find("Pointer") == 0) return &pointer;
    return nullptr;
}

const char* Name(const void* m) { return static_cast<const Overload*>(m)->name; }
std::uint32_t Count(const void* m) { return static_cast<const Overload*>(m)->count; }
const void* Parameter(const void* m, std::uint32_t index) {
    CHECK(index == (Count(m) == 2 ? 1u : 0u));
    return FindClass("", static_cast<const Overload*>(m)->parameter);
}

std::int32_t Size(void* type, std::uint32_t* alignment) {
    *alignment = 4;
    CHECK(Type(type) == "KeyboardState" || Type(type) == "MouseState");
    return Type(type) == "MouseState" ? mouseSize : keyboardSize;
}

size_t Offset(void* field) {
    CHECK(Type(field) == "m_Parent");
    return parentOffset;
}

void CheckRendering() {
    missingClass = "AsyncGPUReadback";
    missingMethod = "get_clearDepthStencil";
    CHECK(BindViewApi(nullptr));
    CHECK(!viewApi.request && !viewApi.clearDepth && !viewApi.resolveIcall);
    CHECK(viewApi.cameraTexture && viewApi.panelTexture && viewApi.renderPanel);
    missingClass = {};
    missingMethod = "RenderPanel";
    viewApi = {};
    CHECK(!BindViewApi(nullptr));
    missingMethod = {};
    viewApi = {};
    CHECK(BindViewApi(nullptr) && viewApi.clearDepth);

    bootstrapApi.canvasClass = FindClass("", "Canvas");
    bootstrapApi.objectClass = FindClass("", "GameObject");
    parentOffset = 40;
    CHECK(!BindViewInstancesApi(nullptr));
    parentOffset = 48;
    CHECK(BindViewInstancesApi(nullptr));
    CHECK(BindViewCompositionApi(nullptr));
}

void CheckEventFactories() {
    wrongWheel = true;
    CHECK(!BindPointerApi(nullptr));
    wrongWheel = false;
    pointerApi = {};
    missingClass = "PointerCancelEvent";
    CHECK(!BindPointerApi(nullptr));
    missingClass = {};
    missingMethod = "get_isReadOnly";
    pointerApi = {};
    CHECK(BindPointerApi(nullptr) && !pointerApi.isTextReadOnly);
    CHECK(pointerApi.createWheelEvent && pointerApi.keyDownEvent.created && pointerApi.keyUpEvent.created);
    missingMethod = {};
}

void CheckDeviceLayouts() {
    for (int length : {29, 30, 32, 33}) {
        mouseApi = {};
        mouseSize = length;
        const bool compatible = length == 30 || length == 32;
        CHECK(BindMouseApi(nullptr) == compatible);
        CHECK(mouseApi.eventSize == (compatible ? 24 + length : 0));
    }
    mouseSize = 32;
    mouseApi = {};
    invalidFormat = true;
    CHECK(!BindMouseApi(nullptr) && !mouseApi.eventSize);
    CHECK(!BindKeyboardApi(nullptr));
    invalidFormat = false;
    keyboardApi = {};
    keyboardSize = 15;
    CHECK(!BindKeyboardApi(nullptr));
    keyboardSize = 16;
    keyboardApi = {};
    missingClass = "InputCustomEvent";
    CHECK(BindKeyboardApi(nullptr) && !keyboardApi.textFocusActive);
    CHECK(keyboardApi.applyState && keyboardApi.registerLayout && keyboardApi.inputTime);
}
} // namespace fixture

void* FindClass(const char*, const char* name) {
    if (fixture::missingClass == name) return nullptr;
    return const_cast<char*>(fixture::classes.emplace(name).first->c_str());
}

void* NestedType(void* parent, const char* name) {
    CHECK(fixture::Type(parent) == "PanelEventHandler");
    return FindClass("", name);
}
} // namespace shared_engine

int main() {
    using namespace shared_engine;
    api.classGetName = [](void* type) { return static_cast<const char*>(type); };
    api.classGetParent = [](void*) -> void* { return nullptr; };
    api.classGetFieldFromName = [](void*, const char* field) { return FindClass("", field); };
    fixture::CheckRendering();
    fixture::CheckEventFactories();
    fixture::CheckDeviceLayouts();
}
