#pragma once

#include "../test_check.h"
#include "presentation/view_state.h"
#include <string_view>
#include <type_traits>

namespace shared_engine {

namespace fixture {
const void* Method(void*, const char*, int);
const void* Next(void*, void**);
const char* Name(const void*);
std::uint32_t Count(const void*);
const void* Parameter(const void*, std::uint32_t);
std::int32_t Size(void*, std::uint32_t*);
size_t Offset(void*);
}

// Only this target sees this overload. Unused UI entry points must never be invoked.
template<class Result, class... Args>
bool Resolve(HMODULE module, const char* symbol, Result (*&fn)(Args...)) {
    CHECK(!module);
    const std::string_view name(symbol);
    fn = nullptr;
    if (name == "il2cpp_resolve_icall") return false;
    using Fn = std::decay_t<decltype(fn)>;
    if constexpr (std::is_same_v<Fn, decltype(&fixture::Method)>) fn = fixture::Method;
    else if constexpr (std::is_same_v<Fn, decltype(&fixture::Next)>) fn = fixture::Next;
    else if constexpr (std::is_same_v<Fn, decltype(&fixture::Name)>) fn = fixture::Name;
    else if constexpr (std::is_same_v<Fn, decltype(&fixture::Count)>) fn = fixture::Count;
    else if constexpr (std::is_same_v<Fn, decltype(&fixture::Parameter)>) fn = fixture::Parameter;
    else if constexpr (std::is_same_v<Fn, decltype(&fixture::Size)>) fn = fixture::Size;
    else if constexpr (std::is_same_v<Fn, decltype(&fixture::Offset)>) fn = fixture::Offset;
    else if constexpr (std::is_same_v<Fn, decltype(viewApi.classFromType)>) {
        if (name == "il2cpp_class_from_type") fn = [](const void* type) { return const_cast<void*>(type); };
    }
    if (!fn) {
        CHECK(name == "il2cpp_object_new" || name == "il2cpp_runtime_invoke"
              || name == "il2cpp_runtime_class_init" || name == "il2cpp_field_static_get_value"
              || name == "il2cpp_array_new" || name == "il2cpp_gc_wbarrier_set_field"
              || name == "il2cpp_gchandle_new" || name == "il2cpp_gchandle_new_weakref"
              || name == "il2cpp_gchandle_get_target" || name == "il2cpp_gchandle_free");
        fn = [](Args...) -> Result { CHECK(false); return Result(); };
    }
    return true;
}

} // namespace shared_engine
