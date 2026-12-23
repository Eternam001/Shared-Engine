#include "presentation/view_state.h"
#include "sessions/session_state.h"
#include "sessions/options_state.h"
#include "sessions/ui_state.h"
#include "world/map_state.h"
#include "world/world_state.h"
#include "test_check.h"

#include <array>
#include <cstring>
#include <string>

namespace shared_engine {
namespace {

struct Entry { int hash; void* key; void* value; int version{}; };
int versionField{}, refsField{}, operationVersion{}, operationRefs{1};
char integerType[] = "Int32";
struct Table {
    std::array<Entry, 72> entries{};
    int count{}, freeCount{};
    void Put(void* key, void* value) {
        CHECK(static_cast<size_t>(count) < entries.size());
        entries[count] = {count, key, value};
        ++count;
    }
};
struct List { std::array<void*, 2> data; };
struct Element {
    void** style;
    List* children;
    List* inlineValues;
    void* image;
    Element* parent{};
    void* panel{};
};
Table cache, pending, handles, trackerDict;
int entriesField{}, countField{}, freeField{}, childrenField{}, itemsField{}, sizeField{}, inlineField{}, valuesField{};
int imageField{}, parentField{}, removeMethod{}, releaseMethod{}, documentType{}, visualType{}, imageType{}, addressables{}, dictionaryField{};
int sceneSprite{}, background{}, thumbnail{}, badge{}, unused{}, shared{}, loading{}, detachedTileSprite{}, detachedSiblingSprite{};
void* backgroundRef = &background;
void* thumbnailRef = &thumbnail;
void* detachedTileRef = &detachedTileSprite;
void* detachedSiblingRef = &detachedSiblingSprite;
List styles{{&badge, nullptr}};
Element child{&thumbnailRef, nullptr, &styles, &sceneSprite};
List children{{&child, nullptr}};
Element root{&backgroundRef, &children, nullptr, nullptr, nullptr, &root};
Element detachedTileAsset{&detachedTileRef, nullptr, nullptr, nullptr};
List detachedTileChildren{{&detachedTileAsset, nullptr}};
Element detachedTile{nullptr, &detachedTileChildren, nullptr, nullptr};
Element detachedSibling{&detachedSiblingRef, nullptr, nullptr, nullptr};
List detachedWindowChildren{{&detachedTile, &detachedSibling}};
Element detachedWindow{nullptr, &detachedWindowChildren, nullptr, nullptr};
std::wstring aliasA = L"first", aliasB = L"second", loadingKey = L"pending", pendingCopy = loadingKey;
std::wstring disposable = L"unused", detachedTileKey = L"detached_tile", detachedSiblingKey = L"detached_sibling";
bool rejectSecond = true;
std::vector<void*> freed;

void ReadField(void* instance, void* field, void* out) {
    if (field == &versionField || field == &refsField) {
        *static_cast<int*>(out) = field == &versionField ? operationVersion : operationRefs;
    } else if (field == &countField || field == &freeField) {
        auto& table = *static_cast<Table*>(instance);
        *static_cast<int*>(out) = field == &countField ? table.count : table.freeCount;
    } else if (field == &sizeField) {
        *static_cast<int*>(out) = 2;
    } else {
        void*& value = *static_cast<void**>(out);
        if (field == &entriesField) value = static_cast<Table*>(instance)->entries.data();
        else if (field == &dictionaryField) value = &handles;
        else if (field == &childrenField) value = static_cast<Element*>(instance)->children;
        else if (field == &parentField) value = static_cast<Element*>(instance)->parent;
        else if (field == &inlineField) value = static_cast<Element*>(instance)->inlineValues;
        else if (field == &valuesField) value = instance;
        else if (field == &itemsField) value = static_cast<List*>(instance)->data.data();
        else { CHECK(field == &imageField); value = static_cast<Element*>(instance)->image; }
    }
}

void* Invoke(const void* method, void* instance, void** args, void** exception) {
    void* key = nullptr;
    std::memcpy(&key, args[0], sizeof(key));
    if (method == &releaseMethod) {
        CHECK(instance == &addressables);
        freed.push_back(key);
        return nullptr;
    }
    CHECK(instance == &cache && method == &removeMethod);
    CHECK(key == &aliasA || key == &aliasB || key == &disposable || key == &loadingKey
        || key == &detachedTileKey || key == &detachedSiblingKey);
    if (key == &aliasB && rejectSecond) {
        *exception = &removeMethod;
        return nullptr;
    }
    static std::uint8_t success = 1;
    for (auto& entry : cache.entries) {
        if (entry.hash >= 0 && entry.key == key) {
            entry.hash = -1;
            ++cache.freeCount;
            return &success;
        }
    }
    CHECK(false);
    return nullptr;
}

void InstallCache() {
    genericStaticsApiReady = worldApiReady = pointerApiReady = entityFactoryApiReady = mapApiReady = uiApiReady = true;
    genericStaticsApi.pvSpriteCache = {
        &cache, &entriesField, &countField, &freeField, nullptr, sizeof(Entry), sizeof(void*),
        offsetof(Entry, hash), offsetof(Entry, key), offsetof(Entry, value), 0, true, &removeMethod};
    genericStaticsApi.pvInFlightSpriteDicts.push_back(
        {&pending, &entriesField, &countField, sizeof(Entry), offsetof(Entry, hash), offsetof(Entry, key)});
    genericStaticsApi.pvVisualElementDicts.push_back(
        {&trackerDict, &entriesField, &countField, sizeof(Entry), offsetof(Entry, hash), offsetof(Entry, key), nullptr});
    child.parent = &root;
    child.panel = &root;
    detachedTile.parent = &detachedWindow;
    detachedTileAsset.parent = &detachedTile;
    detachedSibling.parent = &detachedWindow;
    auto& style = genericStaticsApi.spriteInspector;
    style.veChildrenField = &childrenField;
    style.childrenItemsField = &itemsField;
    style.childrenSizeField = &sizeField;
    style.directStyleReady = true;
    style.veVisualDataRefOffset = offsetof(Element, style);
    style.inlineStyleReady = true;
    style.veInlineStyleField = &inlineField;
    style.inlineValuesManagedField = &valuesField;
    style.svmItemsField = &itemsField;
    style.svmSizeField = &sizeField;
    style.svmStride = sizeof(void*);
    style.uiImageClass = &imageType;
    style.uiImageSpriteField = &imageField;
    sessionApi.documentClass = &documentType;
    worldApi.visualClass = &visualType;
    uiApi.visualElementPanel = [](void* ve, const void*) { return static_cast<Element*>(ve)->panel; };
    api.objectGetClass = [](void* obj) -> void* { return obj == &root ? &documentType : &imageType; };
    api.classGetParent = [](void*) -> void* { return nullptr; };
    worldApi.documentRootElement = [](void* doc, const void*) { return doc; };
    worldApi.arrayHeaderBytes = [] { return 0u; };
    worldApi.arrayLength = [](void* arr) {
        return arr == styles.data.data() || arr == children.data.data()
            || arr == detachedTileChildren.data.data() || arr == detachedWindowChildren.data.data() ? 2u : 72u;
    };
    worldApi.getStringLength = [](void* key) { return static_cast<int>(static_cast<std::wstring*>(key)->size()); };
    il2cppStringChars = [](void* key) { return static_cast<std::wstring*>(key)->c_str(); };
    api.fieldGetValue = ReadField;
    entityFactoryApi.unbox = [](void* obj) { return obj; };
    pointerApi.readStatic = [](void* field, void* out) { *static_cast<void**>(out) = field; };
    pointerApi.invoke = Invoke;
    mapApi.addrInstanceField = &addressables;
    mapApi.addrRes2HandleField = &dictionaryField;
    mapApi.addrRes2HandleEntriesField = &entriesField;
    mapApi.addrRes2HandleCountField = &countField;
    mapApi.addrReleaseHandleMethod = &releaseMethod;
    mapApi.res2HandleEntryStride = sizeof(Entry);
    mapApi.res2HandleValueSize = sizeof(Entry) - offsetof(Entry, value);
    mapApi.spriteOperationOffset = offsetof(Entry, value);
    mapApi.spriteVersionOffset = offsetof(Entry, version);
    viewApiReady = optionsStateApiReady = true;
    api.classGetFieldFromName = [](void*, const char* name) -> void* {
        if (std::strcmp(name, "m_Version") == 0) return &versionField;
        if (std::strcmp(name, "m_referenceCount") == 0) return &refsField;
        if (std::strcmp(name, "m_PhysicalParent") == 0) return &parentField;
        return nullptr;
    };
    api.classGetName = [](void* type) { return static_cast<const char*>(type); };
    optionsStateApi.fieldFlags = [](const void*) { return 0; };
    optionsStateApi.getFieldType = [](const void*) -> const void* { return integerType; };
    viewApi.classFromType = [](const void* type) { return const_cast<void*>(type); };
    mapApi.res2HandleHashOffset = offsetof(Entry, hash);
    mapApi.res2HandleKeyOffset = offsetof(Entry, key);
    mapApi.res2HandleValueOffset = offsetof(Entry, value);
}

} // namespace

void CheckSpriteCache() {
    InstallCache();
    std::array<std::wstring, 64> keys;
    for (size_t i = 0; i < keys.size(); ++i) {
        keys[i] = std::to_wstring(i);
        cache.Put(&keys[i], &background);
    }
    cache.entries[1].value = &thumbnail;
    cache.entries[2].value = &badge;
    cache.entries[3].value = &sceneSprite;
    cache.Put(&aliasA, &shared);
    cache.Put(&aliasB, &shared);
    cache.Put(&loadingKey, &loading);
    cache.Put(&disposable, &unused);
    pending.Put(&pendingCopy, nullptr);
    for (void* sprite : {&shared, &loading, &unused}) handles.Put(sprite, sprite);

    CHECK(PurgePvSpriteCacheIfDue(1, true) == 0);
    SecondarySession session{};
    session.hostDocument = session.secondaryDocument = &root;
    publishedSessions[1].store(&session);
    publishedSessions[2].store(&session);
    CHECK(PurgePvSpriteCacheIfDue(2, true) == 0);
    publishedSessions[2].store(nullptr);
    CHECK(PurgePvSpriteCacheIfDue(60'002) == 0);
    CHECK(PurgePvSpriteCacheIfDue(300'002) == 0);
    // Losing the last key without a release path orphans the Addressables reference.
    mapApi.addrReleaseHandleMethod = nullptr;
    CHECK(PurgePvSpriteCacheIfDue(360'002) == 0);
    CHECK(cache.freeCount == 0 && freed.empty());
    mapApi.addrReleaseHandleMethod = &releaseMethod;
    CHECK(PurgePvSpriteCacheIfDue(420'002) == 2);
    CHECK(freed.size() == 1 && freed.front() == &unused);
    CHECK(cache.freeCount == 2 && cache.entries[65].hash >= 0 && cache.entries[66].hash >= 0);

    // One failed removal still owns the shared sprite. A pending load has its own key object.
    rejectSecond = false;
    CHECK(PurgePvSpriteCacheIfDue(420'003, true) == 1);
    CHECK(freed.size() == 2 && freed.back() == &shared);
    pending.count = 0;
    CHECK(PurgePvSpriteCacheIfDue(420'004, true) == 1);
    CHECK(freed.size() == 3 && freed.back() == &loading);
    CHECK(PurgePvSpriteCacheIfDue(420'005, true) == 0);
    CHECK(cache.count - cache.freeCount == 64);
    CHECK(uiCleanupTotals.spriteKeys == 4 && uiCleanupTotals.spriteReleases == 3);
    CHECK(uiCleanupTotals.spriteBlocked == 1);
    // The global table exists but this resource has no matching handle yet.
    cache.Put(&disposable, &unused);
    handles.entries[2].hash = -1;
    CHECK(PurgePvSpriteCacheIfDue(420'006, true) == 0);
    CHECK(cache.count - cache.freeCount == 65 && uiCleanupTotals.spriteBlocked == 2);
    handles.entries[2].hash = 2;
    // A recycled operation may still be reachable under the same sprite key.
    operationVersion = 1;
    CHECK(PurgePvSpriteCacheIfDue(420'007, true) == 0);
    CHECK(cache.count - cache.freeCount == 65 && freed.size() == 3);
    handles.entries[2].version = operationVersion;
    operationRefs = 0;
    CHECK(PurgePvSpriteCacheIfDue(420'008, true) == 0);
    CHECK(cache.count - cache.freeCount == 65 && uiCleanupTotals.spriteBlocked == 4);
    operationRefs = 1;
    CHECK(PurgePvSpriteCacheIfDue(420'009, true) == 1);
    CHECK(cache.count - cache.freeCount == 64 && freed.size() == 4);

    // Cached closed windows are detached via RemoveFromHierarchy(). A Tile key in a
    // tracker dictionary must protect both its child tile_asset sprite and sibling
    // sprites under the same detached window root until detached or cleared.
    cache.Put(&detachedTileKey, &detachedTileSprite);
    cache.Put(&detachedSiblingKey, &detachedSiblingSprite);
    handles.Put(&detachedTileSprite, &detachedTileSprite);
    handles.entries[handles.count - 1].version = operationVersion;
    handles.Put(&detachedSiblingSprite, &detachedSiblingSprite);
    handles.entries[handles.count - 1].version = operationVersion;
    trackerDict.Put(&detachedTile, nullptr);
    CHECK(PurgePvSpriteCacheIfDue(420'010, true) == 0);
    CHECK(cache.count - cache.freeCount == 66 && freed.size() == 4 && uiCleanupTotals.spriteBlocked == 4);
    // Clearing a pooled tile's sprite (as ReleaseTileSprite does) lets it evict
    // while keeping other sprites in the detached window protected.
    detachedTileAsset.style = nullptr;
    CHECK(PurgePvSpriteCacheIfDue(420'011, true) == 1);
    CHECK(cache.count - cache.freeCount == 65 && freed.size() == 5 && freed.back() == &detachedTileSprite
        && uiCleanupTotals.spriteBlocked == 4);
    // Once the detached window is no longer referenced by any tracker dictionary,
    // its remaining sprites can be evicted and released.
    trackerDict.entries[0].hash = -1;
    CHECK(PurgePvSpriteCacheIfDue(420'012, true) == 1);
    CHECK(cache.count - cache.freeCount == 64 && freed.size() == 6 && freed.back() == &detachedSiblingSprite
        && uiCleanupTotals.spriteBlocked == 4);
    publishedSessions[1].store(nullptr);
}

} // namespace shared_engine
