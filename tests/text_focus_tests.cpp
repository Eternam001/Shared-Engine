#include "presentation/view_state.h"
#include "sessions/ui_state.h"
#include "world/map_state.h"
#include "test_check.h"
#include "input_desktop.h"

namespace {
struct Type { Type* parent; };
struct Widget { Type* type; bool readOnly; };
bool focused = false;
int queries = 0;
int panel, keyDown, keyUp, releaseEvent, event;
bool inContext = false;
Widget* current = nullptr;
Widget* next = nullptr;
int created = 0, delivered = 0, released = 0;

void VerifyTextAndShortcuts() {
    using namespace shared_engine;
    auto& view = views[1];
    view.window = reinterpret_cast<HWND>(&view);
    view.hasFrame = true;
    auto send = [&](UINT msg, WPARAM key, LPARAM flags = 0) {
        RecordUiKeyEvent(1, view.window, msg, key, flags);
    };
    send(WM_CHAR, 'x');
    desktop.foreground = view.window;
    send(WM_KEYDOWN, 'A');
    send(WM_CHAR, '\r');
    send(WM_CHAR, 0x7f);
    CHECK(view.uiKeyEventCount == 0);
    send(WM_CHAR, L'é');
    send(WM_KEYUP, 'A');
    desktop.keys[VK_CONTROL] = -1;
    send(WM_KEYDOWN, 'C');
    send(WM_CHAR, 'c');
    desktop.keys[VK_MENU] = -1;
    send(WM_SYSKEYDOWN, 'E');
    send(WM_CHAR, L'€');
    const auto& input = view.uiKeyEvents;
    CHECK(view.uiKeyEventCount == 4);
    CHECK(input[0].character == L'é' && input[0].pressed && !input[0].keyCode);
    CHECK(!input[1].pressed && input[1].keyCode == 'a');
    CHECK(input[2].keyCode == 'c' && input[2].pressed && input[2].modifiers == 2);
    CHECK(input[3].character == L'€' && input[3].modifiers == 0);

    desktop.keys[VK_MENU] = 0;
    desktop.keys[VK_SHIFT] = -1;
    view.uiKeyEventCount = 0;
    for (const auto& key : std::array<std::pair<WPARAM, int>, 11>{{
             {VK_BACK, 8}, {VK_DELETE, 127}, {VK_UP, 273}, {VK_DOWN, 274}, {VK_RIGHT, 275},
             {VK_LEFT, 276}, {VK_INSERT, 277}, {VK_HOME, 278}, {VK_END, 279}, {VK_PRIOR, 280}, {VK_NEXT, 281}}}) {
        send(WM_KEYDOWN, key.first);
        send(WM_KEYUP, key.first);
        CHECK(view.uiKeyEventCount == 2 && input[0].pressed && !input[1].pressed);
        for (size_t i : {0u, 1u}) CHECK(input[i].keyCode == key.second && input[i].modifiers == 67);
        view.uiKeyEventCount = 0;
    }
    desktop.keys = {};
    send(WM_KEYDOWN, VK_RETURN);
    send(WM_KEYDOWN, VK_RETURN, 1L << 24);
    send(WM_KEYDOWN, VK_TAB);
    send(WM_KEYDOWN, VK_ESCAPE);
    send(WM_KEYDOWN, VK_SPACE);
    send(WM_KEYUP, '9');
    send(WM_KEYUP, VK_F1);
    CHECK(view.uiKeyEventCount == 5 && input[0].keyCode == 13 && input[1].keyCode == 271);
    CHECK(input[2].keyCode == 9 && input[3].keyCode == 27 && input[4].keyCode == '9');
    view.uiKeyEventCount = 0;
    for (size_t i = 0; i <= input.size(); ++i) send(WM_CHAR, 0x400 + i);
    CHECK(view.uiKeyEventCount == input.size());
    CHECK(input.front().character == 0x401 && input.back().character == 0x400 + input.size());
    view = {};
    desktop = {};
}

void VerifyFocusChangeDuringDispatch(Widget& editor, Widget& button) {
    using namespace shared_engine;
    auto& view = views[1];
    view.window = reinterpret_cast<HWND>(&view);
    view.hasFrame = true;
    focused = true;
    current = &editor;
    next = &button;
    pointerApiReady = true;
    pointerApi.focusController = [](void* owner, const void*) -> void* {
        CHECK(owner == &panel);
        return owner;
    };
    pointerApi.leafFocusedElement = [](void*, const void*) -> void* { return current; };
    pointerApi.keyDownEvent = {&keyDown, &releaseEvent};
    pointerApi.keyUpEvent = {&keyUp, &releaseEvent};
    pointerApi.invoke = [](const void* method, void* receiver, void** args, void** exception) -> void* {
        CHECK(inContext);
        if (method == &releaseEvent) {
            CHECK(receiver == &event && args == nullptr);
            ++released;
            return nullptr;
        }
        ++created;
        CHECK(method == (created == 3 ? &keyUp : &keyDown));
        CHECK(*static_cast<int*>(args[1]) == 9);
        if (created == 1) {
            *exception = &event;
            return nullptr;
        }
        return &event;
    };
    pointerApi.eventTarget = [](void* item, void* target, const void*) {
        CHECK(item == &event && target == current);
    };
    pointerApi.sendEvent = [](void* owner, void* item, int mode, const void*) {
        CHECK(inContext && owner == &panel && item == &event && mode == 1);
        ++delivered;
        current = next;
    };

    UpdateUiKeyboardInput(1);
    CHECK(view.textFieldActive && !inContext);
    // A failed factory call must not discard the next Tab or its release on the new target.
    view.uiKeyEvents[0] = {true, 0, 9, 0};
    view.uiKeyEvents[1] = {true, 0, 9, 0};
    view.uiKeyEvents[2] = {false, 0, 9, 0};
    view.uiKeyEventCount = 3;
    UpdateUiKeyboardInput(1);
    CHECK(!view.textFieldActive && !inContext && view.uiKeyEventCount == 0);
    CHECK(created == 3 && delivered == 2 && released == 2);
}
}

namespace shared_engine {
bool SessionMapFocus(int slot) { CHECK(slot == 1); return focused; }
void* CurrentSecondaryPanel(int slot) { CHECK(slot == 1 && current); return &panel; }
void Log(const char*) { CHECK(false); }
PreviousVisualContext EnterVisualContext(int slot, SwitchOrigin origin) {
    CHECK(slot == 1 && origin == SwitchOrigin::UiPointer && !inContext);
    inContext = true;
    return {};
}
void LeaveVisualContext(const PreviousVisualContext&) { CHECK(inContext); inContext = false; }
}

int main() {
    using namespace shared_engine;
    VerifyTextAndShortcuts();
    Type generic{}, text{&generic}, richText{&text}, derived{&richText}, button{&text};
    Widget editor{&derived, false}, label{&text, true}, action{&button, true}, canvas{&generic, false};
    CHECK(!IsUiTextElement(&editor));
    api.objectGetClass = [](void* item) -> void* { return static_cast<Widget*>(item)->type; };
    api.classGetParent = [](void* type) -> void* { return static_cast<Type*>(type)->parent; };
    pointerApi.textElementClass = &text;
    pointerApi.isTextReadOnly = [](void* item, const void*) {
        ++queries;
        return static_cast<Widget*>(item)->readOnly;
    };
    CHECK(!IsUiTextElement(nullptr) && !IsUiTextElement(&canvas) && queries == 0);
    CHECK(IsUiTextElement(&editor) && !IsUiTextElement(&label) && !IsUiTextElement(&action));
    CHECK(queries == 3);
    editor.readOnly = true;
    CHECK(!IsUiTextElement(&editor));

    // Losing focus and closing the window must both clear stale edit state.
    // No OS keyboard events or input devices are used in this test.
    auto& view = views[1];
    view.textFieldActive = true;
    UpdateUiKeyboardInput(1);
    CHECK(!view.textFieldActive);
    focused = true;
    view.textFieldActive = true;
    view.uiKeyEventCount = 1;
    UpdateUiKeyboardInput(0);
    UpdateUiKeyboardInput(MAX_SESSIONS);
    CHECK(view.textFieldActive && view.uiKeyEventCount == 1);
    UpdateUiKeyboardInput(1);
    CHECK(!view.textFieldActive && view.uiKeyEventCount == 0);
    editor.readOnly = false;
    VerifyFocusChangeDuringDispatch(editor, action);
}
