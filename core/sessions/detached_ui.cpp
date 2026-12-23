#include "detached_ui.h"
#include "options_state.h"
#include "session_state.h"
#include "presentation/view_state.h"
#include "world/map_state.h"
#include "world/world_state.h"
#include <cstring>
#include <cwchar>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE
namespace {

using Kind = DetachedUiKind;

bool Named(void* type, const char* expected) {
    const char* name = type ? api.classGetName(type) : nullptr;
    return name && std::strcmp(name, expected) == 0;
}

bool Is(void* object, const char* expected) {
    return object && Named(api.objectGetClass(object), expected);
}

void* FieldType(void* field) {
    if (!field || (optionsStateApi.fieldFlags(field) & 0x0010)) return nullptr;
    const auto type = optionsStateApi.getFieldType(field);
    return type ? viewApi.classFromType(type) : nullptr;
}

void* Field(void* object, const char* name) {
    return object ? api.classGetFieldFromName(api.objectGetClass(object), name) : nullptr;
}

bool ReadRef(void* object, const char* name, void*& out) {
    void* field = Field(object, name);
    void* type = FieldType(field);
    if (!type || genericStaticsApi.isValueType(type)) return false;
    out = nullptr;
    api.fieldGetValue(object, field, &out);
    return true;
}

void* Ref(void* object, const char* name) {
    void* result = nullptr;
    return ReadRef(object, name, result) ? result : nullptr;
}

// The minimap's generated callback fields are renamed between releases.
// Match a unique declared type and verify the actual target before following it.
void* UniqueMember(void* object, const char* name, void* declaredBase = nullptr) {
    if (!object) return nullptr;
    void* type = api.objectGetClass(object);
    void* iter = nullptr;
    void* found = nullptr;
    while (void* field = optionsStateApi.nextField(type, &iter)) {
        void* declared = FieldType(field);
        if (!Named(declared, name) && (!declaredBase || declared != declaredBase)) continue;
        if (found) return nullptr;
        found = field;
    }
    void* value = nullptr;
    if (found) api.fieldGetValue(object, found, &value);
    return Is(value, name) ? value : nullptr;
}

bool AtParent(void* node, void* expected) {
    void* physical = nullptr;
    void* logical = nullptr;
    return node && !uiApi.visualElementPanel(node, nullptr)
        && ReadRef(node, "m_PhysicalParent", physical) && physical == expected
        && ReadRef(node, "m_LogicalParent", logical) && logical == expected;
}

bool UiName(void* node, const wchar_t* expected) {
    void* value = Ref(node, "m_Name");
    if (!Is(value, "String")) return false;
    const auto n = std::wcslen(expected);
    const auto* text = api.stringChars(value);
    return text && api.stringLength(value) == static_cast<int>(n) && !std::wmemcmp(text, expected, n);
}

// Reject unknown element types before reading slots as managed references.
void** List(void* list, const char* arrayName, int size) {
    if (!Is(list, "List`1")) return nullptr;
    void* field = Field(list, "_size");
    if (!Named(FieldType(field), "Int32")) return nullptr;
    int count = -1;
    api.fieldGetValue(list, field, &count);
    if (count != size) return nullptr;
    void* array = Ref(list, "_items");
    if (!Is(array, arrayName) || worldApi.arrayLength(array) < static_cast<unsigned>(size)) return nullptr;
    return FactoryReferenceSlots(array);
}

bool ReadInt(void* object, const char* name, int& value) {
    void* field = Field(object, name);
    if (!Named(FieldType(field), "Int32")) return false;
    api.fieldGetValue(object, field, &value);
    return true;
}

// Only the live range belongs to the pool. The backing array can wrap and
// may still contain references outside that range.
struct Pool {
    void** slots{};
    int head{}, size{}, capacity{};

    bool Open(void* queue, const char* arrayName) {
        if (!Is(queue, "Queue`1") || !ReadInt(queue, "_size", size) || size <= 0
            || !ReadInt(queue, "_head", head) || head < 0) return false;
        void* array = Ref(queue, "_array");
        if (!Is(array, arrayName)) return false;
        const auto length = worldApi.arrayLength(array);
        if (!length || length > 1024) return false;
        capacity = static_cast<int>(length);
        slots = FactoryReferenceSlots(array);
        return head < capacity && size <= capacity;
    }

    void* At(int index) const { return slots[(head + index) % capacity]; }
};

void SweepTextPool(void* queue, bool headOnly) {
    Pool pool;
    const bool plain = pool.Open(queue, "TextElement[]");
    if (!plain && !pool.Open(queue, "StyledTextElement[]")) return;
    if (pool.size > 64) return;
    auto getSprite = genericStaticsApi.spriteInspector.spriteRendererSprite;
    for (int i = 0; i < (headOnly ? 1 : pool.size); ++i) {
        void* element = pool.At(i);
        if (!Is(element, plain ? "TextElement" : "StyledTextElement") || !viewApi.isAlive(element, nullptr)) continue;
        void* owner = worldApi.componentGameObject(element, nullptr);
        if (!viewApi.isAlive(owner, nullptr) || bootstrapApi.isObjectActive(owner, nullptr)) continue;
        void* renderer = Ref(element, plain ? "m_spriteRenderer" : "m_iconRenderer");
        if (!Is(renderer, "SpriteRenderer") || !viewApi.isAlive(renderer, nullptr)) continue;
        void* sprite = getSprite(renderer, nullptr);
        if (Is(sprite, "Sprite") && viewApi.isAlive(sprite, nullptr)) ReleaseFloatingItem(renderer, sprite);
    }
}

void SweepTextService(void* service, bool headOnly) {
    if (!service || api.objectGetClass(service) != mapApi.exuTextsClass) return;
    void* iter = nullptr;
    while (void* field = optionsStateApi.nextField(mapApi.exuTextsClass, &iter)) {
        if (!Named(FieldType(field), "Queue`1")) continue;
        void* queue = nullptr;
        api.fieldGetValue(service, field, &queue);
        SweepTextPool(queue, headOnly);
    }
}

bool TileAddress(void* tile, const char* key, bool populated) {
    void* field = Field(tile, key);
    void* type = FieldType(field);
    if (!Named(type, "AddressableEntry") || !genericStaticsApi.isValueType(type)
        || !genericStaticsApi.valueSize || !optionsStateApi.fieldOffset) return false;
    void* address = api.classGetFieldFromName(type, "address");
    alignas(8) unsigned char entry[48]{};
    std::uint32_t alignment = 0;
    if (!Named(FieldType(address), "String") || optionsStateApi.fieldOffset(address) != 2 * sizeof(void*)
        || genericStaticsApi.valueSize(type, &alignment) != sizeof(entry)) return false;
    api.fieldGetValue(tile, field, entry);
    void* text = nullptr;
    std::memcpy(&text, entry, sizeof(text));
    return populated ? Is(text, "String") && api.stringLength(text) > 0 : text == nullptr;
}

bool IdleBankTile(void* tile) {
    if (!Is(tile, "Tile") || !UiName(tile, L"slot_itemTile")) return false;
    void* slot = Ref(tile, "m_PhysicalParent");
    int index = 0;
    void* url = nullptr;
    if (!Is(slot, "Slot") || !UiName(slot, L"slot_-1") || !AtParent(slot, nullptr)
        || !AtParent(tile, slot) || Ref(slot, "m_tile") != tile
        || !ReadInt(slot, "<index>k__BackingField", index) || index != -1
        || !ReadRef(tile, "m_assetUrl", url) || url || !TileAddress(tile, "m_imgAddress", false)
        || !TileAddress(tile, "m_currentAssetAddress", true)) return false;
    void* asset = Ref(tile, "m_asset");
    if (!Is(asset, "DofusVisualElement") || !AtParent(asset, tile) || !UiName(asset, L"tile_asset")) return false;
    void* grid = Ref(slot, "<slotGridParent>k__BackingField");
    if (!Is(grid, "StorageSlotGrid")) return false;
    void* storage = Ref(grid, "m_storageUI");
    if (!Is(storage, "BankStorageUI") || !Is(Ref(storage, "m_storageBehaviour"), "BankBehavior")) return false;
    Pool pool;
    if (!pool.Open(Ref(grid, "m_slotPool"), "Slot[]")) return false;
    for (int i = 0; i < pool.size; ++i) if (pool.At(i) == slot) return true;
    return false;
}

bool Objective(void* icon) {
    if (!Is(icon, "DofusIcon") || !UiName(icon, L"icon_loc")) return false;
    void* row = Ref(icon, "m_PhysicalParent");
    if (!Is(row, "DofusVisualElement") || !UiName(row, L"ctr_objective") || !AtParent(icon, row)) return false;
    void* root = Ref(row, "m_PhysicalParent");
    if (!Is(root, "TemplateContainer") || !AtParent(row, root) || !AtParent(root, nullptr)) return false;
    auto** container = List(Ref(root, "m_Children"), "VisualElement[]", 1);
    auto** children = List(Ref(row, "m_Children"), "VisualElement[]", 2);
    return container && container[0] == row && children && children[0] == icon
        && Is(children[1], "DofusLabel") && UiName(children[1], L"lbl_objective") && AtParent(children[1], row);
}

Kind Classify(void* node, void* handlers, bool cursor) {
    if (uiApi.visualElementPanel(node, nullptr)) return Kind::None;
    if (cursor) {
        if (IdleBankTile(node)) return Kind::BankTile;
        return Objective(node) ? Kind::Objective : Kind::None;
    }
    if (!AtParent(node, nullptr)) return Kind::None;
    if (Is(node, "VisualElement")) {
        auto** callbacks = List(handlers, "EventCallback`1[]", 1);
        if (!callbacks || !Is(callbacks[0], "EventCallback`1")
            || !List(Ref(node, "m_Children"), "VisualElement[]", 0)) return Kind::None;
        void* listener = Ref(callbacks[0], "m_target");
        if (UniqueMember(listener, "VisualElement") != node) return Kind::None;
        void* closure = Ref(UniqueMember(listener, "Action`1"), "m_target");
        return UniqueMember(closure, "CartographyBannerView", detachedUi.bannerBase) ? Kind::Marker : Kind::None;
    }

    const bool challenge = Is(node, "ChallengeIcon");
    if (!challenge && !Is(node, "Tile")) return Kind::None;
    auto** tools = List(handlers, "Manipulator[]", challenge ? 1 : 2);
    if (!tools || !Is(tools[0], "TooltipManipulator") || Ref(tools[0], "m_Target") != node) return Kind::None;
    void* target = Ref(Ref(tools[0], "m_tooltipBuilder"), "m_target");
    if (challenge) {
        void* params = Ref(target, "makerParams");
        void* data = Ref(node, "<data>k__BackingField");
        return data && Is(params, "ChallengeTooltipInformation") && Ref(target, "<>4__this") == node
            && Ref(params, "challengeWrapper") == data ? Kind::Challenge : Kind::None;
    }
    if (!Is(tools[1], "DofusContextualMenuManipulator") || Ref(tools[1], "m_Target") != node)
        return Kind::None;
    void* menu = Ref(Ref(tools[1], "m_menuBuilder"), "m_target");
    return Is(Ref(target, "<>4__this"), "UIFightResultSimple") && Ref(target, "itemWrapper")
        && Ref(menu, "itemTile") == node ? Kind::Loot : Kind::None;
}

bool Consider(const DetachedUiTable& table, void* dict, void* node, void* handlers) {
    const Kind kind = Classify(node, handlers, table.cursor);
    if (kind == Kind::None) return false;
    void* field = Field(node, "controlid");
    if (!Named(FieldType(field), "UInt32")) return false;
    std::uint32_t id = 0;
    api.fieldGetValue(node, field, &id);
    if (!id) return false;
    auto& sweep = detachedUi;
    auto& totals = detachedUiTotals;
    const auto old = sweep.previous.find(id);
    if (old == sweep.previous.end() || old->second != kind) {
        if (sweep.current.size() < 4096) sweep.current.emplace(id, kind);
        else ++totals.overflow;
        return false;
    }

    // Only the exact tables that rooted this shape. Never walk into child
    // controls or remove unrelated dictionaries (notably storage pools).
    sweep.previous.erase(old);
    if (kind == Kind::BankTile) {
        // Keep the pooled slot and its event handlers. The game's own reset
        // invalidates both image addresses and clears the old background.
        const void* reset = viewApi.method ? viewApi.method(api.objectGetClass(node), "ReleaseTileSprite", 0) : nullptr;
        void* error = nullptr;
        if (reset) pointerApi.invoke(reset, node, nullptr, &error);
        if (reset && !error && TileAddress(node, "m_currentAssetAddress", false)) ++totals.bankTiles;
        else ++totals.errors;
        return true;
    }
    if (kind == Kind::Objective || kind == Kind::Loot) {
        const auto removed = PurgeDofusCursorHandlerMaps(node);
        uiCleanupTotals.cursorKeys += removed;
        if (table.cursor) {
            if (removed) ++totals.objectives;
            if (removed != 2) ++totals.errors;
            return true;
        }
    }
    if (RemoveVisualKey(table.info, dict, node)) {
        if (kind == Kind::Loot) ++totals.loot;
        if (kind == Kind::Challenge) ++totals.challenges;
        if (kind == Kind::Marker) ++totals.markers;
    } else {
        ++totals.errors;
    }
    return true;
}

bool IsAlias(std::size_t index, void* dict) {
    for (std::size_t i = 0; i < index; ++i) {
        void* other = nullptr;
        pointerApi.readStatic(detachedUi.tables[i].info.fieldPtr, &other);
        if (other == dict) return true;
    }
    return false;
}

void Step(std::uint64_t now) {
    auto& sweep = detachedUi;
    unsigned slots = 64, removals = 4;
    while (sweep.table < sweep.tables.size()) {
        const auto& table = sweep.tables[sweep.table];
        const auto& d = table.info;
        void* dict = nullptr;
        pointerApi.readStatic(d.fieldPtr, &dict);
        if (dict && !IsAlias(sweep.table, dict)) {
            void* entries = nullptr;
            int count = 0;
            api.fieldGetValue(dict, d.entriesField, &entries);
            api.fieldGetValue(dict, d.countField, &count);
            if (entries && count > 0 && static_cast<unsigned>(count) <= worldApi.arrayLength(entries)
                && d.entryStride > 0 && d.hashOffset + sizeof(int) <= static_cast<unsigned>(d.entryStride)
                && d.keyOffset + sizeof(void*) <= static_cast<unsigned>(d.entryStride)
                && (table.cursor || table.valueOffset + sizeof(void*) <= static_cast<unsigned>(d.entryStride))) {
                const auto* base = static_cast<const char*>(entries) + worldApi.arrayHeaderBytes();
                while (sweep.slot < static_cast<unsigned>(count)) {
                    if (!slots || !removals) return;
                    --slots;
                    const char* entry = base + static_cast<std::size_t>(sweep.slot++) * d.entryStride;
                    int hash = -1;
                    std::memcpy(&hash, entry + d.hashOffset, sizeof(hash));
                    if (hash < 0) continue;
                    void* node = nullptr;
                    void* handlers = nullptr;
                    std::memcpy(&node, entry + d.keyOffset, sizeof(node));
                    if (!table.cursor) std::memcpy(&handlers, entry + table.valueOffset, sizeof(handlers));
                    if (node && Consider(table, dict, node, handlers)) --removals;
                }
            }
        }
        ++sweep.table;
        sweep.slot = 0;
    }
    sweep.previous.swap(sweep.current);
    sweep.current.clear();
    sweep.table = 0;
    sweep.nextPass = now + 60'000;
    ++detachedUiTotals.passes;
}

} // namespace

void SweepFloatingItems(std::uint64_t now, void* acquiringService) {
    // Cover immediate reuse before Dequeue as well as popups left idle after
    // the last harvest. No element or sprite pointers survive this pass.
    static std::uint64_t nextPass = 0;
    static bool busy = false, failed = false;
    if (GetCurrentThreadId() != mainThread || failed || busy || (!acquiringService && now < nextPass)
        || !genericStaticsApiReady || !worldApiReady || !pointerApiReady || !mapApiReady
        || !optionsStateApiReady || !viewApiReady || !bootstrapApiReady || !viewApi.method
        || !genericStaticsApi.spriteInspector.spriteRendererSprite || !mapApi.exuTextsClass) return;
    busy = true;
    __try {
        if (!acquiringService) nextPass = now + 1000;
        for (int s = 1; s < MAX_SESSIONS; ++s) {
            if (!secondaryExuServices[s]) continue;
            void* service = viewApi.target(secondaryExuServices[s]);
            if (!acquiringService || service == acquiringService) SweepTextService(service, acquiringService != nullptr);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        failed = true;
        ++detachedUiTotals.textErrors;
        Log("ui_cache=floating_sweep_disabled");
    }
    busy = false;
}

void SweepDetachedUi(std::uint64_t now) {
    if (GetCurrentThreadId() != mainThread || detachedUi.failed || now < detachedUi.nextPass
        || !genericStaticsApiReady || !worldApiReady || !pointerApiReady || !uiApiReady
        || !optionsStateApiReady || !viewApiReady || !entityFactoryApiReady || !entityFactoryApi.unbox
        || !uiApi.visualElementPanel || !genericStaticsApi.isValueType
        || genericStaticsApi.dofusCursorMapCount != 2 || detachedUi.tables.empty()) return;
    __try {
        Step(now);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        detachedUi.failed = true;
        ++detachedUiTotals.errors;
        Log("ui_cache=detached_sweep_disabled");
    }
}
#endif

} // namespace shared_engine
