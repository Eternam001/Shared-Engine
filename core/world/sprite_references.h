#pragma once

#include "map_state.h"
#include "sessions/options_state.h"
#include "presentation/view_state.h"
#include <algorithm>
#include <cstring>
#include <cwchar>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE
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
#endif

} // namespace shared_engine
