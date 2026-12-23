#include "world/map_state.h"
#include "world/sprite_references.h"
#include "options_state.h"
#include "session_cleanup_policy.h"
#include "session_state.h"
#include "ui_state.h"
#include "detached_ui.h"
#include "presentation/view_state.h"
#include "world/world_state.h"
#include <client_symbols_generated.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <string>
#include <unordered_set>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

void** FactoryReferenceSlots(void* arrObj) {
    return reinterpret_cast<void**>(static_cast<char*>(arrObj) + worldApi.arrayHeaderBytes());
}


void ReleasePendingEntity(const PendingEntity& entryItem) {
    for (void* handle : {entryItem.population, entryItem.entity, entryItem.looks}) {
        if (handle) viewApi.release(handle);
    }
}


void ReleaseStaticMapState() {
    if (activeStaticMapSession != 0 && sessionTileParents) SwitchStaticMapState(0);
    if (sessionTileParents) {
        viewApi.release(sessionTileParents);
        sessionTileParents = nullptr;
    }
    sessionCameraDrag = {};
    activeStaticMapSession = 0;
}


bool PrepareStaticMapState(int s) {
    if (!IsSecondarySession(s)) return false;
    if (sessionTileParents) return true;
    if (!mapApiReady || !viewCompositionApiReady || !entityFactoryApiReady
        || !mapApi.staticTilesParentField || !mapApi.staticCameraDragField) return false;
    pointerApi.initClass(mapApi.loading.clsPtr);
    pointerApi.initClass(mapApi.tjCameraDragClass);
    void* arrObj = viewCompositionApi.allocArray(entityFactoryApi.objectClass, MAX_SESSIONS);
    sessionTileParents = arrObj ? viewApi.keep(arrObj, false) : nullptr;
    if (!sessionTileParents) return false;
    sessionCameraDrag = {};
    activeStaticMapSession = 0;
    return true;
}


void SwitchStaticMapState(int accountSlot) {
    if (!sessionTileParents || !IsValidSession(accountSlot) || accountSlot == activeStaticMapSession) return;
    void* arrObj = viewApi.target(sessionTileParents);
    void** refs = FactoryReferenceSlots(arrObj);
    void* tilesParent = nullptr;
    pointerApi.readStatic(mapApi.staticTilesParentField, &tilesParent);
    viewCompositionApi.writeArrayElement(arrObj, &refs[activeStaticMapSession], tilesParent);
    uiApi.writeStatic(mapApi.staticTilesParentField, refs[accountSlot]);
    pointerApi.readStatic(mapApi.staticCameraDragField, &sessionCameraDrag[activeStaticMapSession]);
    std::uint8_t dragValue = sessionCameraDrag[accountSlot];
    uiApi.writeStatic(mapApi.staticCameraDragField, &dragValue);
    activeStaticMapSession = accountSlot;
}


void ReleaseActorConverters(int s) {
    if (s < 0) {
        if (activeActorConvertersSession != 0 && actorConverters[0]) SwitchActorConverters(0);
        for (auto& handle : actorConverters) {
            if (handle) viewApi.release(handle);
            handle = nullptr;
        }
        return;
    }
    if (!IsSecondarySession(s)) return;
    if (activeActorConvertersSession == s && actorConverters[0]) SwitchActorConverters(0);
    if (actorConverters[s]) {
        viewApi.release(actorConverters[s]);
        actorConverters[s] = nullptr;
    }
}


bool PrepareActorConverters(int s) {
    if (!IsSecondarySession(s)) return false;
    if (actorConverters[s]) return true;
    if (!entityFactoryApiReady) return false;
    auto& factoryApi = entityFactoryApi;
    if (!actorConverters[0]) {
        for (void* clsPtr : {factoryApi.gwnClass, factoryApi.gwmClass}) {
            pointerApi.initClass(clsPtr);
        }
        void* hostArray = viewCompositionApi.allocArray(factoryApi.objectClass, factoryApi.previousConverters.size());
        actorConverters[0] = hostArray ? viewApi.keep(hostArray, false) : nullptr;
        if (!actorConverters[0]) return false;
    }
    void* sessionArray = viewCompositionApi.allocArray(factoryApi.objectClass, factoryApi.previousConverters.size());
    actorConverters[s] = sessionArray ? viewApi.keep(sessionArray, false) : nullptr;
    if (!actorConverters[s]) return false;

    void** refsS = FactoryReferenceSlots(sessionArray);
    // Actor converters capture account state, so each session needs its own dictionary.
    void* dictClass = viewApi.classFromType(optionsStateApi.getFieldType(factoryApi.previousConverters[0]));
    const void* ctorMethod = dictClass ? viewApi.method(dictClass, ".ctor", 0) : nullptr;
    void* secondaryDict = ctorMethod ? pointerApi.allocObject(dictClass) : nullptr;
    void* exception = nullptr;
    if (secondaryDict) pointerApi.invoke(ctorMethod, secondaryDict, nullptr, &exception);
    if (!secondaryDict || exception) {
        ReleaseActorConverters(s);
        return false;
    }
    viewCompositionApi.writeArrayElement(sessionArray, &refsS[0], secondaryDict);
    void* registryS = nullptr;
    void* compS = (bootstraps[s].compObj && bootstraps[s].stateObj != BootstrapState::Stopped) ? bootstraps[s].compObj : nullptr;
    if (!compS) {
        if (const auto* session = publishedSessions[s].load(std::memory_order_acquire)) compS = session->compObj;
    }
    if (compS) {
        api.fieldGetValue(compS, factoryApi.compositorRegistryField, &registryS);
    }
    viewCompositionApi.writeArrayElement(sessionArray, &refsS[1], registryS);
    return true;
}


void SwitchActorConverters(int accountSlot) {
    if (!IsValidSession(accountSlot) || !actorConverters[0] || !actorConverters[accountSlot]
        || accountSlot == activeActorConvertersSession) return;
    void* exitArray = viewApi.target(actorConverters[activeActorConvertersSession]);
    void** outRefs = FactoryReferenceSlots(exitArray);
    void** inRefs = FactoryReferenceSlots(viewApi.target(actorConverters[accountSlot]));
    const auto& factoryApi = entityFactoryApi;
    for (size_t i = 0; i < factoryApi.previousConverters.size(); ++i) {
        void* fieldPtr = factoryApi.previousConverters[i];
        void* fieldVal = nullptr;
        pointerApi.readStatic(fieldPtr, &fieldVal);
        viewCompositionApi.writeArrayElement(exitArray, &outRefs[i], fieldVal);
        factoryApi.writeStatic(fieldPtr, inRefs[i]);
    }
    activeActorConvertersSession = accountSlot;
}


void ReleaseEntityFactories(int s) {
    if (s < 0) {
        if (activeEntityFactorySession != 0 && entityFactories[0].references) SwitchEntityFactory(0);
        ReleaseGenericStatics(-1);
        ReleaseActorConverters(-1);
        for (const auto& entryItem : pendingEntities) ReleasePendingEntity(entryItem);
        pendingEntities.clear();
        for (auto& previousFactory : entityFactories) {
            if (previousFactory.references) viewApi.release(previousFactory.references);
            previousFactory = {};
        }
        factoryInitialized = {};
        return;
    }
    if (!IsSecondarySession(s)) return;
    if (activeEntityFactorySession == s && entityFactories[0].references) SwitchEntityFactory(0);
    ReleaseGenericStatics(s);
    ReleaseActorConverters(s);
    for (size_t i = 0; i < pendingEntities.size();) {
        if (pendingEntities[i].session == s) {
            ReleasePendingEntity(pendingEntities[i]);
            pendingEntities[i] = pendingEntities.back();
            pendingEntities.pop_back();
        } else {
            ++i;
        }
    }
    if (entityFactories[s].references) viewApi.release(entityFactories[s].references);
    entityFactories[s] = {};
    factoryInitialized[s] = false;
}


bool PrepareEntityFactory(int s) {
    if (!IsSecondarySession(s)) return false;
    if (entityFactories[s].references) return true;
    auto& factoryApi = entityFactoryApi;
    if (!entityFactories[0].references) {
        for (void* clsPtr : {factoryApi.entitiesClass, factoryApi.solversClass, factoryApi.optionsClass,
                             factoryApi.wsClass, factoryApi.yhClass, factoryApi.tnClass,
                             factoryApi.looksClass}) {
            if (clsPtr) pointerApi.initClass(clsPtr);
        }
        void* hostArray = viewCompositionApi.allocArray(factoryApi.objectClass, factoryApi.references.size());
        entityFactories[0].references = hostArray ? viewApi.keep(hostArray, false) : nullptr;
        if (!entityFactories[0].references) return false;
    }
    void* sessionArray = viewCompositionApi.allocArray(factoryApi.objectClass, factoryApi.references.size());
    entityFactories[s].references = sessionArray ? viewApi.keep(sessionArray, false) : nullptr;
    if (!entityFactories[s].references) return false;

    void** sessionRefs = FactoryReferenceSlots(sessionArray);
    // The reusable entity queue and solver registry hold mutable session state.
    for (size_t index : {5u, 9u}) {
        void* clsPtr = viewApi.classFromType(optionsStateApi.getFieldType(factoryApi.references[index]));
        const void* ctorMethod = clsPtr ? viewApi.method(clsPtr, ".ctor", 0) : nullptr;
        void* objPtr = ctorMethod ? pointerApi.allocObject(clsPtr) : nullptr;
        void* exception = nullptr;
        if (objPtr) pointerApi.invoke(ctorMethod, objPtr, nullptr, &exception);
        if (!objPtr || exception) {
            ReleaseEntityFactories(s);
            return false;
        }
        viewCompositionApi.writeArrayElement(sessionArray, &sessionRefs[index], objPtr);
    }
    entityFactories[s].tileBounds = {INT32_MAX, INT32_MIN};
    return true;
}


void SwitchEntityFactory(int accountSlot) {
    if (!IsValidSession(accountSlot) || !entityFactories[0].references || !entityFactories[accountSlot].references
        || accountSlot == activeEntityFactorySession) return;
    auto& output = entityFactories[activeEntityFactorySession];
    const auto& entryItem = entityFactories[accountSlot];
    void* exitArray = viewApi.target(output.references);
    void** exitRefs = FactoryReferenceSlots(exitArray);
    void** enterRefs = FactoryReferenceSlots(viewApi.target(entryItem.references));
    const auto& factoryApi = entityFactoryApi;
    for (size_t i = 0; i < factoryApi.references.size(); ++i) {
        void* fieldPtr = factoryApi.references[i];
        void* fieldVal = nullptr;
        pointerApi.readStatic(fieldPtr, &fieldVal);
        viewCompositionApi.writeArrayElement(exitArray, &exitRefs[i], fieldVal);
        factoryApi.writeStatic(fieldPtr, enterRefs[i]);
    }
    for (size_t i = 0; i < factoryApi.tileBounds.size(); ++i) {
        pointerApi.readStatic(factoryApi.tileBounds[i], &output.tileBounds[i]);
        auto fieldVal = entryItem.tileBounds[i];
        factoryApi.writeStatic(factoryApi.tileBounds[i], &fieldVal);
    }
    activeEntityFactorySession = accountSlot;
}


namespace {

// symbols::StaticIsolationClasses comes from the versioned symbol catalog.
// InputCustomEvent, Slot and ShopUi intentionally remain shared.

bool IsConstructibleCollection(void* typeClass) {
    if (!typeClass || !viewApi.method(typeClass, ".ctor", 0)) return false;
    const char* nameStr = api.classGetName(typeClass);
    if (!nameStr) return false;
    return std::strstr(nameStr, "Dictionary") != nullptr
        || std::strstr(nameStr, "List`") != nullptr
        || std::strstr(nameStr, "HashSet") != nullptr
        || std::strstr(nameStr, "Queue`") != nullptr
        || std::strcmp(nameStr, "va`1") == 0;
}

bool SeedActionBarLines(void* listClass, void* lines) {
    const void* add = viewApi.method(listClass, "Add", 1);
    if (!add) return false;

    // UIActionBar..cctor seeds rows 1 through 12 in 3.7.14.18. Other sessions' pools
    // may already have reserved some rows, so start with the constructor's defaults.
    constexpr std::int32_t rowCount = 12;
    for (std::int32_t row = 1; row <= rowCount; ++row) {
        void* args[]{&row};
        void* exception = nullptr;
        pointerApi.invoke(add, lines, args, &exception);
        if (exception) return false;
    }
    return true;
}

void ResolveCollectionCounters(void* typeClass, void*& countField, void*& freeCountField) {
    countField = nullptr;
    freeCountField = nullptr;
    if (!typeClass) return;
    if (void* cnt = api.classGetFieldFromName(typeClass, "_count")) {
        countField = cnt;
        freeCountField = api.classGetFieldFromName(typeClass, "_freeCount");
        return;
    }
    if (void* sz = api.classGetFieldFromName(typeClass, "_size")) {
        countField = sz;
    }
}

std::array<char, 48> FormatFieldLabel(const char* className, const char* layerNameField) {
    std::array<char, 48> label{};
    _snprintf_s(label.data(), label.size(), _TRUNCATE, "%s.%s",
        className ? className : "?", layerNameField ? layerNameField : "?");
    return label;
}

UnusedAssetRetentionTracker unusedPvSpritesTracker;
std::uint64_t nextPvSpriteSweepMs = 0;

bool ReadIl2CppString(void* str, std::wstring& out) {
    out.clear();
    if (!str || !worldApiReady || !il2cppStringChars) return false;
    const int len = worldApi.getStringLength(str);
    if (len <= 0 || len > 1024) return false;
    const wchar_t* chars = il2cppStringChars(str);
    if (!chars) return false;
    out.assign(chars, static_cast<std::size_t>(len));
    return true;
}

bool IsSubclassOf(void* clsPtr, void* destTarget) {
    for (void* cur = clsPtr; cur; cur = api.classGetParent(cur)) {
        if (cur == destTarget) return true;
    }
    return false;
}

void CollectVisualElementSprites(void* ve, const UiSpriteInspector& insp, std::vector<void*>& outSprites) {
    if (!ve) return;
    const auto* baseVe = static_cast<const char*>(ve);
    if (insp.directStyleReady) {
        void* refVisualData = nullptr;
        std::memcpy(&refVisualData, baseVe + insp.veVisualDataRefOffset, sizeof(refVisualData));
        if (refVisualData) {
            void* sprite = nullptr;
            std::memcpy(&sprite, static_cast<const char*>(refVisualData) + insp.refVisualDataSpriteOffset, sizeof(sprite));
            if (sprite) outSprites.push_back(sprite);
        }
    }
    if (insp.inlineStyleReady) {
        void* inlineStyle = nullptr;
        api.fieldGetValue(ve, insp.veInlineStyleField, &inlineStyle);
        if (inlineStyle) {
            void* list = nullptr;
            api.fieldGetValue(inlineStyle, insp.inlineValuesManagedField, &list);
            if (list) {
                void* items = nullptr;
                int size = 0;
                api.fieldGetValue(list, insp.svmItemsField, &items);
                api.fieldGetValue(list, insp.svmSizeField, &size);
                if (items && size > 0) {
                    const auto cap = worldApi.arrayLength(items);
                    const auto n = static_cast<std::uint32_t>(size) <= cap ? static_cast<std::uint32_t>(size) : cap;
                    const char* arrBase = static_cast<const char*>(items) + worldApi.arrayHeaderBytes();
                    const auto stride = static_cast<std::size_t>(insp.svmStride);
                    for (std::uint32_t i = 0; i < n; ++i) {
                        void* val = nullptr;
                        std::memcpy(&val, arrBase + static_cast<std::size_t>(i) * stride + insp.svmValueOffset, sizeof(val));
                        if (val) outSprites.push_back(val);
                    }
                }
            }
        }
    }
    if (insp.uiImageClass && insp.uiImageSpriteField) {
        if (IsSubclassOf(api.objectGetClass(ve), insp.uiImageClass)) {
            void* img = nullptr;
            api.fieldGetValue(ve, insp.uiImageSpriteField, &img);
            if (img) outSprites.push_back(img);
        }
    }
}

bool CollectUiTreeSprites(void* rootNode, const UiSpriteInspector& insp,
                            std::vector<void*>& outSprites, std::size_t& visitedCount, std::size_t maxNodes) {
    if (!rootNode) return true;
    std::vector<void*> stackVec;
    stackVec.reserve(256);
    stackVec.push_back(rootNode);
    while (!stackVec.empty()) {
        void* ve = stackVec.back();
        stackVec.pop_back();
        if (!ve) continue;
        if (++visitedCount > maxNodes) return false;
        CollectVisualElementSprites(ve, insp, outSprites);
        void* childrenList = nullptr;
        api.fieldGetValue(ve, insp.veChildrenField, &childrenList);
        if (!childrenList) continue;
        void* items = nullptr;
        int size = 0;
        api.fieldGetValue(childrenList, insp.childrenItemsField, &items);
        api.fieldGetValue(childrenList, insp.childrenSizeField, &size);
        if (!items || size <= 0) continue;
        const auto cap = worldApi.arrayLength(items);
        const auto n = static_cast<std::uint32_t>(size) <= cap ? static_cast<std::uint32_t>(size) : cap;
        auto** elems = reinterpret_cast<void**>(static_cast<char*>(items) + worldApi.arrayHeaderBytes());
        for (std::uint32_t i = 0; i < n; ++i) {
            if (elems[i]) stackVec.push_back(elems[i]);
        }
    }
    return true;
}

void CollectSceneSprites(UnityScene scene, const UiSpriteInspector& insp, std::vector<void*>& outSprites) {
    if (!insp.spriteRendererType || !insp.spriteRendererSprite || !IsSceneAvailable(scene)) return;
    void** rootsList = nullptr;
    std::uint32_t rootCount = 0;
    if (!ReadSceneRoots(scene, rootsList, rootCount)) return;
    for (std::uint32_t i = 0; i < rootCount; ++i) {
        void* rootNode = rootsList[i];
        if (!viewApi.isAlive(rootNode, nullptr)) continue;
        void* listPtr = worldApi.getRenderersInChildren(rootNode, insp.spriteRendererType, true, nullptr);
        if (!listPtr) continue;
        const auto nb = worldApi.arrayLength(listPtr);
        auto** srs = reinterpret_cast<void**>(static_cast<char*>(listPtr) + worldApi.arrayHeaderBytes());
        for (std::uint32_t j = 0; j < nb; ++j) {
            void* sr = srs[j];
            if (!viewApi.isAlive(sr, nullptr)) continue;
            if (void* sp = insp.spriteRendererSprite(sr, nullptr)) {
                outSprites.push_back(sp);
            }
        }
    }
}

void* AddressablesReleaseOwner(void*& dict) {
    if (!mapApiReady || !worldApiReady || !pointerApiReady
        || !mapApi.addrInstanceField || !mapApi.addrRes2HandleField
        || !mapApi.addrRes2HandleEntriesField || !mapApi.addrRes2HandleCountField
        || !mapApi.addrReleaseHandleMethod
        || mapApi.res2HandleEntryStride <= 0
        || mapApi.res2HandleValueSize <= 0
        || mapApi.res2HandleValueSize > 64) {
        return nullptr;
    }
    void* addrImpl = nullptr;
    pointerApi.readStatic(mapApi.addrInstanceField, &addrImpl);
    if (!addrImpl) return nullptr;
    api.fieldGetValue(addrImpl, mapApi.addrRes2HandleField, &dict);
    return dict ? addrImpl : nullptr;
}

struct SpriteHandle {
    void* owner{};
    alignas(8) std::uint8_t value[64]{};

    bool Release() {
        void* args[] = {value};
        void* exception = nullptr;
        pointerApi.invoke(mapApi.addrReleaseHandleMethod, owner, args, &exception);
        return !exception;
    }
};

bool FindSpriteHandle(void* resourceObj, SpriteHandle& handle, bool itemOnly = false) {
    void* dict = nullptr;
    handle.owner = AddressablesReleaseOwner(dict);
    if (!resourceObj || !handle.owner) return false;
    void* entries = nullptr;
    int count = 0;
    api.fieldGetValue(dict, mapApi.addrRes2HandleEntriesField, &entries);
    api.fieldGetValue(dict, mapApi.addrRes2HandleCountField, &count);
    if (!entries || count <= 0) return false;
    const auto cap = worldApi.arrayLength(entries);
    const auto n = static_cast<std::uint32_t>(count);
    if (n > cap) return false;
    const char* base = static_cast<const char*>(entries) + worldApi.arrayHeaderBytes();
    const auto stride = static_cast<std::size_t>(mapApi.res2HandleEntryStride);
    const auto bytes = static_cast<std::size_t>(mapApi.res2HandleValueSize);
    if (stride < sizeof(void*) || bytes > stride
        || mapApi.res2HandleHashOffset > stride - sizeof(int)
        || mapApi.res2HandleKeyOffset > stride - sizeof(void*)
        || mapApi.res2HandleValueOffset > stride - bytes) return false;
    for (std::uint32_t i = 0; i < n; ++i) {
        const char* elem = base + static_cast<std::size_t>(i) * stride;
        std::int32_t hashCode = -1;
        std::memcpy(&hashCode, elem + mapApi.res2HandleHashOffset, sizeof(hashCode));
        if (hashCode < 0) continue;
        void* key = nullptr;
        std::memcpy(&key, elem + mapApi.res2HandleKeyOffset, sizeof(key));
        if (key != resourceObj) continue;
        // A matching key can outlive its operation. Keep the last cache key
        // unless its handle matches a live, referenced operation.
        SpriteReferences check{};
        check.Observe(elem, stride);
        if (!check.observed || (itemOnly && !check.items)) return false;
        std::memcpy(handle.value, elem + mapApi.res2HandleValueOffset, bytes);
        return true;
    }
    return false;
}

} // namespace

bool ReleaseFloatingItem(void* renderer, void* sprite) {
    SpriteHandle handle;
    if (!FindSpriteHandle(sprite, handle, true)) return false;
    const void* setter = viewApi.method(api.objectGetClass(renderer), "set_sprite", 1);
    auto getSprite = genericStaticsApi.spriteInspector.spriteRendererSprite;
    if (!setter || getSprite(renderer, nullptr) != sprite) return false;
    // Each AssignSprite load owns one reference, even if several popups show
    // the same item. Clearing this renderer first also makes retries idempotent.
    void* args[] = {nullptr};
    void* error = nullptr;
    pointerApi.invoke(setter, renderer, args, &error);
    if (error || getSprite(renderer, nullptr) != nullptr || !handle.Release()) {
        ++detachedUiTotals.textErrors;
        return false;
    }
    ++detachedUiTotals.textReleases;
    return true;
}

void* FindTradeHubAuctionListField(void* clsTradeHub, void* clsAuctionItemsList, void* (*getElementClass)(void*)) {
    if (!clsTradeHub || !clsAuctionItemsList || !getElementClass) return nullptr;
    constexpr int kFieldStatic = 0x0010;
    constexpr int kFieldLiteral = 0x0040;
    void* cursor = nullptr;
    while (void* field = optionsStateApi.nextField(clsTradeHub, &cursor)) {
        const int flags = optionsStateApi.fieldFlags(field);
        if (!(flags & kFieldStatic) || (flags & kFieldLiteral)) continue;
        const void* fieldType = optionsStateApi.getFieldType(field);
        void* clsField = fieldType ? viewApi.classFromType(fieldType) : nullptr;
        if (!clsField || !IsConstructibleCollection(clsField)) continue;
        void* itemsField = api.classGetFieldFromName(clsField, "_items");
        void* clsArr = itemsField ? viewApi.classFromType(optionsStateApi.getFieldType(itemsField)) : nullptr;
        void* clsElem = clsArr ? getElementClass(clsArr) : nullptr;
        if (clsElem == clsAuctionItemsList) return field;
    }
    return nullptr;
}

bool BindGenericStaticsApi(HMODULE gameModule) {
    detachedUi = {};
    auto& stateObj = genericStaticsApi;
    stateObj.classes.clear();
    stateObj.refs.clear();
    stateObj.activeElementField = nullptr;
    stateObj.vals.clear();
    stateObj.observedGlobals.clear();
    stateObj.pvVisualElementDicts.clear();
    stateObj.dofusCursorMaps = {};
    stateObj.dofusCursorMapCount = 0;
    stateObj.pvSpriteCache = {};
    stateObj.pvInFlightSpriteDicts.clear();
    stateObj.spriteInspector = {};
    if (!Resolve(gameModule, "il2cpp_class_is_valuetype", stateObj.isValueType)
        || !Resolve(gameModule, "il2cpp_class_value_size", stateObj.valueSize)) {
        return false;
    }
    const char* (*getFieldName)(void*) = nullptr;
    Resolve(gameModule, "il2cpp_field_get_name", getFieldName);
    constexpr int kFieldStaticFlag = 0x0010;
    constexpr int kFieldInitOnly = 0x0020;
    constexpr int kFieldConst = 0x0040;
    void* actionBarClass = FindClass("Core.UILogic.GameUICore", "UIActionBar");
    void* actionBarLinePool = actionBarClass ? api.classGetFieldFromName(actionBarClass, "s_availableLines") : nullptr;

    for (const auto& desc : symbols::StaticIsolationClasses) {
        void* clsPtr = FindClass(desc.space, desc.name);
        if (!clsPtr) continue;
        stateObj.classes.push_back(clsPtr);
        void* iterCursor = nullptr;
        while (void* fieldPtr = optionsStateApi.nextField(clsPtr, &iterCursor)) {
            const int fieldFlagsVal = optionsStateApi.fieldFlags(fieldPtr);
            if (!(fieldFlagsVal & kFieldStaticFlag) || (fieldFlagsVal & kFieldConst)) continue;
            const bool isReadOnly = (fieldFlagsVal & kFieldInitOnly) != 0;
            const void* getFieldType = optionsStateApi.getFieldType(fieldPtr);
            void* typeClass = getFieldType ? viewApi.classFromType(getFieldType) : nullptr;
            if (!typeClass) continue;
            if (stateObj.isValueType(typeClass)) {
                if (isReadOnly) continue;
                std::uint32_t alignBytes = 0;
                const std::int32_t byteSize = stateObj.valueSize(typeClass, &alignBytes);
                if (byteSize == 1 || byteSize == 2 || byteSize == 4 || byteSize == 8) {
                    stateObj.vals.push_back({fieldPtr, static_cast<std::uint8_t>(byteSize), {}, {}});
                }
            } else {
                if (isReadOnly && (desc.mode != symbols::StaticIsolationMode::MutableAndReadonlyCollections
                    || !IsConstructibleCollection(typeClass))) continue;
                StaticRefField entryItem{fieldPtr, typeClass, isReadOnly, fieldPtr == actionBarLinePool};
                ResolveCollectionCounters(typeClass, entryItem.countField, entryItem.freeCountField);
                if (entryItem.countField) {
                    entryItem.label = FormatFieldLabel(desc.name, getFieldName ? getFieldName(fieldPtr) : nullptr);
                }
                stateObj.refs.push_back(entryItem);
            }
        }
    }

    // Isolate the active VisualElement while keeping the per-element dictionaries
    // shared for heap diagnostics and selective cleanup.
    void* (*getElemClass)(void*) = nullptr;
    std::int32_t (*arrayElemSize)(const void*) = nullptr;
    size_t (*fieldOffset)(void*) = nullptr;
    const bool hasElementClass = Resolve(gameModule, "il2cpp_class_get_element_class", getElemClass);
    const bool infosDictOk = hasElementClass
        && Resolve(gameModule, "il2cpp_class_array_element_size", arrayElemSize)
        && Resolve(gameModule, "il2cpp_field_get_offset", fieldOffset);
    void* visualElementClass = FindClass("UnityEngine.UIElements", "VisualElement");
    // The marker closure declares its owner as the common map view base.
    void* banner = FindClass("Core.Services.Roleplay.CartographyService", "CartographyBannerView");
    detachedUi.bannerBase = banner ? api.classGetParent(banner) : nullptr;
    void* spriteClass = FindClass("UnityEngine", "Sprite");

    auto scanObservedStaticClass = [&](void* cls, const char* clsLabel, bool includeVeDicts) {
        if (!cls) return;
        void* iterCursor = nullptr;
        while (void* fieldPtr = optionsStateApi.nextField(cls, &iterCursor)) {
            const int fieldFlagsVal = optionsStateApi.fieldFlags(fieldPtr);
            if (!(fieldFlagsVal & kFieldStaticFlag) || (fieldFlagsVal & kFieldConst)) continue;
            const void* typeField = optionsStateApi.getFieldType(fieldPtr);
            void* clsField = typeField ? viewApi.classFromType(typeField) : nullptr;
            void* cnt = nullptr;
            void* freeCnt = nullptr;
            ResolveCollectionCounters(clsField, cnt, freeCnt);
            if (cnt) {
                stateObj.observedGlobals.push_back({
                    fieldPtr, cnt, freeCnt,
                    FormatFieldLabel(clsLabel, getFieldName ? getFieldName(fieldPtr) : nullptr)
                });
            }
            if (includeVeDicts && infosDictOk && clsField && visualElementClass) {
                void* chEntries = api.classGetFieldFromName(clsField, "_entries");
                void* chCount = api.classGetFieldFromName(clsField, "_count");
                const void* removeMethod = viewApi.method(clsField, "Remove", 1);
                void* clsTab = chEntries ? viewApi.classFromType(optionsStateApi.getFieldType(chEntries)) : nullptr;
                void* clsEnt = clsTab ? getElemClass(clsTab) : nullptr;
                void* chHash = clsEnt ? api.classGetFieldFromName(clsEnt, "hashCode") : nullptr;
                void* chKey = clsEnt ? api.classGetFieldFromName(clsEnt, "key") : nullptr;
                void* clsKey = chKey ? viewApi.classFromType(optionsStateApi.getFieldType(chKey)) : nullptr;
                if (chEntries && chCount && removeMethod && clsEnt && chHash && chKey
                    && clsKey == visualElementClass) {
                    const size_t offH = fieldOffset(chHash);
                    const size_t offK = fieldOffset(chKey);
                    const std::int32_t stride = arrayElemSize(clsEnt);
                    if (offH >= 16 && offK >= 16 && stride > 0) {
                        const VisualElementDictInfo dictInfo{
                            fieldPtr, chEntries, chCount, stride, offH - 16, offK - 16, removeMethod
                        };
                        stateObj.pvVisualElementDicts.push_back(dictInfo);
                        const char* fName = getFieldName ? getFieldName(fieldPtr) : nullptr;
                        if (clsLabel && std::strcmp(clsLabel, "DofusCursor") == 0 && fName
                            && (std::strcmp(fName, "s_mouseEnterCursorMap") == 0
                                || std::strcmp(fName, "s_mouseLeaveCursorMap") == 0)
                            && stateObj.dofusCursorMapCount < stateObj.dofusCursorMaps.size()) {
                            stateObj.dofusCursorMaps[stateObj.dofusCursorMapCount++] = dictInfo;
                            if (stateObj.dofusCursorMapCount == 1)
                                detachedUi.tables.push_back({dictInfo, 0, true});
                        } else if (clsLabel && std::strcmp(clsLabel, symbols::Ui_VisualElementTrackerClass) == 0) {
                            // Resolve the value slot from the real generic entry. Tracker
                            // field names and the number of aliases vary by client build.
                            void* value = api.classGetFieldFromName(clsEnt, "value");
                            void* type = value ? viewApi.classFromType(optionsStateApi.getFieldType(value)) : nullptr;
                            const auto off = value ? fieldOffset(value) : 0;
                            const char* name = type ? api.classGetName(type) : nullptr;
                            if (name && std::strcmp(name, "List`1") == 0 && off >= 16
                                && off - 16 + sizeof(void*) <= static_cast<std::size_t>(stride))
                                detachedUi.tables.push_back({dictInfo, off - 16, false});
                        }
                    }
                }
            }
        }
    };

    // StatBoost<T>.s_playedCharacterService lives on the closed generic base class
    // (StatBoost<StatBoostUiBinding> and StatBoost<StatBoostMinimizedUiBinding>).
    for (const char* derivedName : {"StatBoostUI", "StatBoostMinimizedUI"}) {
        void* derived = FindClass("Core.UILogic.CharacterSheet", derivedName);
        void* base = (derived && api.classGetParent) ? api.classGetParent(derived) : nullptr;
        void* field = base ? api.classGetFieldFromName(base, "s_playedCharacterService") : nullptr;
        bool valid = false;
        if (field) {
            const int flags = optionsStateApi.fieldFlags(field);
            if ((flags & kFieldStaticFlag) && !(flags & kFieldConst)) {
                const void* type = optionsStateApi.getFieldType(field);
                void* fieldClass = type ? viewApi.classFromType(type) : nullptr;
                const bool isRef = fieldClass && !stateObj.isValueType(fieldClass);
                if (isRef) {
                    stateObj.classes.push_back(base);
                    stateObj.refs.push_back({field, fieldClass, false});
                    valid = true;
                }
            }
        }
        char msg[128]{};
        _snprintf_s(msg, sizeof(msg), _TRUNCATE, "statboost_static=%s derived=%s",
                    valid ? "ok" : "missing", derivedName);
        if (valid) LogVerbose(msg);
        else Log(msg);
    }

    // TradeUiHub (Ui_ViewHubClass) declares two static initonly list references:
    // a List<TradeUi> populated once in .cctor and only read afterwards, and a
    // List<AuctionHouseItemsList> whose contents are mutated as auction house buy cards
    // open and close. Isolate only List<AuctionHouseItemsList> so multi-account
    // auction cards do not collide while keeping List<TradeUi> shared across sessions.
    {
        void* clsTradeHub = FindClass("", symbols::Ui_ViewHubClass);
        void* clsAuctionItemsList = FindClass("Core.UILogic.TradeCenter.Buy", "AuctionHouseItemsList");
        void* field = hasElementClass
            ? FindTradeHubAuctionListField(clsTradeHub, clsAuctionItemsList, getElemClass)
            : nullptr;
        bool isolated = false;
        if (field) {
            const void* fieldType = optionsStateApi.getFieldType(field);
            void* clsField = fieldType ? viewApi.classFromType(fieldType) : nullptr;
            if (clsField) {
                stateObj.classes.push_back(clsTradeHub);
                StaticRefField entry{field, clsField, true};
                ResolveCollectionCounters(clsField, entry.countField, entry.freeCountField);
                if (entry.countField) {
                    entry.label = FormatFieldLabel(symbols::Ui_ViewHubClass, getFieldName ? getFieldName(field) : nullptr);
                }
                stateObj.refs.push_back(entry);
                isolated = true;
            }
        }
        char msg[128]{};
        _snprintf_s(msg, sizeof(msg), _TRUNCATE, "trade_hub_auction_list=%s", isolated ? "ok" : "missing");
        if (isolated) LogVerbose(msg);
        else Log(msg);
    }

    if (void* pqClass = FindClass("", symbols::Ui_VisualElementTrackerClass)) {
        if (void* activeVeField = api.classGetFieldFromName(pqClass, symbols::Ui_VisualElementTrackerActiveField)) {
            stateObj.classes.push_back(pqClass);
            stateObj.refs.push_back({activeVeField, nullptr, false});
            stateObj.activeElementField = activeVeField;
        }
        scanObservedStaticClass(pqClass, symbols::Ui_VisualElementTrackerClass, true);

        // Identify the sprite cache and pending loads by their types. Field names vary by build.
        if (infosDictOk && spriteClass) {
            void* pqCursor = nullptr;
            while (void* pqField = optionsStateApi.nextField(pqClass, &pqCursor)) {
                const int pqFieldFlags = optionsStateApi.fieldFlags(pqField);
                if (!(pqFieldFlags & kFieldStaticFlag) || (pqFieldFlags & kFieldConst)) continue;
                const void* typePq = optionsStateApi.getFieldType(pqField);
                void* clsPq = typePq ? viewApi.classFromType(typePq) : nullptr;
                if (!clsPq) continue;
                void* chEntries = api.classGetFieldFromName(clsPq, "_entries");
                void* chCount = api.classGetFieldFromName(clsPq, "_count");
                void* chFree = api.classGetFieldFromName(clsPq, "_freeCount");
                const void* removeMethod = viewApi.method(clsPq, "Remove", 1);
                void* clsTab = chEntries ? viewApi.classFromType(optionsStateApi.getFieldType(chEntries)) : nullptr;
                void* clsEnt = clsTab ? getElemClass(clsTab) : nullptr;
                void* chHash = clsEnt ? api.classGetFieldFromName(clsEnt, "hashCode") : nullptr;
                void* chKey = clsEnt ? api.classGetFieldFromName(clsEnt, "key") : nullptr;
                void* chVal = clsEnt ? api.classGetFieldFromName(clsEnt, "value") : nullptr;
                void* clsKey = chKey ? viewApi.classFromType(optionsStateApi.getFieldType(chKey)) : nullptr;
                void* clsVal = chVal ? viewApi.classFromType(optionsStateApi.getFieldType(chVal)) : nullptr;
                if (!chEntries || !chCount || !removeMethod || !clsEnt || !chHash || !chKey || !chVal
                    || !clsKey || clsVal != spriteClass || !stateObj.isValueType(clsKey)) {
                    continue;
                }
                const size_t offH = fieldOffset(chHash);
                const size_t offK = fieldOffset(chKey);
                const size_t offV = fieldOffset(chVal);
                const std::int32_t stride = arrayElemSize(clsEnt);
                std::uint32_t alignKey = 0;
                const std::int32_t szKey = stateObj.valueSize(clsKey, &alignKey);
                if (offH >= 16 && offK >= 16 && offV >= 16 && stride > 0 && szKey > 0 && szKey <= 32
                    && static_cast<std::int32_t>((offK - 16) + static_cast<size_t>(szKey)) <= stride
                    && static_cast<std::int32_t>((offV - 16) + sizeof(void*)) <= stride) {
                    stateObj.pvSpriteCache = {
                        pqField, chEntries, chCount, chFree, clsKey,
                        stride, szKey, offH - 16, offK - 16, offV - 16, 0, false, removeMethod
                    };
                    if (void* chItem1 = api.classGetFieldFromName(clsKey, "Item1")) {
                        const size_t offI1 = fieldOffset(chItem1);
                        if (offI1 >= 16 && static_cast<std::int32_t>((offI1 - 16) + sizeof(void*)) <= szKey) {
                            stateObj.pvSpriteCache.keyItem1Offset = offI1 - 16;
                            stateObj.pvSpriteCache.hasKeyItem1 = true;
                        }
                    }
                    break;
                }
            }
            if (stateObj.pvSpriteCache.fieldPtr && stateObj.pvSpriteCache.keyClass) {
                void* inFlightCursor = nullptr;
                while (void* pqField = optionsStateApi.nextField(pqClass, &inFlightCursor)) {
                    if (pqField == stateObj.pvSpriteCache.fieldPtr) continue;
                    const int pqFieldFlags = optionsStateApi.fieldFlags(pqField);
                    if (!(pqFieldFlags & kFieldStaticFlag) || (pqFieldFlags & kFieldConst)) continue;
                    const void* typePq = optionsStateApi.getFieldType(pqField);
                    void* clsPq = typePq ? viewApi.classFromType(typePq) : nullptr;
                    if (!clsPq) continue;
                    void* chEntries = api.classGetFieldFromName(clsPq, "_entries");
                    void* chCount = api.classGetFieldFromName(clsPq, "_count");
                    void* clsTab = chEntries ? viewApi.classFromType(optionsStateApi.getFieldType(chEntries)) : nullptr;
                    void* clsEnt = clsTab ? getElemClass(clsTab) : nullptr;
                    void* chHash = clsEnt ? api.classGetFieldFromName(clsEnt, "hashCode") : nullptr;
                    void* chKey = clsEnt ? api.classGetFieldFromName(clsEnt, "key") : nullptr;
                    void* clsKey = chKey ? viewApi.classFromType(optionsStateApi.getFieldType(chKey)) : nullptr;
                    if (!chEntries || !chCount || !clsEnt || !chHash || !chKey
                        || clsKey != stateObj.pvSpriteCache.keyClass) {
                        continue;
                    }
                    const size_t offH = fieldOffset(chHash);
                    const size_t offK = fieldOffset(chKey);
                    const std::int32_t stride = arrayElemSize(clsEnt);
                    if (offH >= 16 && offK >= 16 && stride > 0
                        && static_cast<std::int32_t>((offK - 16) + static_cast<size_t>(stateObj.pvSpriteCache.keySize)) <= stride) {
                        stateObj.pvInFlightSpriteDicts.push_back({
                            pqField, chEntries, chCount, stride, offH - 16, offK - 16
                        });
                    }
                }
            }
        }
    }

    // Include shared UI and asset caches in heap diagnostics and detached-key cleanup.
    scanObservedStaticClass(FindClass("Core.UILogic", "DofusCursor"), "DofusCursor", true);
    scanObservedStaticClass(FindClass("Core.UILogic.TradeCenter", "ItemDetails"), "ItemDetails", true);
    scanObservedStaticClass(FindClass("Core.UILogic.InfiniteDream", "MapRoomData"), "MapRoomData", true);
    scanObservedStaticClass(FindClass("Core.UILogic.Grimoire.AchievementItems", "AchievementItem"), "AchievementItem", true);
    scanObservedStaticClass(FindClass("", symbols::Ui_MapUiClass), symbols::Ui_MapUiClass, false);

    // Check UI trees and scene renderers before evicting cached sprites.
    if (infosDictOk && visualElementClass) {
        auto& insp = stateObj.spriteInspector;
        if (void* chChildren = api.classGetFieldFromName(visualElementClass, "m_Children")) {
            void* clsChildren = viewApi.classFromType(optionsStateApi.getFieldType(chChildren));
            void* chItems = clsChildren ? api.classGetFieldFromName(clsChildren, "_items") : nullptr;
            void* chSize = clsChildren ? api.classGetFieldFromName(clsChildren, "_size") : nullptr;
            if (chItems && chSize) {
                insp.veChildrenField = chChildren;
                insp.childrenItemsField = chItems;
                insp.childrenSizeField = chSize;
            }
        }
        if (void* chStyle = api.classGetFieldFromName(visualElementClass, "m_Style")) {
            void* clsComputed = viewApi.classFromType(optionsStateApi.getFieldType(chStyle));
            void* chVisualData = clsComputed ? api.classGetFieldFromName(clsComputed, "visualData") : nullptr;
            void* clsDataRef = chVisualData ? viewApi.classFromType(optionsStateApi.getFieldType(chVisualData)) : nullptr;
            void* chMRef = clsDataRef ? api.classGetFieldFromName(clsDataRef, "m_Ref") : nullptr;
            void* clsRefCounted = chMRef ? viewApi.classFromType(optionsStateApi.getFieldType(chMRef)) : nullptr;
            void* chRefVal = clsRefCounted ? api.classGetFieldFromName(clsRefCounted, "value") : nullptr;
            void* clsVisualData = chRefVal ? viewApi.classFromType(optionsStateApi.getFieldType(chRefVal)) : nullptr;
            void* chBg = clsVisualData ? api.classGetFieldFromName(clsVisualData, "backgroundImage") : nullptr;
            void* clsBg = chBg ? viewApi.classFromType(optionsStateApi.getFieldType(chBg)) : nullptr;
            void* chSprite = clsBg ? api.classGetFieldFromName(clsBg, "m_Sprite") : nullptr;
            if (chVisualData && chMRef && chRefVal && chBg && chSprite) {
                const size_t offStyle = fieldOffset(chStyle);
                const size_t offVd = fieldOffset(chVisualData);
                const size_t offMRef = fieldOffset(chMRef);
                const size_t offRefVal = fieldOffset(chRefVal);
                const size_t offBg = fieldOffset(chBg);
                const size_t offSp = fieldOffset(chSprite);
                if (offStyle >= 16 && offVd >= 16 && offMRef >= 16
                    && offRefVal >= 16 && offBg >= 16 && offSp >= 16) {
                    insp.veVisualDataRefOffset = offStyle + (offVd - 16) + (offMRef - 16);
                    insp.refVisualDataSpriteOffset = offRefVal + (offBg - 16) + (offSp - 16);
                    insp.directStyleReady = true;
                }
            }
        }
        if (void* chInline = api.classGetFieldFromName(visualElementClass, "inlineStyleAccess")) {
            void* clsInline = viewApi.classFromType(optionsStateApi.getFieldType(chInline));
            void* chManaged = clsInline ? api.classGetFieldFromName(clsInline, "m_ValuesManaged") : nullptr;
            void* clsList = chManaged ? viewApi.classFromType(optionsStateApi.getFieldType(chManaged)) : nullptr;
            void* chItems = clsList ? api.classGetFieldFromName(clsList, "_items") : nullptr;
            void* chSize = clsList ? api.classGetFieldFromName(clsList, "_size") : nullptr;
            void* clsTab = chItems ? viewApi.classFromType(optionsStateApi.getFieldType(chItems)) : nullptr;
            void* clsElem = clsTab ? getElemClass(clsTab) : nullptr;
            void* chVal = clsElem ? api.classGetFieldFromName(clsElem, "value") : nullptr;
            if (chItems && chSize && clsElem && chVal) {
                const size_t offV = fieldOffset(chVal);
                const std::int32_t stride = arrayElemSize(clsElem);
                if (offV >= 16 && stride > 0
                    && static_cast<std::int32_t>((offV - 16) + sizeof(void*)) <= stride) {
                    insp.veInlineStyleField = chInline;
                    insp.inlineValuesManagedField = chManaged;
                    insp.svmItemsField = chItems;
                    insp.svmSizeField = chSize;
                    insp.svmStride = stride;
                    insp.svmValueOffset = offV - 16;
                    insp.inlineStyleReady = true;
                }
            }
        }
        if (void* clsImg = FindClass("UnityEngine.UIElements", "Image")) {
            if (void* chImg = api.classGetFieldFromName(clsImg, "m_Image")) {
                insp.uiImageClass = clsImg;
                insp.uiImageSpriteField = chImg;
            }
        }
        if (void* clsSr = FindClass("UnityEngine", "SpriteRenderer")) {
            insp.spriteRendererType = UnityType(clsSr);
            BindMethod(clsSr, "get_sprite", 0, insp.spriteRendererSprite);
        }
    }

    char message[224]{};
    _snprintf_s(message, sizeof(message), _TRUNCATE,
                "statics=api_resolved classes=%zu refs=%zu vals=%zu ui_dicts=%zu sprite_cache=%d sprite_insp=%d addr_rel=%d",
                stateObj.classes.size(), stateObj.refs.size(), stateObj.vals.size(), stateObj.pvVisualElementDicts.size(),
                stateObj.pvSpriteCache.fieldPtr ? 1 : 0,
                (stateObj.spriteInspector.veChildrenField && stateObj.spriteInspector.directStyleReady
                    && stateObj.spriteInspector.inlineStyleReady) ? 1 : 0,
                mapApi.addrReleaseHandleMethod ? 1 : 0);
    LogVerbose(message);
    return !stateObj.classes.empty() && (!stateObj.refs.empty() || !stateObj.vals.empty());
}

void ReleaseGenericStatics(int s) {
    if (s < 0) {
        detachedUi.previous.clear();
        detachedUi.current.clear();
        detachedUi.table = detachedUi.slot = 0;
        detachedUi.nextPass = 0;
        if (activeGenericStaticsSession != 0 && genericStaticsRefs[0]) {
            SwitchGenericStatics(0);
        }
        for (auto& handle : genericStaticsRefs) {
            if (handle) viewApi.release(handle);
            handle = nullptr;
        }
        for (auto& v : genericStaticsApi.vals) {
            v.valList = {};
        }
        activeGenericStaticsSession = 0;
        unusedPvSpritesTracker.Reset();
        nextPvSpriteSweepMs = 0;
        return;
    }
    if (!IsSecondarySession(s)) return;
    if (activeGenericStaticsSession == s && genericStaticsRefs[0]) {
        SwitchGenericStatics(0);
    }
    if (genericStaticsRefs[s]) {
        viewApi.release(genericStaticsRefs[s]);
        genericStaticsRefs[s] = nullptr;
    }
    for (auto& v : genericStaticsApi.vals) {
        v.valList[s] = v.defaultValue;
    }
}

// Only evict keys attached to a session panel being permanently destroyed. Detached
// VisualElements (panel == nullptr) can belong to live ListView recycling pools (such as
// AuctionHouseBuy rows) or cached UIHub windows; removing them from UIUtils/ItemDetails
// tracking dictionaries without unregistering their Unity manipulators leaves stale
// Clickable handlers ahead of rebound ones (hijacking clicks via StopImmediatePropagation).
std::uint32_t PurgePanelVisualElementDicts(void* closedPanel) {
    if (!closedPanel || !genericStaticsApiReady || !uiApiReady
        || !uiApi.visualElementPanel || !worldApiReady || !pointerApiReady
        || genericStaticsApi.pvVisualElementDicts.empty()) {
        return 0;
    }
    std::uint32_t totalRemoved = 0;
    std::vector<void*> toRemove;
    for (const auto& d : genericStaticsApi.pvVisualElementDicts) {
        void* dict = nullptr;
        pointerApi.readStatic(d.fieldPtr, &dict);
        if (!dict) continue;
        void* entries = nullptr;
        int count = 0;
        api.fieldGetValue(dict, d.entriesField, &entries);
        api.fieldGetValue(dict, d.countField, &count);
        if (!entries || count <= 0) continue;
        const auto cap = worldApi.arrayLength(entries);
        const auto n = static_cast<std::uint32_t>(count) <= cap ? static_cast<std::uint32_t>(count) : cap;
        const char* base = static_cast<const char*>(entries) + worldApi.arrayHeaderBytes();
        const DictKeyLayout layout{static_cast<std::size_t>(d.entryStride), d.hashOffset, d.keyOffset};
        CollectDictKeysMatching(base, n, layout, toRemove, [&](void* key) {
            return uiApi.visualElementPanel(key, nullptr) == closedPanel;
        });
        for (void* key : toRemove) {
            void* args[1] = {key};
            void* exception = nullptr;
            pointerApi.invoke(d.removeMethod, dict, args, &exception);
            if (!exception) ++totalRemoved;
        }
    }
    return totalRemoved;
}

bool RemoveVisualKey(const VisualElementDictInfo& info, void* dict, void* key) {
    void* args[1] = {key};
    void* exception = nullptr;
    void* result = pointerApi.invoke(info.removeMethod, dict, args, &exception);
    const void* value = !exception && result && entityFactoryApiReady && entityFactoryApi.unbox
        ? entityFactoryApi.unbox(result) : nullptr;
    return DictionaryRemovalSucceeded(exception, value);
}

std::uint32_t PurgeDofusCursorHandlerMaps(void* element) {
    if (!element || !genericStaticsApiReady || !pointerApiReady
        || genericStaticsApi.dofusCursorMapCount == 0) {
        return 0;
    }
    std::uint32_t totalRemoved = 0;
    for (std::size_t i = 0; i < genericStaticsApi.dofusCursorMapCount; ++i) {
        const auto& d = genericStaticsApi.dofusCursorMaps[i];
        void* dict = nullptr;
        pointerApi.readStatic(d.fieldPtr, &dict);
        if (!dict) continue;
        int count = 0;
        api.fieldGetValue(dict, d.countField, &count);
        if (count <= 0) continue;
        if (RemoveVisualKey(d, dict, element)) ++totalRemoved;
    }
    return totalRemoved;
}

template<class Visit>
static void VisitVisualChildren(void* ve, Visit visit) {
    const auto& insp = genericStaticsApi.spriteInspector;
    if (!insp.veChildrenField || !insp.childrenItemsField || !insp.childrenSizeField) return;
    void* list = nullptr;
    api.fieldGetValue(ve, insp.veChildrenField, &list);
    if (!list) return;
    void* items = nullptr;
    int size = 0;
    api.fieldGetValue(list, insp.childrenItemsField, &items);
    api.fieldGetValue(list, insp.childrenSizeField, &size);
    if (!items || size <= 0) return;
    const auto cap = worldApi.arrayLength(items);
    auto** elems = FactoryReferenceSlots(items);
    for (std::uint32_t i = 0; i < static_cast<std::uint32_t>(size) && i < cap; ++i)
        if (elems[i]) visit(elems[i]);
}

void CaptureBuffChildren(void* container, CombatUiSnapshot& snapshot) {
    VisitVisualChildren(container, [&](void* child) { snapshot.Add(child); });
}

static void CaptureBindingRoots(void* owner, CombatUiSnapshot& snapshot, bool buffs) {
    void* cls = api.objectGetClass(owner);
    void* binding = cls ? api.classGetFieldFromName(cls, buffs ? "m_binding" : "m_uiBinding") : nullptr;
    if (!binding) return;
    void* type = viewApi.classFromType(optionsStateApi.getFieldType(binding));
    if (!type || !genericStaticsApi.isValueType(type)) return;
    std::uint32_t alignment = 0;
    const auto bytes = genericStaticsApi.valueSize(type, &alignment);
    if (bytes <= 0) return;
    // IL2CPP reports boxed offsets for the inline binding's fields. Read only
    // VisualElement references, including tiles moved out of the template root.
    constexpr std::size_t header = 2 * sizeof(void*);
    const auto start = optionsStateApi.fieldOffset(binding);
    if (start < header) return;
    auto capture = [&](void* field) {
        if (!field || (optionsStateApi.fieldFlags(field) & 0x0010)) return;
        void* member = viewApi.classFromType(optionsStateApi.getFieldType(field));
        if (!IsSubclassOf(member, worldApi.visualClass)) return;
        const auto offset = optionsStateApi.fieldOffset(field);
        if (offset < header || offset - header + sizeof(void*) > static_cast<std::size_t>(bytes)) return;
        void* element = nullptr;
        std::memcpy(&element, static_cast<const char*>(owner) + start + (offset - header), sizeof(element));
        if (!element || !IsVisualElement(element)) return;
        if (buffs) CaptureBuffChildren(element, snapshot);
        else snapshot.Add(element);
    };
    if (buffs) {
        // The binding outlives m_slots. Only the children of these reusable
        // containers belong to Clear, never the section labels or the root.
        for (const char* name : {"_ctr_myBuffSpellSlots", "_ctr_allyBuffSpellSlots", "_ctr_enemiesBuffSpellSlots",
                                 "_ctr_redTeamBuffSpellSlots", "_ctr_blueTeamBuffSpellSlots", "_ctr_otherBuffSpellSlots"})
            capture(api.classGetFieldFromName(type, name));
    } else {
        void* cursor = nullptr;
        while (void* field = optionsStateApi.nextField(type, &cursor)) capture(field);
    }
}

void CaptureCombatBinding(void* owner, CombatUiSnapshot& snapshot, bool buffs) {
    CaptureBindingRoots(owner, snapshot, buffs);
    snapshot.Expand([](void* node, auto add) { VisitVisualChildren(node, add); });
}

static std::uint32_t PurgeVisualKeys(void* const* nodes, std::size_t size) {
    if (!size) return 0;
    std::uint32_t removed = 0;
    for (const auto& d : genericStaticsApi.pvVisualElementDicts) {
        void* dict = nullptr;
        pointerApi.readStatic(d.fieldPtr, &dict);
        if (!dict) continue;
        int count = 0;
        api.fieldGetValue(dict, d.countField, &count);
        if (count <= 0) continue;
        for (std::size_t i = 0; i < size; ++i)
            if (RemoveVisualKey(d, dict, nodes[i])) ++removed;
    }
    return removed;
}

std::uint32_t PurgeDiscardedCombatElements(const CombatUiSnapshot& snapshot) {
    void* parentField = api.classGetFieldFromName(worldApi.visualClass, "m_PhysicalParent");
    if (!parentField) return 0;
    auto parent = [parentField](void* node) {
        void* value = nullptr;
        api.fieldGetValue(node, parentField, &value);
        return value;
    };
    auto panel = [](void* node) { return uiApi.visualElementPanel(node, nullptr); };
    decltype(snapshot.nodes) discarded;
    std::size_t count = 0;
    for (std::size_t i = 0; i < snapshot.count; ++i)
        if (snapshot.Discarded(snapshot.nodes[i], panel, parent)) discarded[count++] = snapshot.nodes[i];
    if (!count) return 0;
    // The tracker holds a separate strong reference outside its dictionaries.
    // Inactive sessions keep their copy in a managed array. Match identity only.
    const auto& state = genericStaticsApi;
    if (state.activeElementField && uiApi.writeStatic) {
        auto matches = [&](void* value) {
            return value && std::find(discarded.data(), discarded.data() + count, value) != discarded.data() + count;
        };
        void* current = nullptr;
        pointerApi.readStatic(state.activeElementField, &current);
        if (matches(current)) uiApi.writeStatic(state.activeElementField, nullptr);
        if (viewCompositionApiReady && viewCompositionApi.writeArrayElement) {
            for (std::size_t i = 0; i < state.refs.size(); ++i) {
                if (state.refs[i].fieldPtr != state.activeElementField) continue;
                for (void* handle : genericStaticsRefs) {
                    void* array = handle ? viewApi.target(handle) : nullptr;
                    if (!array || i >= worldApi.arrayLength(array)) continue;
                    void** slots = FactoryReferenceSlots(array);
                    if (matches(slots[i])) viewCompositionApi.writeArrayElement(array, &slots[i], nullptr);
                }
                break;
            }
        }
    }
    return PurgeVisualKeys(discarded.data(), count);
}

std::uint32_t PurgeVisualElementSubtreeFromDicts(void* rootNode, bool includeRoot) {
    constexpr std::size_t kMaxSubtreeNodes = 4096;
    if (!rootNode || !genericStaticsApiReady || !pointerApiReady || !worldApiReady
        || genericStaticsApi.pvVisualElementDicts.empty()) {
        return 0;
    }
    std::vector<void*> nodes;
    nodes.reserve(64);
    std::vector<void*> stackVec;
    stackVec.reserve(64);
    stackVec.push_back(rootNode);
    while (!stackVec.empty() && nodes.size() < kMaxSubtreeNodes) {
        void* ve = stackVec.back();
        stackVec.pop_back();
        if (!ve) continue;
        if (includeRoot || ve != rootNode) {
            nodes.push_back(ve);
        }
        VisitVisualChildren(ve, [&](void* child) { stackVec.push_back(child); });
    }
    return PurgeVisualKeys(nodes.data(), nodes.size());
}

std::uint32_t PurgePvSpriteCacheIfDue(std::uint64_t nowMs, bool immediate) {
    constexpr std::uint64_t kSweepIntervalMs = 60'000;
    constexpr std::uint64_t kSpriteGraceMs = 300'000;
    constexpr std::size_t kMaxEvictionsPerPass = 64;
    constexpr std::size_t kMaxImmediateEvictions = 512;
    constexpr std::size_t MAX_UI_NODES = 131'072;

    const auto& cache = genericStaticsApi.pvSpriteCache;
    const auto& insp = genericStaticsApi.spriteInspector;
    if (GetCurrentThreadId() != mainThread || !genericStaticsApiReady || !worldApiReady
        || !pointerApiReady || !entityFactoryApiReady || !entityFactoryApi.unbox
        || !cache.fieldPtr || !cache.removeMethod || !insp.veChildrenField || !insp.directStyleReady) {
        return 0;
    }
    const std::uint64_t nowTick = nowMs ? nowMs : GetTickCount64();
    if (!immediate) {
        if (nextPvSpriteSweepMs == 0) {
            nextPvSpriteSweepMs = nowTick + kSweepIntervalMs;
            return 0;
        }
        if (nowTick < nextPvSpriteSweepMs) return 0;
    }
    // Eviction drops the last cache key used to find the native resource.
    // Wait for a usable release path before consuming any eviction candidates.
    nextPvSpriteSweepMs = nowTick + kSweepIntervalMs;
    void* handleTable = nullptr;
    if (!AddressablesReleaseOwner(handleTable)) {
        ++uiCleanupTotals.spriteBlocked;
        return 0;
    }

    // Shrink the warm cache as account windows close.
    std::size_t activeSessions = 0;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (publishedSessions[s].load(std::memory_order_acquire) != nullptr) ++activeSessions;
    }
    if (activeSessions == 0) activeSessions = 1;
    const std::size_t warmFloor = (std::min)(static_cast<std::size_t>(192), activeSessions * 64);

    void* dict = nullptr;
    pointerApi.readStatic(cache.fieldPtr, &dict);
    if (!dict) return 0;
    void* entries = nullptr;
    int count = 0;
    int freeCount = 0;
    api.fieldGetValue(dict, cache.entriesField, &entries);
    api.fieldGetValue(dict, cache.countField, &count);
    if (cache.freeCountField) api.fieldGetValue(dict, cache.freeCountField, &freeCount);
    const int totalActive = count - freeCount;
    if (!entries || count <= 0 || totalActive <= static_cast<int>(warmFloor)) {
        unusedPvSpritesTracker.Reset();
        return 0;
    }

    std::vector<void*> documents;
    documents.reserve(MAX_SESSIONS);
    auto addDocument = [&](void* doc) {
        if (!doc || !IsInstanceAlive(doc, sessionApi.documentClass)) return;
        if (std::find(documents.begin(), documents.end(), doc) == documents.end()) {
            documents.push_back(doc);
        }
    };
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (const auto* session = publishedSessions[s].load(std::memory_order_acquire)) {
            addDocument(session->hostDocument);
            addDocument(session->secondaryDocument);
        }
        addDocument(bootstraps[s].hostDocument);
        addDocument(bootstraps[s].secondaryDocument);
    }
    if (documents.empty() && bootstrapApiReady && bootstrapApi.findObject && bootstrapApi.primaryUiTag) {
        void* rootObj = bootstrapApi.findObject(bootstrapApi.primaryUiTag(nullptr), nullptr);
        if (viewApi.isAlive(rootObj, nullptr)) {
            void* docType = UnityType(sessionApi.documentClass);
            if (docType) addDocument(bootstrapApi.getComponent(rootObj, docType, nullptr));
        }
    }
    if (documents.empty()) return 0;

    // Hidden UI elements and cached windows detached via RemoveFromHierarchy()
    // can still reference sprites on child elements (e.g. Tile.m_asset or
    // tx_breedSymbol) that are not direct keys in tracker dictionaries.
    std::vector<void*> usedSprites;
    usedSprites.reserve(512);
    std::size_t visitedNodes = 0;
    std::unordered_set<void*> visitedRoots;
    visitedRoots.reserve(documents.size() + 32);
    for (void* doc : documents) {
        void* rootNode = worldApi.documentRootElement(doc, nullptr);
        if (!rootNode || !visitedRoots.insert(rootNode).second) continue;
        if (!CollectUiTreeSprites(rootNode, insp, usedSprites, visitedNodes, MAX_UI_NODES)) {
            return 0;
        }
    }
    void* parentField = (worldApi.visualClass && api.classGetFieldFromName)
        ? api.classGetFieldFromName(worldApi.visualClass, "m_PhysicalParent") : nullptr;
    auto detachedRootOf = [&](void* node) -> void* {
        void* cur = node;
        if (!parentField) return cur;
        for (int depth = 0; depth < 64; ++depth) {
            void* parent = nullptr;
            api.fieldGetValue(cur, parentField, &parent);
            if (!parent || parent == cur) break;
            if (uiApiReady && uiApi.visualElementPanel && uiApi.visualElementPanel(parent, nullptr) != nullptr) {
                break;
            }
            cur = parent;
        }
        return cur;
    };
    for (const auto& d : genericStaticsApi.pvVisualElementDicts) {
        void* veDict = nullptr;
        pointerApi.readStatic(d.fieldPtr, &veDict);
        if (!veDict) continue;
        void* veEntries = nullptr;
        int veCount = 0;
        api.fieldGetValue(veDict, d.entriesField, &veEntries);
        api.fieldGetValue(veDict, d.countField, &veCount);
        if (!veEntries || veCount <= 0) continue;
        const auto cap = worldApi.arrayLength(veEntries);
        const auto n = static_cast<std::uint32_t>(veCount) <= cap ? static_cast<std::uint32_t>(veCount) : cap;
        const char* base = static_cast<const char*>(veEntries) + worldApi.arrayHeaderBytes();
        const auto stride = static_cast<std::size_t>(d.entryStride);
        for (std::uint32_t i = 0; i < n; ++i) {
            const char* elem = base + static_cast<std::size_t>(i) * stride;
            std::int32_t hashCode = -1;
            std::memcpy(&hashCode, elem + d.hashOffset, sizeof(hashCode));
            if (hashCode < 0) continue;
            void* ve = nullptr;
            std::memcpy(&ve, elem + d.keyOffset, sizeof(ve));
            if (!ve) continue;
            if (uiApiReady && uiApi.visualElementPanel && uiApi.visualElementPanel(ve, nullptr) != nullptr) {
                CollectVisualElementSprites(ve, insp, usedSprites);
                continue;
            }
            void* detachedRoot = detachedRootOf(ve);
            if (visitedRoots.insert(detachedRoot).second) {
                if (!CollectUiTreeSprites(detachedRoot, insp, usedSprites, visitedNodes, MAX_UI_NODES)) {
                    return 0;
                }
            }
        }
    }
    for (int s = 0; s < MAX_SESSIONS; ++s) {
        if (s == 0 || worlds[s].created) {
            CollectSceneSprites(sessionRenders[s].scene, insp, usedSprites);
        }
    }
    if (usedSprites.empty()) return 0;
    std::sort(usedSprites.begin(), usedSprites.end());
    usedSprites.erase(std::unique(usedSprites.begin(), usedSprites.end()), usedSprites.end());

    // Pending loads still own their cache entries.
    std::vector<std::wstring> inFlightKeys;
    if (cache.hasKeyItem1) {
        std::wstring tmp;
        for (const auto& inflight : genericStaticsApi.pvInFlightSpriteDicts) {
            void* infDict = nullptr;
            pointerApi.readStatic(inflight.fieldPtr, &infDict);
            if (!infDict) continue;
            void* infEntries = nullptr;
            int infCount = 0;
            api.fieldGetValue(infDict, inflight.entriesField, &infEntries);
            api.fieldGetValue(infDict, inflight.countField, &infCount);
            if (!infEntries || infCount <= 0) continue;
            const auto cap = worldApi.arrayLength(infEntries);
            const auto n = static_cast<std::uint32_t>(infCount) <= cap ? static_cast<std::uint32_t>(infCount) : cap;
            const char* base = static_cast<const char*>(infEntries) + worldApi.arrayHeaderBytes();
            const auto stride = static_cast<std::size_t>(inflight.entryStride);
            for (std::uint32_t i = 0; i < n; ++i) {
                const char* elem = base + static_cast<std::size_t>(i) * stride;
                std::int32_t hashCode = -1;
                std::memcpy(&hashCode, elem + inflight.hashOffset, sizeof(hashCode));
                if (hashCode < 0) continue;
                void* strPtr = nullptr;
                std::memcpy(&strPtr, elem + inflight.keyOffset + cache.keyItem1Offset, sizeof(strPtr));
                if (ReadIl2CppString(strPtr, tmp)) inFlightKeys.push_back(tmp);
            }
        }
        std::sort(inFlightKeys.begin(), inFlightKeys.end());
        inFlightKeys.erase(std::unique(inFlightKeys.begin(), inFlightKeys.end()), inFlightKeys.end());
    }

    // Multiple cache keys can refer to the same sprite.
    struct CandidateSpriteEntry {
        alignas(8) std::uint8_t keyVal[32]{};
        void* sprite = nullptr;
    };
    const auto cap = worldApi.arrayLength(entries);
    const auto n = static_cast<std::uint32_t>(count) <= cap ? static_cast<std::uint32_t>(count) : cap;
    const char* base = static_cast<const char*>(entries) + worldApi.arrayHeaderBytes();
    const auto stride = static_cast<std::size_t>(cache.entryStride);

    std::vector<void*> allCachedSprites;
    allCachedSprites.reserve(n);
    std::vector<CandidateSpriteEntry> candidates;
    std::vector<void*> unusedSprites;
    std::wstring tmpKey;
    for (std::uint32_t i = 0; i < n; ++i) {
        const char* elem = base + static_cast<std::size_t>(i) * stride;
        std::int32_t hashCode = -1;
        std::memcpy(&hashCode, elem + cache.hashOffset, sizeof(hashCode));
        if (hashCode < 0) continue;
        void* sprite = nullptr;
        std::memcpy(&sprite, elem + cache.valueOffset, sizeof(sprite));
        if (!sprite) continue;
        allCachedSprites.push_back(sprite);
        if (std::binary_search(usedSprites.begin(), usedSprites.end(), sprite)) continue;
        if (!inFlightKeys.empty() && cache.hasKeyItem1) {
            void* strPtr = nullptr;
            std::memcpy(&strPtr, elem + cache.keyOffset + cache.keyItem1Offset, sizeof(strPtr));
            if (ReadIl2CppString(strPtr, tmpKey)
                && std::binary_search(inFlightKeys.begin(), inFlightKeys.end(), tmpKey)) {
                continue;
            }
        }
        CandidateSpriteEntry cand{};
        std::memcpy(cand.keyVal, elem + cache.keyOffset, static_cast<std::size_t>(cache.keySize));
        cand.sprite = sprite;
        candidates.push_back(cand);
        unusedSprites.push_back(sprite);
    }

    std::vector<void*> toEvict;
    unusedPvSpritesTracker.ObserveAndSelectExpired(
        unusedSprites, static_cast<std::size_t>(totalActive), warmFloor,
        nowTick, immediate ? 0ULL : kSpriteGraceMs,
        immediate ? kMaxImmediateEvictions : kMaxEvictionsPerPass, toEvict);
    if (toEvict.empty()) return 0;

    std::sort(allCachedSprites.begin(), allCachedSprites.end());
    std::vector<std::pair<void*, std::uint32_t>> countBySprite;
    for (void* sp : allCachedSprites) {
        if (!countBySprite.empty() && countBySprite.back().first == sp) {
            ++countBySprite.back().second;
        } else {
            countBySprite.push_back({sp, 1u});
        }
    }

    std::uint32_t removedCount = 0;
    std::uint32_t releasedCount = 0;
    for (auto& cand : candidates) {
        if (!std::binary_search(toEvict.begin(), toEvict.end(), cand.sprite)) continue;
        auto it = std::lower_bound(countBySprite.begin(), countBySprite.end(), cand.sprite,
            [](const auto& pair, void* target) { return pair.first < target; });
        if (it == countBySprite.end() || it->first != cand.sprite || !it->second) continue;
        SpriteHandle handle;
        if (it->second == 1 && !FindSpriteHandle(cand.sprite, handle)) {
            ++uiCleanupTotals.spriteBlocked;
            continue;
        }
        void* args[1] = {cand.keyVal};
        void* exception = nullptr;
        void* resObj = pointerApi.invoke(cache.removeMethod, dict, args, &exception);
        bool deletedFlag = false;
        if (!exception && resObj) {
            if (const void* unboxed = entityFactoryApi.unbox(resObj)) {
                deletedFlag = (*static_cast<const std::uint8_t*>(unboxed) != 0);
            }
        }
        if (!deletedFlag) continue;
        ++removedCount;
        if (--it->second == 0) {
            if (handle.Release()) ++releasedCount;
            else ++uiCleanupTotals.spriteBlocked;
        }
    }

    if (removedCount > 0) {
        uiCleanupTotals.spriteKeys += removedCount;
        uiCleanupTotals.spriteReleases += releasedCount;
        char msg[160]{};
        _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                    "ui_cache=sprites_purged removed=%u released=%u remaining=%d tracked=%zu active=%zu",
                    removedCount, releasedCount, totalActive - static_cast<int>(removedCount),
                    unusedPvSpritesTracker.TrackedCount(), usedSprites.size());
        LogVerbose(msg);
    }
    return removedCount;
}

bool PrepareGenericStatics(int s) {
    if (!IsSecondarySession(s)) return false;
    if (genericStaticsRefs[s]) return true;
    if (!genericStaticsApiReady || !viewCompositionApiReady || !entityFactoryApiReady) return false;
    auto& stateObj = genericStaticsApi;
    const size_t refCount = stateObj.refs.size() > 0 ? stateObj.refs.size() : 1;
    if (!genericStaticsRefs[0]) {
        for (void* clsPtr : stateObj.classes) {
            pointerApi.initClass(clsPtr);
        }
        void* hostArray = viewCompositionApi.allocArray(entityFactoryApi.objectClass, refCount);
        genericStaticsRefs[0] = hostArray ? viewApi.keep(hostArray, false) : nullptr;
        if (!genericStaticsRefs[0]) return false;
        // Preserve static constructor defaults, including sentinel values, for each new session.
        for (auto& v : stateObj.vals) {
            v.defaultValue = {};
            pointerApi.readStatic(v.fieldPtr, v.defaultValue.data());
            v.valList[0] = v.defaultValue;
        }
        activeGenericStaticsSession = 0;
    }
    void* sessionArray = viewCompositionApi.allocArray(entityFactoryApi.objectClass, refCount);
    genericStaticsRefs[s] = sessionArray ? viewApi.keep(sessionArray, false) : nullptr;
    if (!genericStaticsRefs[s]) return false;

    void** refsS = FactoryReferenceSlots(sessionArray);
    // While another view is active, the host's collection references live in its saved slot.
    void** refsA = activeGenericStaticsSession != 0
        ? FactoryReferenceSlots(viewApi.target(genericStaticsRefs[0])) : nullptr;
    size_t ctorCount = 0;
    for (size_t i = 0; i < stateObj.refs.size(); ++i) {
        const auto& entryItem = stateObj.refs[i];
        void* hostValue = nullptr;
        if (refsA) {
            hostValue = refsA[i];
        } else {
            pointerApi.readStatic(entryItem.fieldPtr, &hostValue);
        }
        const bool shouldAllocate = entryItem.allocForSecondary
            || (hostValue != nullptr && IsConstructibleCollection(entryItem.typeClass));
        if (!shouldAllocate) continue;
        const void* ctor = entryItem.typeClass ? viewApi.method(entryItem.typeClass, ".ctor", 0) : nullptr;
        void* objPtr = ctor ? pointerApi.allocObject(entryItem.typeClass) : nullptr;
        void* exception = nullptr;
        if (objPtr) pointerApi.invoke(ctor, objPtr, nullptr, &exception);
        if (!objPtr || exception) {
            ReleaseGenericStatics(s);
            char errMsg[128]{};
            _snprintf_s(errMsg, sizeof(errMsg), _TRUNCATE,
                        "statics=collection_init_failed session=%c field=%s",
                        SessionLetter(s), entryItem.label[0] ? entryItem.label.data() : "?");
            Log(errMsg);
            return false;
        }
        viewCompositionApi.writeArrayElement(sessionArray, &refsS[i], objPtr);
        ++ctorCount;
        if (entryItem.seedActionBarLines && !SeedActionBarLines(entryItem.typeClass, objPtr)) {
            ReleaseGenericStatics(s);
            static bool reported = false;
            if (!reported) {
                reported = true;
                Log("statics=action_bar_lines_init_failed");
            }
            return false;
        }
    }
    for (auto& v : stateObj.vals) {
        v.valList[s] = v.defaultValue;
    }
    char message[160]{};
    _snprintf_s(message, sizeof(message), _TRUNCATE,
                "statics=session_isolated session=%c refs=%zu vals=%zu ctors=%zu",
                SessionLetter(s), stateObj.refs.size(), stateObj.vals.size(), ctorCount);
    LogVerbose(message);
    return true;
}

void SwitchGenericStatics(int accountSlot) {
    if (!IsValidSession(accountSlot) || !genericStaticsRefs[0] || !genericStaticsRefs[accountSlot]
        || accountSlot == activeGenericStaticsSession) return;
    auto& stateObj = genericStaticsApi;
    void* exitArray = viewApi.target(genericStaticsRefs[activeGenericStaticsSession]);
    void** outRefs = FactoryReferenceSlots(exitArray);
    void** inRefs = FactoryReferenceSlots(viewApi.target(genericStaticsRefs[accountSlot]));
    for (size_t i = 0; i < stateObj.refs.size(); ++i) {
        void* fieldPtr = stateObj.refs[i].fieldPtr;
        void* fieldVal = nullptr;
        pointerApi.readStatic(fieldPtr, &fieldVal);
        // Avoid crossing the Unity API for identical references, including shared nulls.
        if (outRefs[i] != fieldVal) {
            viewCompositionApi.writeArrayElement(exitArray, &outRefs[i], fieldVal);
        }
        if (inRefs[i] != fieldVal) {
            uiApi.writeStatic(fieldPtr, inRefs[i]);
        }
    }
    for (auto& v : stateObj.vals) {
        auto& output = v.valList[activeGenericStaticsSession];
        pointerApi.readStatic(v.fieldPtr, output.data());
        if (output == v.valList[accountSlot]) continue;
        auto scratchBuf = v.valList[accountSlot];
        uiApi.writeStatic(v.fieldPtr, scratchBuf.data());
    }
    activeGenericStaticsSession = accountSlot;
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
