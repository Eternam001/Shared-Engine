#include "sessions/detached_ui.h"
#include "sessions/sequence_cleanup.h"
#include "sessions/options_state.h"
#include "sessions/session_state.h"
#include "world/map_state.h"
#include "presentation/view_state.h"
#include "world/world_state.h"
#include "test_check.h"

#include <client_symbols_generated.h>
#include <array>
#include <cstring>
#include <cwchar>
#include <deque>
#include <string>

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
Object addressType("AddressableEntry"), stringType("String"), locationType("IResourceLocation");
Object* bankArray{};
Object* textArray{};
int resetMethod, setterMethod, releaseMethod, resets, releases;
bool failClear{};
Object serialType("UInt64"), booleanType("Boolean");
int removeAt;
std::deque<Object> pool;

Object* Make(const char* name) {
    return &pool.emplace_back(name);
}

Object* Number(int value) {
    auto* number = Make("Int32");
    number->number = static_cast<unsigned>(value);
    return number;
}

Object* Queue(Object* array, int head, int size) {
    auto* queue = Make("Queue`1");
    queue->Set("_array", array);
    queue->Set("_head", Number(head), &integer);
    queue->Set("_size", Number(size), &integer);
    return queue;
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

struct Entry { int hash = -1; Object* key{}; Object* value{}; int version{}; };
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
            if (f->type == &serialType) *static_cast<std::uint64_t*>(out) = f->value->number;
            else if (f->type == &booleanType) *static_cast<std::uint8_t*>(out) = static_cast<std::uint8_t>(f->value->number);
            else if (f->type == &integer || f->type == &idType)
                std::memcpy(out, &(f->value ? f->value : static_cast<Object*>(o))->number, sizeof(unsigned));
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
    genericStaticsApi.isValueType = [](void* t) { return t == &integer || t == &idType || t == &addressType || t == &booleanType || t == &serialType; };
    genericStaticsApi.valueSize = [](void* t, std::uint32_t*) { return t == &addressType ? 48 : 4; };
    optionsStateApi.fieldOffset = [](void*) { return 2 * sizeof(void*); };
    uiApi.visualElementPanel = [](void* p, const void*) -> void* { return static_cast<Object*>(p)->attached ? p : nullptr; };
    worldApi.arrayLength = [](void* a) { return a == bankArray || a == textArray ? 4u : 96u; };
    worldApi.arrayHeaderBytes = [] { return 0u; };
    pointerApi.readStatic = [](void* f, void* out) { *static_cast<void**>(out) = f; };
    viewApi.method = [](void*, const char* name, int count) -> const void* {
        if (count == 1 && std::strcmp(name, "RemoveAt") == 0) return &removeAt;
        if (count == 0 && std::strcmp(name, "ReleaseTileSprite") == 0) return &resetMethod;
        if (count == 1 && std::strcmp(name, "set_sprite") == 0) return &setterMethod;
        return nullptr;
    };
    pointerApi.invoke = [](const void* method, void* o, void** args, void** error) -> void* {
        if (method == &removeAt) {
            auto* list = static_cast<Object*>(o);
            auto& slots = list->fields.back().value->slots;
            auto i = static_cast<unsigned>(*static_cast<int*>(args[0]));
            CHECK(i < list->number && list->number <= slots.size());
            while (i + 1 < list->number) { slots[i] = slots[i+1]; ++i; }
            slots[--list->number] = nullptr;
            return nullptr;
        }
        if (method == &resetMethod) {
            ++resets;
            static_cast<Member*>(api.classGetFieldFromName(o, "m_currentAssetAddress"))->value = nullptr;
            return nullptr;
        }
        if (method == &setterMethod) {
            CHECK(!args[0]);
            if (failClear) *error = o;
            else static_cast<Object*>(o)->slots[0] = nullptr;
            return nullptr;
        }
        if (method == &releaseMethod) {
            CHECK(*static_cast<void**>(args[0]));
            ++releases;
            return nullptr;
        }
        removed = 0;
        for (auto& e : static_cast<Table*>(o)->slots)
            if (e.hash >= 0 && e.key == args[0]) { e = {}; removed = 1; }
        return &removed;
    };
    entityFactoryApi.unbox = [](void* value) { return value; };
}

void CheckBankPool() {
    Table enter, leave;
    auto* slot = Node("Slot", 21, nullptr, L"slot_-1");
    auto* tile = Node("Tile", 22, slot, L"slot_itemTile");
    auto* asset = Node("DofusVisualElement", 23, tile, L"tile_asset");
    auto* old = Make("String");
    old->text = L"previous";
    addressType.Set("address", nullptr, &stringType);
    tile->Set("m_asset", asset);
    tile->Set("m_assetUrl", nullptr, &stringType);
    tile->Set("m_currentAssetAddress", old, &addressType);
    tile->Set("m_imgAddress", nullptr, &addressType);
    slot->Set("m_tile", tile);
    slot->Set("<index>k__BackingField", Number(-1), &integer);
    auto* grid = Make("StorageSlotGrid");
    slot->Set("<slotGridParent>k__BackingField", grid);
    auto* storage = Make("BankStorageUI");
    auto* bank = Make("BankBehavior");
    storage->Set("m_storageBehaviour", bank);
    grid->Set("m_storageUI", storage);
    bankArray = Make("Slot[]");
    bankArray->slots[0] = slot;
    auto* queue = Queue(bankArray, 3, 1);
    grid->Set("m_slotPool", queue);
    enter.Add(tile);
    leave = enter;
    genericStaticsApi.dofusCursorMaps = {Layout(enter), Layout(leave)};
    detachedUi = {};
    detachedUi.tables = {{Layout(enter), 0, true}};
    auto pass = [] { SweepDetachedUi(detachedUi.nextPass); };
    pass();
    CHECK(detachedUi.previous.empty()); // Stale entry outside the live range.
    queue->fields.back().value = Number(2);
    pass();
    CHECK(detachedUi.previous.count(22));
    tile->fields.back().value = old;
    pass();
    CHECK(detachedUi.previous.empty() && !resets);
    tile->fields.back().value = nullptr;
    pass();
    asset->attached = true;
    pass();
    asset->attached = false;
    pass();
    storage->fields.back().value = Make("BankPlayerInventoryBehavior");
    pass();
    CHECK(!resets && detachedUi.previous.empty());
    storage->fields.back().value = bank;
    pass();
    pass();
    pass();
    pass();
    CHECK(resets == 1 && detachedUiTotals.bankTiles == 1 && !detachedUiTotals.errors);
    CHECK(enter.slots[0].key == tile && leave.slots[0].key == tile && bankArray->slots[0] == slot);
}

void CheckFloatingPool() {
    Table handles;
    auto* sprite = Make("Sprite");
    auto* path = Make("String");
    path->text = L"Assets/BuiltAssets/Items/1x/fixture.png";
    auto* location = Make("Location");
    location->Set("<InternalId>k__BackingField", path);
    auto* operation = Make("Operation");
    operation->Set("m_Version", Number(3), &integer);
    operation->Set("m_referenceCount", Number(860), &integer);
    operation->Set("m_Location", location, &locationType);
    handles.Add(sprite, operation);
    Member table{"handles", &visual, reinterpret_cast<Object*>(&handles)};
    mapApi.addrInstanceField = Make("Addressables");
    mapApi.addrRes2HandleField = &table;
    mapApi.addrRes2HandleEntriesField = &entries;
    mapApi.addrRes2HandleCountField = &sizeField;
    mapApi.addrReleaseHandleMethod = &releaseMethod;
    mapApi.res2HandleEntryStride = sizeof(Entry);
    mapApi.res2HandleHashOffset = offsetof(Entry, hash);
    mapApi.res2HandleKeyOffset = offsetof(Entry, key);
    mapApi.res2HandleValueOffset = mapApi.spriteOperationOffset = offsetof(Entry, value);
    mapApi.res2HandleValueSize = sizeof(Entry) - offsetof(Entry, value);
    mapApi.spriteVersionOffset = offsetof(Entry, version);
    bootstrapApiReady = mapApiReady = true;
    viewApi.target = [](void* handle) { return handle; };
    viewApi.isAlive = [](void* obj, const void*) { return obj != nullptr; };
    worldApi.componentGameObject = [](void* obj, const void*) { return obj; };
    bootstrapApi.isObjectActive = [](void* obj, const void*) { return static_cast<Object*>(obj)->attached; };
    genericStaticsApi.spriteInspector.spriteRendererSprite = [](void* obj, const void*) -> void* {
        return static_cast<Object*>(obj)->slots[0];
    };
    auto* service = Make("Service");
    secondaryExuServices[1] = mapApi.exuTextsClass = service;
    textArray = Make("TextElement[]");
    auto* queue = Queue(textArray, 3, 2);
    service->Set("pool", queue);
    auto* first = Make("SpriteRenderer");
    auto* second = Make("SpriteRenderer");
    first->slots[0] = second->slots[0] = sprite;
    auto* text = Make("TextElement");
    auto* other = Make("TextElement");
    text->Set("m_spriteRenderer", first);
    other->Set("m_spriteRenderer", second);
    textArray->slots[3] = text;
    textArray->slots[0] = other;
    SweepFloatingItems(1); // Stale operation version.
    handles.slots[0].version = 3;
    path->text = L"assets/builtassets/textures/gfx/fixture.png";
    SweepFloatingItems(1001);
    path->text = L"assets/builtassets/items/1x/fixture.png";
    text->attached = true;
    SweepFloatingItems(0, service);
    text->attached = false;
    SweepFloatingItems(0, Make("OtherService"));
    CHECK(!releases && first->slots[0] && second->slots[0]);
    failClear = true;
    SweepFloatingItems(0, service);
    CHECK(!releases && first->slots[0] && detachedUiTotals.textErrors == 1);
    failClear = false;
    SweepFloatingItems(0, service);
    CHECK(releases == 1 && !first->slots[0] && second->slots[0]);
    SweepFloatingItems(2001);
    SweepFloatingItems(3001);
    CHECK(releases == 2 && !second->slots[0]);
    textArray->name = "StyledTextElement[]";
    text->name = "StyledTextElement";
    text->fields.front().name = "m_iconRenderer";
    for (int i = 0; i < 1000; ++i) {
        first->slots[0] = sprite;
        SweepFloatingItems(0, service);
        SweepFloatingItems(0, service);
    }
    CHECK(releases == 1002 && detachedUiTotals.textReleases == 1002);
}

Object* StepFixture(const char* type, bool finished) {
    auto* step = Make(type);
    step->Set(symbols::Sequence_StepCompletedEventField, nullptr, &visual);
    step->Set(symbols::Sequence_StepRunningField, Number(0), &booleanType);
    step->Set(symbols::Sequence_StepFinishedField, Number(finished), &booleanType);
    step->Set(symbols::Sequence_StepWaitingField, Number(!finished), &booleanType);
    return step;
}

Member& MemberOf(Object* obj, const char* name) {
    return *static_cast<Member*>(api.classGetFieldFromName(obj, name));
}

void CheckAbandonedSequences() {
    viewApi.isAlive = [](void* o, const void*) { return static_cast<Object*>(o)->attached; };
    viewApi.target = [](void* h) { return h; };
    if (!symbols::Sequence_ServiceClass[0]) {
        secondaryGphServices[1] = Make("UnsupportedService");
        SweepAbandonedSequences(1);
        SweepAbandonedSequences(60'001);
        CHECK(!sequenceTotals.passes && !sequenceTotals.errors);
        secondaryGphServices[1] = nullptr;
        return;
    }
    static const std::string stepArray = std::string(symbols::Sequence_StepInterface) + "[]";
    static const std::string sequenceArray = std::string(symbols::Sequence_Class) + "[]";
    auto make = [](unsigned id, bool recycled) {
        auto* seq = Make(symbols::Sequence_Class);
        seq->Set(symbols::Sequence_IdField, Number(id), &serialType);
        seq->Set(symbols::Sequence_EndEventField, nullptr, &visual);
        seq->Set(symbols::Sequence_StepStartEventField, nullptr, &visual);
        auto* finish = Delegate(symbols::Sequence_StepEventClass, seq);
        finish->Set("delegates", nullptr, &visual);
        seq->Set(symbols::Sequence_StepFinishEventField, finish);
        seq->Set(symbols::Sequence_RunningField, Number(0), &booleanType);
        seq->Set(symbols::Sequence_FinishedField, Number(0), &booleanType);
        seq->Set(symbols::Sequence_StartBlockedField, Number(!recycled), &booleanType);
        seq->Set(symbols::Sequence_IndexField, Number(recycled ? 0 : -1), &integer);
        seq->Set(symbols::Sequence_PendingField, Number(recycled), &integer);
        auto* first = StepFixture(symbols::Sequence_AnimationStepClass, true);
        auto* actor = Make(recycled ? symbols::Sequence_ActorClass : symbols::Sequence_EntityClass);
        actor->Set(symbols::Sequence_ActorContextField, recycled ? Make(symbols::Sequence_ContextClass) : nullptr, &visual);
        actor->Set(symbols::Sequence_ActorAnimatorField, Make(symbols::Sequence_AnimatorClass));
        first->Set(symbols::Sequence_AnimationActorField, actor);
        first->Set(symbols::Sequence_AnimationContextField, recycled ? Make(symbols::Sequence_ContextClass) : nullptr, &visual);
        if (!recycled) {
            seq->Set(symbols::Sequence_StepsField, Sequence(stepArray.c_str(), {first}));
            seq->Set(symbols::Sequence_CurrentStepField, nullptr, &visual);
        } else {
            auto* next = StepFixture(symbols::Sequence_NextStepClass, false);
            next->Set(symbols::Sequence_NextActorField, actor);
            next->Set(symbols::Sequence_NextContextField, Make(symbols::Sequence_ContextClass));
            auto* last = StepFixture(symbols::Sequence_CallbackStepClass, false);
            auto* closure = Make(symbols::Sequence_ClosureClass);
            closure->Set(symbols::Sequence_ClosureSequenceField, seq);
            closure->Set(symbols::Sequence_ClosureActorField, actor);
            auto* callback = Delegate("Action", closure);
            callback->Set("delegates", nullptr, &visual);
            last->Set(symbols::Sequence_CallbackField, callback);
            seq->Set(symbols::Sequence_StepsField, Sequence(stepArray.c_str(), {first, next, last}));
            seq->Set(symbols::Sequence_CurrentStepField, next);
        }
        return seq;
    };
    auto* dead = make(1, false);
    auto* reused = make(2, true);
    auto* live = make(3, false);
    auto* listening = make(4, true);
    auto first = [](Object* seq) {
        return MemberOf(MemberOf(seq, symbols::Sequence_StepsField).value, "_items").value->slots[0];
    };
    auto actor = [&](Object* seq) { return MemberOf(first(seq), symbols::Sequence_AnimationActorField).value; };
    MemberOf(actor(live), symbols::Sequence_ActorAnimatorField).value->attached = true;
    MemberOf(listening, symbols::Sequence_EndEventField).value = Make("Listener");
    auto* service = Make(symbols::Sequence_ServiceClass);
    auto* work = Sequence(sequenceArray.c_str(), {live, dead, reused, listening});
    auto* scratch = Sequence(sequenceArray.c_str(), {live, dead, reused, listening});
    service->Set(symbols::Sequence_QueueField, work);
    service->Set(symbols::Sequence_SnapshotField, scratch);
    secondaryGphServices[1] = service;
    auto& active = MemberOf(work, "_items").value->slots;
    auto& copy = MemberOf(scratch, "_items").value->slots;
    SweepAbandonedSequences(1);
    SweepAbandonedSequences(60'000);
    CHECK(work->number == 4 && sequenceTotals.passes == 1);

    // Rebinding the actor or restoring the listener cancels an observation.
    MemberOf(actor(reused), symbols::Sequence_ActorContextField).value = MemberOf(first(reused), symbols::Sequence_AnimationContextField).value;
    MemberOf(first(dead), symbols::Sequence_StepCompletedEventField).value = Make("Listener");
    SweepAbandonedSequences(60'001);
    CHECK(work->number == 4);
    MemberOf(actor(reused), symbols::Sequence_ActorContextField).value = nullptr;
    MemberOf(first(dead), symbols::Sequence_StepCompletedEventField).value = nullptr;
    SweepAbandonedSequences(120'001);
    CHECK(work->number == 4);
    ResetSequenceSweep(1);
    SweepAbandonedSequences(180'001);
    CHECK(work->number == 4);
    SweepAbandonedSequences(240'001);
    CHECK(work->number == 2 && active[0] == live && active[1] == listening && !active[2] && !active[3]);
    CHECK(scratch->number == 4 && copy[1] == dead && copy[2] == reused);
    CHECK(sequenceTotals.destroyed == 1 && sequenceTotals.recycled == 1 && sequenceTotals.queued == 2);
    // Two removals consumed the frame budget. Resume the last slot next frame.
    CHECK(sequenceTotals.passes == 4);
    SweepAbandonedSequences(240'002);
    CHECK(sequenceTotals.passes == 5);
    for (unsigned i = 1; i <= 1000; ++i) {
        work->number = 4;
        active = copy;
        const auto now = 240'001ULL + i * 120'002ULL;
        SweepAbandonedSequences(now);
        CHECK(work->number == 4);
        SweepAbandonedSequences(now + 60'000);
        CHECK(work->number == 2 && active[0] == live && active[1] == listening);
        SweepAbandonedSequences(now + 60'001);
    }
    CHECK(sequenceTotals.destroyed == 1001 && sequenceTotals.recycled == 1001 && !sequenceTotals.errors);

    // Keep both entries if either the runtime type or a bound field no longer matches.
    ResetSequenceSweep(1);
    work->number = 4;
    active = copy;
    SweepAbandonedSequences(1);
    first(dead)->name = "UnexpectedStep";
    MemberOf(actor(reused), symbols::Sequence_ActorContextField).name = "UnknownBinding";
    SweepAbandonedSequences(60'001);
    CHECK(work->number == 4 && sequenceTotals.queued == 4);
    CHECK(sequenceTotals.destroyed == 1001 && sequenceTotals.recycled == 1001 && !sequenceTotals.errors);
    ResetSequenceSweep(1);
    secondaryGphServices[1] = nullptr;
    CHECK(!sequenceTotals.queued);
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
    CheckBankPool();
    CheckFloatingPool();
    CheckAbandonedSequences();
}

} // namespace shared_engine
