#include "map_state.h"
#include "sessions/ui_state.h"
#include "sessions/detached_ui.h"
#include "sessions/options_state.h"
#include "presentation/view_state.h"
#include "world_state.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

namespace {

// Inspect valid handles only. Reference counts belong to the operation, not
// the native allocation. Neither addresses nor resource names enter the log.
struct SpriteReferences {
    std::uint64_t total{}, itemRefs{}, mapRefs{};
    int observed{}, skipped{}, peak{}, items{}, maps{};
    void* opType{};
    void* version{};
    void* references{};
    void* location{};
    void* locationType{};
    void* internalId{};

    static void* TypedField(void* type, const char* name, const char* expected) {
        void* field = type ? api.classGetFieldFromName(type, name) : nullptr;
        if (!field || (optionsStateApi.fieldFlags(field) & 0x10)) return nullptr;
        void* declared = viewApi.classFromType(optionsStateApi.getFieldType(field));
        const char* actual = declared ? api.classGetName(declared) : nullptr;
        return actual && std::strcmp(actual, expected) == 0 ? field : nullptr;
    }

    void Observe(const char* entry, std::size_t stride) {
        ++skipped;
        if (!mapApi.spriteOperationOffset || !mapApi.spriteVersionOffset
            || mapApi.spriteOperationOffset + sizeof(void*) > stride
            || mapApi.spriteVersionOffset + sizeof(int) > stride
            || !optionsStateApiReady || !viewApiReady) return;
        void* op = nullptr;
        int expected = 0;
        std::memcpy(&op, entry + mapApi.spriteOperationOffset, sizeof(op));
        std::memcpy(&expected, entry + mapApi.spriteVersionOffset, sizeof(expected));
        if (!op) return;
        void* type = api.objectGetClass(op);
        if (type != opType) {
            opType = type;
            version = TypedField(type, "m_Version", "Int32");
            references = TypedField(type, "m_referenceCount", "Int32");
            location = TypedField(type, "m_Location", "IResourceLocation");
        }
        if (!references || !version) return;
        int current = 0, count = 0;
        api.fieldGetValue(op, version, &current);
        if (current != expected) return;
        api.fieldGetValue(op, references, &count);
        if (count <= 0) return;
        --skipped;
        ++observed;
        total += count;
        peak = (std::max)(peak, count);
        if (!location) return;
        void* loc = nullptr;
        api.fieldGetValue(op, location, &loc);
        if (!loc) return;
        type = api.objectGetClass(loc);
        if (type != locationType) {
            locationType = type;
            internalId = TypedField(type, "<InternalId>k__BackingField", "String");
        }
        if (!internalId) return;
        void* id = nullptr;
        api.fieldGetValue(loc, internalId, &id);
        if (!id) return;
        const int length = api.stringLength(id);
        const auto* path = api.stringChars(id);
        auto starts = [&](const wchar_t* prefix) {
            const auto size = std::wcslen(prefix);
            return path && length >= static_cast<int>(size) && _wcsnicmp(path, prefix, size) == 0;
        };
        if (starts(L"assets/builtassets/items/1x/")) { ++items; itemRefs += count; }
        if (starts(L"assets/builtassets/textures/gfx/")) { ++maps; mapRefs += count; }
    }
};

int CountIl2CppDict(void* dict, void* countField, void* freeCountField) {
    if (!dict || !countField) return -1;
    int count = 0;
    int freeCount = 0;
    api.fieldGetValue(dict, countField, &count);
    if (freeCountField) api.fieldGetValue(dict, freeCountField, &freeCount);
    const int live = count - freeCount;
    return live >= 0 ? live : 0;
}

} // namespace

void FormatAssetMemoryDiagnostic(char* buffer, std::size_t byteSize) {
    if (!buffer || byteSize == 0) return;
    buffer[0] = '\0';
    int d0Tot = -1, d0Num = -1, d1Tot = -1, d1Num = -1, d2Tot = -1, d2Num = -1;
    int fhod = -1, fhny = -1;
    if (mapApiReady && worldApiReady && pointerApiReady) {
        if (mapApi.uuDglbField && mapApi.dglbEntriesField && mapApi.dglbCountField
            && mapApi.uuMapEntriesField && mapApi.uuMapCountField
            && mapApi.dglbEntryStride > 0 && mapApi.uuMapEntryStride > 0) {
            void* dglb = nullptr;
            pointerApi.readStatic(mapApi.uuDglbField, &dglb);
            if (dglb) {
                void* entries = nullptr;
                int count = 0;
                api.fieldGetValue(dglb, mapApi.dglbEntriesField, &entries);
                api.fieldGetValue(dglb, mapApi.dglbCountField, &count);
                if (entries && count > 0) {
                    const auto cap = worldApi.arrayLength(entries);
                    const auto n = static_cast<std::uint32_t>(count) <= cap ? static_cast<std::uint32_t>(count) : cap;
                    const char* base = static_cast<const char*>(entries) + worldApi.arrayHeaderBytes();
                    const auto stride = static_cast<std::size_t>(mapApi.dglbEntryStride);
                    for (std::uint32_t i = 0; i < n; ++i) {
                        const char* elem = base + i * stride;
                        std::int32_t hashCode = -1;
                        std::int32_t key = -1;
                        void* bundleDict = nullptr;
                        std::memcpy(&hashCode, elem + mapApi.dglbHashOffset, sizeof(hashCode));
                        if (hashCode < 0) continue;
                        std::memcpy(&key, elem + mapApi.dglbKeyOffset, sizeof(key));
                        if (key < 0 || key > 2) continue;
                        std::memcpy(&bundleDict, elem + mapApi.dglbValueOffset, sizeof(bundleDict));
                        if (!bundleDict) continue;
                        void* mapEntries = nullptr;
                        int mapCount = 0;
                        api.fieldGetValue(bundleDict, mapApi.uuMapEntriesField, &mapEntries);
                        api.fieldGetValue(bundleDict, mapApi.uuMapCountField, &mapCount);
                        int tot = 0, num = 0;
                        if (mapEntries && mapCount > 0) {
                            const auto mcap = worldApi.arrayLength(mapEntries);
                            const auto mn = static_cast<std::uint32_t>(mapCount) <= mcap ? static_cast<std::uint32_t>(mapCount) : mcap;
                            const char* mbase = static_cast<const char*>(mapEntries) + worldApi.arrayHeaderBytes();
                            const auto mstride = static_cast<std::size_t>(mapApi.uuMapEntryStride);
                            for (std::uint32_t j = 0; j < mn; ++j) {
                                const char* melem = mbase + j * mstride;
                                std::int32_t mhash = -1;
                                std::memcpy(&mhash, melem + mapApi.uuMapHashOffset, sizeof(mhash));
                                if (mhash < 0) continue;
                                ++tot;
                                void* keyString = nullptr;
                                std::memcpy(&keyString, melem + mapApi.uuMapKeyOffset, sizeof(keyString));
                                std::int64_t mapId = 0;
                                if (ParseIl2CppMapId(keyString, mapId)) ++num;
                            }
                        }
                        if (key == 0) { d0Tot = tot; d0Num = num; }
                        else if (key == 1) { d1Tot = tot; d1Num = num; }
                        else if (key == 2) { d2Tot = tot; d2Num = num; }
                    }
                }
            }
        }
        if (mapApi.mhyFhodField) {
            void* dict = nullptr;
            pointerApi.readStatic(mapApi.mhyFhodField, &dict);
            fhod = CountIl2CppDict(dict, mapApi.mhyFhodCountField, mapApi.mhyFhodFreeCountField);
        }
        if (mapApi.mhyFhnyField) {
            void* dict = nullptr;
            pointerApi.readStatic(mapApi.mhyFhnyField, &dict);
            fhny = CountIl2CppDict(dict, mapApi.mhyFhnyCountField, mapApi.mhyFhnyFreeCountField);
        }
    }
    unsigned totalRoots = 0;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (worlds[s].created) totalRoots += worlds[s].lastSecondaryRoots;
    }
    _snprintf_s(buffer, byteSize, _TRUNCATE,
        "  MEM_DIAG uu=(d0=%d/%d d1=%d/%d d2=%d/%d def=%zu freed=%u d0freed=%u) mhy=(fhod=%d fhny=%d def=%zu freed=%u excess=%u) "
        "tex=(def=%zu freed=%u) roots=%u",
        d0Tot, d0Num, d1Tot, d1Num, d2Tot, d2Num, deferredUuMaps.size(), totalDeferredUuReleased,
        totalPreloadD0UuReleased,
        fhod, fhny, deferredAnimatedAssets.size(), totalDeferredMhyReleased, totalExcessMhyReleased,
        deferredMapTextures.size(), totalDeferredTexReleased, totalRoots);
}

void FormatUiMemoryDiagnostic(char* buffer, std::size_t byteSize) {
    if (!buffer || !byteSize) return;
    buffer[0] = '\0';
    if (!genericStaticsApiReady || !worldApiReady || !pointerApiReady || !uiApiReady
        || !uiApi.visualElementPanel || !genericStaticsApi.dofusCursorMapCount) return;

    // Sample one cursor dictionary, not both sides of each enter/leave pair.
    // Detached entries include valid pools. Observe them without evicting them.
    const auto& d = genericStaticsApi.dofusCursorMaps[0];
    if (d.entryStride <= 0 || d.hashOffset + sizeof(int) > static_cast<std::size_t>(d.entryStride)
        || d.keyOffset + sizeof(void*) > static_cast<std::size_t>(d.entryStride)) return;
    void* dict = nullptr;
    pointerApi.readStatic(d.fieldPtr, &dict);
    if (!dict) return;
    void* entries = nullptr;
    int count = 0;
    api.fieldGetValue(dict, d.entriesField, &entries);
    api.fieldGetValue(dict, d.countField, &count);
    if (!entries || count < 0) return;
    const auto extent = (std::min)(worldApi.arrayLength(entries), static_cast<std::uint32_t>(count));
    const auto limit = (std::min)(extent, 8192u);
    const char* base = static_cast<const char*>(entries) + worldApi.arrayHeaderBytes();
    ManagedTypeHistogram<32, 6> types{};
    unsigned detached = 0, attached = 0;
    for (unsigned i = 0; i < limit; ++i) {
        const char* entry = base + static_cast<std::size_t>(i) * d.entryStride;
        int hash = -1;
        std::memcpy(&hash, entry + d.hashOffset, sizeof(hash));
        if (hash < 0) continue;
        void* key = nullptr;
        std::memcpy(&key, entry + d.keyOffset, sizeof(key));
        if (!key) continue;
        if (uiApi.visualElementPanel(key, nullptr)) {
            ++attached;
        } else {
            ++detached;
            void* cls = api.objectGetClass(key);
            types.Add(cls ? api.classGetName(cls) : "?");
        }
    }
    char names[256]{};
    types.FormatTop(names, sizeof(names));
    const auto& totals = uiCleanupTotals;
    const auto& sweep = detachedUiTotals;
    _snprintf_s(buffer, byteSize, _TRUNCATE,
        "  MEM_UI attached=%u detached=%u skipped_slots=%u cursor_removed=%llu fighter_removed=%llu "
        "buff_removed=%llu truncated=%llu sprite_keys=%llu sprite_releases=%llu sprite_blocked=%llu "
        "loot=%llu challenges=%llu objectives=%llu markers=%llu passes=%llu overflow=%llu errors=%llu detached_types=%s",
        attached, detached, extent - limit, totals.cursorKeys, totals.fighterKeys, totals.buffKeys,
        totals.truncatedSnapshots, totals.spriteKeys, totals.spriteReleases, totals.spriteBlocked,
        sweep.loot, sweep.challenges, sweep.objectives, sweep.markers, sweep.passes, sweep.overflow, sweep.errors, names);
}

void FormatManagedHeapDiagnostic(char* buffer, std::size_t byteSize, char* spriteBuffer, std::size_t spriteBytes) {
    if (spriteBuffer && spriteBytes) spriteBuffer[0] = '\0';
    if (!buffer || byteSize == 0) return;
    buffer[0] = '\0';
    int res2h = -1, opCache = -1, instOps = -1, scenes = -1, defCb = -1;
    ManagedTypeHistogram<64, 6> resTypes{};
    SpriteReferences sprites{};
    if (mapApiReady && pointerApiReady && mapApi.addrInstanceField) {
        void* addrImpl = nullptr;
        pointerApi.readStatic(mapApi.addrInstanceField, &addrImpl);
        if (addrImpl) {
            if (mapApi.addrRes2HandleField && mapApi.addrRes2HandleCountField) {
                void* dict = nullptr;
                api.fieldGetValue(addrImpl, mapApi.addrRes2HandleField, &dict);
                res2h = CountIl2CppDict(dict, mapApi.addrRes2HandleCountField, mapApi.addrRes2HandleFreeField);
                if (dict && worldApiReady && mapApi.addrRes2HandleEntriesField && mapApi.res2HandleEntryStride > 0) {
                    void* entries = nullptr;
                    int count = 0;
                    api.fieldGetValue(dict, mapApi.addrRes2HandleEntriesField, &entries);
                    api.fieldGetValue(dict, mapApi.addrRes2HandleCountField, &count);
                    if (entries && count > 0) {
                        const auto cap = worldApi.arrayLength(entries);
                        const auto n = (std::min)(static_cast<std::uint32_t>(count), (std::min)(cap, 32768u));
                        const char* base = static_cast<const char*>(entries) + worldApi.arrayHeaderBytes();
                        const auto stride = static_cast<std::size_t>(mapApi.res2HandleEntryStride);
                        for (std::uint32_t i = 0; i < n; ++i) {
                            const char* elem = base + i * stride;
                            std::int32_t hashCode = -1;
                            std::memcpy(&hashCode, elem + mapApi.res2HandleHashOffset, sizeof(hashCode));
                            if (hashCode < 0) continue;
                            void* obj = nullptr;
                            std::memcpy(&obj, elem + mapApi.res2HandleKeyOffset, sizeof(obj));
                            if (!obj) continue;
                            void* cls = api.objectGetClass(obj);
                            const char* type = cls ? api.classGetName(cls) : nullptr;
                            resTypes.Add(type ? type : "?");
                            if (spriteBuffer && spriteBytes && type && std::strcmp(type, "Sprite") == 0)
                                sprites.Observe(elem, stride);
                        }
                    }
                }
            }
            if (mapApi.addrSceneInstField && mapApi.addrSceneInstCountField) {
                void* set = nullptr;
                api.fieldGetValue(addrImpl, mapApi.addrSceneInstField, &set);
                scenes = CountIl2CppDict(set, mapApi.addrSceneInstCountField, nullptr);
            }
            if (mapApi.addrRmField) {
                void* rm = nullptr;
                api.fieldGetValue(addrImpl, mapApi.addrRmField, &rm);
                if (rm) {
                    if (mapApi.rmOpCacheField && mapApi.rmOpCacheCountField) {
                        void* dict = nullptr;
                        api.fieldGetValue(rm, mapApi.rmOpCacheField, &dict);
                        opCache = CountIl2CppDict(dict, mapApi.rmOpCacheCountField, mapApi.rmOpCacheFreeField);
                    }
                    if (mapApi.rmInstOpsField && mapApi.rmInstOpsCountField) {
                        void* set = nullptr;
                        api.fieldGetValue(rm, mapApi.rmInstOpsField, &set);
                        instOps = CountIl2CppDict(set, mapApi.rmInstOpsCountField, nullptr);
                    }
                    if (mapApi.rmDefCbField && mapApi.rmDefCbSizeField) {
                        void* list = nullptr;
                        api.fieldGetValue(rm, mapApi.rmDefCbField, &list);
                        defCb = CountIl2CppDict(list, mapApi.rmDefCbSizeField, nullptr);
                    }
                }
            }
        }
    }

    TopManagedCollections<6> topStatic{};
    if (genericStaticsApiReady && worldApiReady && pointerApiReady) {
        const auto& stateObj = genericStaticsApi;
        std::array<void**, MAX_SESSIONS> arraysList{};
        for (int s = 0; s < MAX_SESSIONS; ++s) {
            if (genericStaticsRefs[s]) {
                if (void* tab = viewApi.target(genericStaticsRefs[s])) {
                    arraysList[s] = reinterpret_cast<void**>(static_cast<char*>(tab) + worldApi.arrayHeaderBytes());
                }
            }
        }
        for (std::size_t i = 0; i < stateObj.refs.size(); ++i) {
            const auto& ref = stateObj.refs[i];
            if (!ref.countField || ref.label[0] == '\0') continue;
            std::int64_t total = 0;
            std::int64_t maxSingle = 0;
            bool observed = false;
            if (arraysList[0]) {
                for (int s = 0; s < MAX_SESSIONS; ++s) {
                    if (!arraysList[s]) continue;
                    void* col = nullptr;
                    if (s == activeGenericStaticsSession) {
                        pointerApi.readStatic(ref.fieldPtr, &col);
                    } else {
                        col = arraysList[s][i];
                    }
                    const int n = CountIl2CppDict(col, ref.countField, ref.freeCountField);
                    if (n >= 0) {
                        observed = true;
                        total += n;
                        if (n > maxSingle) maxSingle = n;
                    }
                }
            } else {
                void* col = nullptr;
                pointerApi.readStatic(ref.fieldPtr, &col);
                const int n = CountIl2CppDict(col, ref.countField, ref.freeCountField);
                if (n >= 0) {
                    observed = true;
                    total = maxSingle = n;
                }
            }
            if (observed) topStatic.Observe(ref.label.data(), total, maxSingle);
        }
        for (const auto& glob : stateObj.observedGlobals) {
            if (!glob.fieldPtr || !glob.countField || glob.label[0] == '\0') continue;
            void* col = nullptr;
            pointerApi.readStatic(glob.fieldPtr, &col);
            const int n = CountIl2CppDict(col, glob.countField, glob.freeCountField);
            if (n >= 0) topStatic.Observe(glob.label.data(), n, n);
        }
    }

    char topBuf[384]{};
    topStatic.FormatTop(topBuf, sizeof(topBuf));
    char typesBuf[256]{};
    resTypes.FormatTop(typesBuf, sizeof(typesBuf));
    if (spriteBuffer && spriteBytes && (sprites.observed || sprites.skipped)) {
        _snprintf_s(spriteBuffer, spriteBytes, _TRUNCATE,
            "  MEM_SPRITES observed=%d skipped=%d refs=%llu peak=%d items_1x=%d item_refs=%llu gfx=%d gfx_refs=%llu",
            sprites.observed, sprites.skipped, sprites.total, sprites.peak, sprites.items, sprites.itemRefs,
            sprites.maps, sprites.mapRefs);
    }
    _snprintf_s(buffer, byteSize, _TRUNCATE,
        "  MEM_HEAP addr=(res2h=%d opCache=%d instOps=%d scenes=%d defCb=%d) ent_wait=%zu "
        "static=(n=%zu sum=%lld top=%s) resTypes=%s",
        res2h, opCache, instOps, scenes, defCb, pendingEntities.size(),
        topStatic.Tracked(), static_cast<long long>(topStatic.SumAll()), topBuf, typesBuf);
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
