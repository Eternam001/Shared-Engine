#include "presentation/view_state.h"
#include "sessions/options_state.h"
#include "sessions/ui_state.h"
#include "world/world_state.h"
#include "test_check.h"

namespace shared_engine {
namespace {

struct Node {
    void* panel;
    Node* parent;
    Node* child;
};
struct Fighter {
    void* header[2];
    Node* root;
    Node* tile;
};

int visual, binding, rootField, tileField, parentField, children, items, sizeField, countField;
int panel, handles, resets;
Node root{}, tile{}, icon{}, other{};
Fighter fighter{};
std::array<void*, 4> keys{};
std::uint8_t result;

void Reset(void* object, const void*) {
    CHECK(object == &fighter);
    ++resets;
    // The tile was already moved out of the template. Reset also severs
    // the icon's only path from the binding before clearing the binding.
    root = tile = icon = {};
    fighter = {};
}

void ReadField(void* obj, void* field, void* out) {
    auto* node = static_cast<Node*>(obj);
    if (field == &parentField) *static_cast<void**>(out) = node->parent;
    else if (field == &children) *static_cast<void**>(out) = node->child ? obj : nullptr;
    else if (field == &items) *static_cast<void**>(out) = &node->child;
    else if (field == &sizeField) *static_cast<int*>(out) = 1;
    else if (field == &countField) *static_cast<int*>(out) = 4;
    else CHECK(false);
}

} // namespace

void CheckFighterReset() {
    mainThread = GetCurrentThreadId();
    worldApiReady = viewApiReady = uiApiReady = optionsStateApiReady = true;
    genericStaticsApiReady = pointerApiReady = entityFactoryApiReady = true;
    worldApi.visualClass = &visual;
    worldApi.arrayLength = [](void*) { return 1u; };
    worldApi.arrayHeaderBytes = [] { return 0u; };
    api.classGetFieldFromName = [](void*, const char* name) -> void* {
        if (std::strcmp(name, "m_uiBinding") == 0) return &binding;
        if (std::strcmp(name, "m_PhysicalParent") == 0) return &parentField;
        return nullptr;
    };
    api.objectGetClass = [](void* p) -> void* { return p == &fighter ? &binding : &visual; };
    api.fieldGetValue = ReadField;
    optionsStateApi.getFieldType = [](const void* f) -> const void* { return f == &binding ? &binding : &visual; };
    optionsStateApi.fieldFlags = [](const void*) { return 0; };
    optionsStateApi.fieldOffset = [](void* f) { return f == &tileField ? offsetof(Fighter, tile) : offsetof(Fighter, root); };
    optionsStateApi.nextField = [](void*, void** iter) -> void* {
        if (!*iter) return *iter = &rootField;
        if (*iter == &rootField) return *iter = &tileField;
        return nullptr;
    };
    viewApi.classFromType = [](const void* type) { return const_cast<void*>(type); };
    viewApi.keepWeak = [](void* obj, bool) { ++handles; return obj; };
    viewApi.target = [](void* handle) { return handle; };
    viewApi.release = [](void*) { --handles; };
    uiApi.visualElementPanel = [](void* p, const void*) { return static_cast<Node*>(p)->panel; };
    genericStaticsApi.isValueType = [](void* type) { return type == &binding; };
    genericStaticsApi.valueSize = [](void*, std::uint32_t*) { return 16; };
    auto& inspector = genericStaticsApi.spriteInspector;
    inspector.veChildrenField = &children;
    inspector.childrenItemsField = &items;
    inspector.childrenSizeField = &sizeField;
    genericStaticsApi.pvVisualElementDicts = {{&keys, nullptr, &countField}};
    pointerApi.readStatic = [](void* field, void* out) { *static_cast<void**>(out) = field; };
    pointerApi.invoke = [](const void*, void*, void** args, void**) -> void* {
        result = 0;
        for (auto& key : keys) {
            if (key && key == args[0]) { key = nullptr; result = 1; }
        }
        return &result;
    };
    entityFactoryApi.unbox = [](void* p) { return p; };
    // Reproduce the old root-only sweep on a split binding.
    keys = {&root, &tile, &icon, &other};
    tile.child = &icon;
    fighter = {{}, &root, &tile};
    Reset(&fighter, nullptr);
    CHECK(PurgeVisualElementSubtreeFromDicts(&root, true) == 1);
    CHECK(keys[1] == &tile && keys[2] == &icon);
    CHECK(PurgeVisualElementSubtreeFromDicts(&root, true) == 0);
    resets = 0;
    for (int pass = 1; pass <= 1000; ++pass) {
        root.panel = tile.panel = icon.panel = &panel;
        tile.child = &icon;
        icon.parent = &tile;
        fighter = {{}, &root, &tile};
        keys = {&root, &tile, &icon, &other};
        HandleTimelineFighterReset(&fighter, reinterpret_cast<const void*>(&Reset), nullptr);
        CHECK(resets == pass && handles == 0);
        CHECK(!keys[0] && !keys[1] && !keys[2] && keys[3] == &other);
    }
}

} // namespace shared_engine
