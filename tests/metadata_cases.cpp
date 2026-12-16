#include "test_check.h"

namespace shared_engine {

void CheckMetadata() {
    struct Method {
        const char* name;
        std::uint32_t count;
        const char* type;
    };
    static Method methods[]{
        {"Request", 3, "TextureFormat"}, {"Request", 4, "GraphicsFormat"},
        {"Request", 4, "TextureFormat"}, {"GetPooled", 1, "Event"},
        {"GetPooled", 1, "IPointerEvent"}, {"GetPooled", 3, nullptr}
    };
    static Method* derived[]{&methods[0], &methods[1], &methods[3], nullptr};
    static Method* parent[]{&methods[4], &methods[5], nullptr};
    static Method* requests[]{&methods[0], &methods[1], &methods[2], nullptr};
    static int domain{}, dispose{};
    static const void* assemblies[]{&domain};
    api.domainGet = []() -> void* { return &domain; };
    api.domainGetAssemblies = [](const void*, size_t* n) { *n = 1; return assemblies; };
    api.assemblyGetImage = [](const void* a) { return a; };
    api.classFromName = [](const void*, const char* ns, const char* name) -> void* {
        return !std::strcmp(ns, "UnityEngine.UIElements") && !std::strcmp(name, "Event") ? derived : nullptr;
    };
    api.classGetParent = [](void* type) -> void* { return type == derived ? parent : nullptr; };
    api.classGetName = [](void* type) { return static_cast<const char*>(type); };
    viewApi.method = [](void* type, const char* name, int count) -> const void* {
        CHECK(type == derived && !std::strcmp(name, "Dispose") && count == 0);
        return &dispose;
    };
    viewApi.methods = [](void* type, void** cursor) -> const void* {
        auto** next = static_cast<Method**>(*cursor ? *cursor : type);
        if (*next) *cursor = next + 1;
        return *next;
    };
    viewApi.methodName = [](const void* m) { return static_cast<const Method*>(m)->name; };
    viewApi.paramCount = [](const void* m) { return static_cast<const Method*>(m)->count; };
    viewApi.parameter = [](const void* m, std::uint32_t index) -> const void* {
        const auto* method = static_cast<const Method*>(m);
        CHECK(index == (method->count == 4 ? 2u : 0u));
        return method->type;
    };
    viewApi.classFromType = [](const void* t) { return const_cast<void*>(t); };

    CHECK(!FindReadbackRequest(derived));
    CHECK(FindReadbackRequest(requests) == &methods[2]);
    const auto pointer = FindUiEvent("Event");
    const auto keyboard = FindUiKeyEvent("Event");
    CHECK(pointer.created == &methods[4] && pointer.released == &dispose);
    CHECK(keyboard.created == &methods[5] && keyboard.released == &dispose);
    parent[0] = nullptr;
    CHECK(!FindUiEvent("Event").created && !FindUiKeyEvent("Event").created);

    viewApi.rawTarget = [](void* handle) { CHECK(handle); return handle; };
    CHECK(!SafeGcTarget(nullptr));
    CHECK(SafeGcTarget(&domain) == &domain);
}

} // namespace shared_engine
