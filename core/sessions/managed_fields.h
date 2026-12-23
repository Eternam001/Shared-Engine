#pragma once

#include "options_state.h"
#include "ui_state.h"
#include "presentation/view_state.h"
#include "world/world_state.h"
#include <cstring>

namespace shared_engine::managed_fields {

#ifdef DOFUS_SHARED_ENGINE
inline bool Named(void* type, const char* expected) {
    const char* name = type ? api.classGetName(type) : nullptr;
    return name && std::strcmp(name, expected) == 0;
}

inline bool Is(void* object, const char* expected) {
    return object && Named(api.objectGetClass(object), expected);
}

inline void* FieldType(void* field) {
    if (!field || (optionsStateApi.fieldFlags(field) & 0x0010)) return nullptr;
    const auto type = optionsStateApi.getFieldType(field);
    return type ? viewApi.classFromType(type) : nullptr;
}

inline void* Field(void* object, const char* name) {
    return object ? api.classGetFieldFromName(api.objectGetClass(object), name) : nullptr;
}

inline bool ReadRef(void* object, const char* name, void*& out) {
    void* field = Field(object, name);
    void* type = FieldType(field);
    if (!type || genericStaticsApi.isValueType(type)) return false;
    out = nullptr;
    api.fieldGetValue(object, field, &out);
    return true;
}

inline void* Ref(void* object, const char* name) {
    void* result = nullptr;
    return ReadRef(object, name, result) ? result : nullptr;
}

// Reject unknown element types before reading slots as managed references.
inline void** List(void* list, const char* arrayName, int size) {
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

inline bool ReadInt(void* object, const char* name, int& value) {
    void* field = Field(object, name);
    if (!Named(FieldType(field), "Int32")) return false;
    api.fieldGetValue(object, field, &value);
    return true;
}
#endif

} // namespace shared_engine::managed_fields
