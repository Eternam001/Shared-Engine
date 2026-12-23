#include "sessions/detached_ui.h"
#include "sessions/options_state.h"
#include "presentation/view_state.h"
#include "world/world_state.h"
#include "test_check.h"

#include <array>
#include <cstring>
#include <cwchar>
#include <deque>

namespace shared_engine {
namespace {

// Small IL2CPP fixture. A class exposes only the fields of the object under
// test, so missing metadata and changed declared types can be exercised too.
struct Object;
struct Member { const char* name; Object* type; Object* value; };
struct Object {
    std::array<Object*, 4> slots{};
    const char* name;
    std::vector<Member> fields;
    const wchar_t* text = L"";
    unsigned number = 0;
    bool attached = false;
    explicit Object(const char* type) : name(type) {}
    void Set(const char* key, Object* value, Object* declared = nullptr) {
        fields.push_back({key, declared ? declared : value, value});
    }
};
Object integer("Int32"), idType("UInt32"), visual("VisualElement"), base("MapView");
std::deque<Object> pool;

Object* Make(const char* name) {
    return &pool.emplace_back(name);
}

Object* Sequence(const char* arrayName, std::initializer_list<Object*> values) {
    auto* a = Make(arrayName);
    auto* list = Make("List`1");
    std::copy(values.begin(), values.end(), a->slots.begin());
    list->number = static_cast<unsigned>(values.size());
    list->Set("_size", nullptr, &integer);
    list->Set("_items", a);
    return list;
}

Object* Node(const char* type, unsigned id, Object* parent = nullptr, const wchar_t* name = L"") {
    auto* n = Make(type);
    n->Set("controlid", nullptr, &idType);
    n->number = id;
    n->Set("m_PhysicalParent", parent, &visual);
    n->Set("m_LogicalParent", parent, &visual);
    auto* text = Make("String");
    text->text = name;
    n->Set("m_Name", text);
    return n;
}

Object* Delegate(const char* name, Object* target) {
    auto* cb = Make(name);
    cb->Set("m_target", target);
    return cb;
}

struct Entry { int hash = -1; Object* key{}; Object* value{}; };
struct Table {
    std::array<Entry, 96> slots{};
    int count = 0;
    void Add(Object* key, Object* value = nullptr) {
        slots[count++] = {1, key, value};
    }
};
int entries, sizeField;
unsigned char removed;

VisualElementDictInfo Layout(Table& table) {
    return {&table, &entries, &sizeField, sizeof(Entry), offsetof(Entry, hash), offsetof(Entry, key), &entries};
}

void Bind() {
    mainThread = GetCurrentThreadId();
    genericStaticsApiReady = uiApiReady = pointerApiReady = viewApiReady = true;
    worldApiReady = entityFactoryApiReady = optionsStateApiReady = true;
    api.objectGetClass = [](void* o) { return o; };
    api.classGetName = [](void* o) { return static_cast<Object*>(o)->name; };
    api.classGetFieldFromName = [](void* o, const char* name) -> void* {
        for (auto& f : static_cast<Object*>(o)->fields)
            if (std::strcmp(f.name, name) == 0) return &f;
        return nullptr;
    };
    api.fieldGetValue = [](void* o, void* field, void* out) {
        if (field == &entries) *static_cast<void**>(out) = static_cast<Table*>(o)->slots.data();
        else if (field == &sizeField) *static_cast<int*>(out) = static_cast<Table*>(o)->count;
        else {
            auto* f = static_cast<Member*>(field);
            if (f->type == &integer || f->type == &idType)
                std::memcpy(out, &static_cast<Object*>(o)->number, sizeof(unsigned));
            else *static_cast<void**>(out) = f->value;
        }
    };
    api.stringLength = [](void* o) { return static_cast<int>(std::wcslen(static_cast<Object*>(o)->text)); };
    api.stringChars = [](void* o) { return static_cast<Object*>(o)->text; };
    optionsStateApi.nextField = [](void* o, void** iter) -> void* {
        auto& fields = static_cast<Object*>(o)->fields;
        auto* next = *iter ? static_cast<Member*>(*iter) + 1 : fields.data();
        if (fields.empty() || next == fields.data() + fields.size()) return nullptr;
        return *iter = next;
    };
    optionsStateApi.getFieldType = [](const void* f) -> const void* { return static_cast<const Member*>(f)->type; };
    optionsStateApi.fieldFlags = [](const void*) { return 0; };
    viewApi.classFromType = [](const void* type) { return const_cast<void*>(type); };
    genericStaticsApi.isValueType = [](void* t) { return t == &integer || t == &idType; };
    uiApi.visualElementPanel = [](void* p, const void*) -> void* { return static_cast<Object*>(p)->attached ? p : nullptr; };
    worldApi.arrayLength = [](void*) { return 96u; };
    worldApi.arrayHeaderBytes = [] { return 0u; };
    pointerApi.readStatic = [](void* f, void* out) { *static_cast<void**>(out) = f; };
    pointerApi.invoke = [](const void*, void* o, void** args, void**) -> void* {
        removed = 0;
        for (auto& e : static_cast<Table*>(o)->slots)
            if (e.hash >= 0 && e.key == args[0]) { e = {}; removed = 1; }
        return &removed;
    };
    entityFactoryApi.unbox = [](void* value) { return value; };
}

} // namespace

void CheckDetachedUi() {
    Bind();
    Table enter, leave, tracker, events;
    auto* root = Node("TemplateContainer", 1);
    auto* row = Node("DofusVisualElement", 2, root, L"ctr_objective");
    auto* icon = Node("DofusIcon", 3, row, L"icon_loc");
    auto* label = Node("DofusLabel", 4, row, L"lbl_objective");
    row->Set("m_Children", Sequence("VisualElement[]", {icon, label}));
    root->Set("m_Children", Sequence("VisualElement[]", {row}));
    auto* tile = Node("Tile", 5);
    auto* target = Make("LootClosure");
    target->Set("<>4__this", Make("UIFightResultSimple"));
    target->Set("itemWrapper", Make("Item"));
    auto* tooltip = Make("TooltipManipulator");
    tooltip->Set("m_Target", tile);
    tooltip->Set("m_tooltipBuilder", Delegate("BuildTooltipDelegate", target));
    auto* menu = Make("DofusContextualMenuManipulator");
    auto* closure = Make("MenuClosure");
    closure->Set("itemTile", tile);
    menu->Set("m_Target", tile);
    menu->Set("m_menuBuilder", Delegate("Action`1", closure));
    auto* loot = Sequence("Manipulator[]", {tooltip, menu});

    auto* challenge = Node("ChallengeIcon", 6);
    auto* data = Make("Challenge");
    challenge->Set("<data>k__BackingField", data);
    auto* params = Make("ChallengeTooltipInformation");
    params->Set("challengeWrapper", data);
    auto* builder = Make("ChallengeClosure");
    builder->Set("makerParams", params);
    builder->Set("<>4__this", challenge);
    auto* hint = Make("TooltipManipulator");
    hint->Set("m_Target", challenge);
    hint->Set("m_tooltipBuilder", Delegate("BuildTooltipDelegate", builder));
    auto* tools = Sequence("Manipulator[]", {hint});

    auto* marker = Node("VisualElement", 7);
    marker->Set("m_Children", Sequence("VisualElement[]", {}));
    auto* handler = Make("Listener");
    handler->Set("element", marker);
    auto* capture = Make("MarkerClosure");
    capture->Set("owner", Make("CartographyBannerView"), &base);
    handler->Set("callback", Delegate("Action`1", capture));
    auto* callbacks = Sequence("EventCallback`1[]", {Delegate("EventCallback`1", handler)});

    auto* slot = Node("Slot", 8, nullptr, L"slot_-1");
    auto* pooled = Node("Tile", 9, slot);
    auto* unrelated = Node("VisualElement", 10);
    auto* plain = Node("DofusIcon", 11, nullptr, L"icon_loc");
    auto seed = [&] {
        enter = leave = tracker = events = {};
        for (auto* key : {icon, tile, slot, pooled, plain}) enter.Add(key);
        leave = enter;
        tracker.Add(tile, loot);
        tracker.Add(challenge, tools);
        tracker.Add(pooled, loot);
        events.Add(marker, callbacks);
        events.Add(unrelated, callbacks);
    };
    genericStaticsApi.dofusCursorMaps = {Layout(enter), Layout(leave)};
    genericStaticsApi.dofusCursorMapCount = 2;
    detachedUi.bannerBase = &base;
    detachedUi.tables = {{Layout(enter), 0, true}, {Layout(tracker), offsetof(Entry, value), false},
        {Layout(tracker), offsetof(Entry, value), false}, {Layout(events), offsetof(Entry, value), false}};
    seed();
    SweepDetachedUi(1);
    CHECK(detachedUi.previous.size() == 4);
    SweepDetachedUi(60'000);
    CHECK(detachedUiTotals.passes == 1 && tracker.slots[0].key == tile);

    // Reattachment, a changed owner, a rebound challenge and a different
    // banner type must each cancel the previous observation.
    root->attached = true;
    target->fields.front().value = Make("StorageUI");
    params->fields.front().value = Make("OtherChallenge");
    capture->fields.front().value = Make("WorldMapView");
    SweepDetachedUi(60'001);
    CHECK(detachedUi.previous.empty() && enter.slots[0].key == icon);
    CHECK(tracker.slots[0].key && tracker.slots[1].key && events.slots[0].key);
    root->attached = false;
    target->fields.front().value = Make("UIFightResultSimple");
    params->fields.front().value = data;
    capture->fields.front().value = Make("CartographyBannerView");

    for (unsigned pass = 1; pass <= 1000; ++pass) {
        seed();
        SweepDetachedUi(detachedUi.nextPass);
        CHECK(detachedUi.previous.size() == 4);
        SweepDetachedUi(detachedUi.nextPass);
        // Four removals exhaust the frame budget before the unrelated event.
        CHECK(detachedUi.table == 3 && detachedUi.slot == 1);
        SweepDetachedUi(detachedUi.nextPass + 1);
        CHECK(detachedUi.previous.empty());
        for (const Table* table : {&enter, &leave}) {
            CHECK(!table->slots[0].key && !table->slots[1].key);
            CHECK(table->slots[2].key == slot && table->slots[3].key == pooled && table->slots[4].key == plain);
        }
        CHECK(!tracker.slots[0].key && !tracker.slots[1].key && tracker.slots[2].key == pooled);
        CHECK(!events.slots[0].key && events.slots[1].key == unrelated);
        CHECK(detachedUiTotals.loot == pass && detachedUiTotals.objectives == pass);
        CHECK(detachedUiTotals.markers == pass && detachedUiTotals.challenges == pass);
    }
    CHECK(uiCleanupTotals.cursorKeys == 4000 && !detachedUiTotals.errors);
    // Tombstones consume the per-frame budget without becoming candidates.
    seed();
    enter.slots[0].hash = -1;
    enter.count = 96;
    const auto now = detachedUi.nextPass;
    SweepDetachedUi(now);
    CHECK(detachedUi.slot == 64 && detachedUi.previous.empty());
    SweepDetachedUi(now + 1);
    CHECK(detachedUi.previous.size() == 3 && !detachedUi.previous.count(icon->number));
}

} // namespace shared_engine
