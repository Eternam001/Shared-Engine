#include "presentation/view_state.h"
#include "sessions/ui_state.h"
#include "sessions/options_state.h"
#include "world/map_state.h"
#include "world/world_state.h"
#include "test_check.h"

#include <array>
#include <cstdio>
#include <cwchar>

namespace shared_engine {
namespace {

struct Operation { int refs; int version; const wchar_t* location; };
struct Resource { int hash; const char* type; Operation* op{}; int version{}; };
struct Collection { int count; int free; };
int entries{}, count{}, removed{}, manager{};
int opRefs{}, opVersion{}, opLocation{}, internalId{};
char intType[] = "Int32", locationType[] = "IResourceLocation", stringType[] = "String";
Resource resources[]{{1, "Sprite"}, {-1, "Discarded"}, {2, "Texture"}, {3, "Sprite"}};
Collection live{4, 1}, operations{13, 3}, instances{4, 0}, scenes{5, 0}, callbacks{2, 0};
Collection host{17, 3}, current{9, 2}, sharedList{6, 1}, stale{999, 0};

void Read(void* obj, void* field, void* out) {
    if (field == &entries) *static_cast<void**>(out) = resources;
    else if (field == &count) *static_cast<int*>(out) = static_cast<Collection*>(obj)->count;
    else if (field == &removed) *static_cast<int*>(out) = static_cast<Collection*>(obj)->free;
    else if (field == &opRefs) *static_cast<int*>(out) = static_cast<Operation*>(obj)->refs;
    else if (field == &opVersion) *static_cast<int*>(out) = static_cast<Operation*>(obj)->version;
    else if (field == &opLocation) *static_cast<void**>(out) = obj;
    else if (field == &internalId) *static_cast<const wchar_t**>(out) = static_cast<Operation*>(obj)->location;
    else *static_cast<void**>(out) = field;
}

void CheckSpriteReferences() {
    char heap[1024]{}, sprites[320]{};
    FormatManagedHeapDiagnostic(heap, sizeof(heap), sprites, sizeof(sprites));
    CHECK(std::strstr(sprites, "observed=0 skipped=2"));
    viewApiReady = optionsStateApiReady = true;
    api.classGetFieldFromName = [](void*, const char* name) -> void* {
        if (std::strcmp(name, "m_Version") == 0) return &opVersion;
        if (std::strcmp(name, "m_referenceCount") == 0) return &opRefs;
        if (std::strcmp(name, "m_Location") == 0) return &opLocation;
        if (std::strcmp(name, "<InternalId>k__BackingField") == 0) return &internalId;
        return nullptr;
    };
    optionsStateApi.fieldFlags = [](const void*) { return 0; };
    optionsStateApi.getFieldType = [](const void* f) -> const void* {
        return f == &opLocation ? locationType : f == &internalId ? stringType : intType;
    };
    viewApi.classFromType = [](const void* t) { return const_cast<void*>(t); };
    api.stringChars = [](void* o) { return static_cast<const wchar_t*>(o); };
    api.stringLength = [](void* o) { return static_cast<int>(std::wcslen(static_cast<const wchar_t*>(o))); };
    mapApi.spriteOperationOffset = offsetof(Resource, op);
    mapApi.spriteVersionOffset = offsetof(Resource, version);
    Operation item{860, 1, L"Assets/BuiltAssets/Items/1x/fixture.png"};
    Operation map{2, 0, L"assets/builtassets/textures/gfx/1x/fixture.png"};
    resources[0].op = &item;
    resources[3].op = &map;
    FormatManagedHeapDiagnostic(heap, sizeof(heap), sprites, sizeof(sprites));
    CHECK(std::strstr(sprites, "observed=1 skipped=1 refs=2 peak=2"));
    resources[0].version = 1;
    FormatManagedHeapDiagnostic(heap, sizeof(heap), sprites, sizeof(sprites));
    CHECK(std::strstr(sprites, "observed=2 skipped=0 refs=862 peak=860 items_1x=1 item_refs=860 gfx=1 gfx_refs=2"));
    CHECK(!std::strstr(sprites, "fixture"));
    resources[0].op = resources[3].op = nullptr;
}

void EmitSample(unsigned second) {
    char memory[512]{}, heap[1024]{};
    FormatAssetMemoryDiagnostic(memory, sizeof(memory));
    FormatManagedHeapDiagnostic(heap, sizeof(heap));
    std::printf("PERF_WIN elapsed_ms=%u\n%s\n%s\n", second * 1000, memory, heap);
}

} // namespace

void EmitHeapSamples() {
    mapApiReady = worldApiReady = pointerApiReady = genericStaticsApiReady = true;
    api.fieldGetValue = Read;
    pointerApi.readStatic = [](void* field, void* out) { *static_cast<void**>(out) = field; };
    worldApi.arrayLength = [](void* arr) { CHECK(arr == resources); return 4u; };
    worldApi.arrayHeaderBytes = [] { return 0u; };
    api.objectGetClass = [](void* type) { return type; };
    api.classGetName = [](void* type) { return static_cast<const char*>(type); };

    char ui[1024]{};
    FormatUiMemoryDiagnostic(ui, sizeof(ui));
    CHECK(!ui[0]);
    uiApiReady = true;
    uiApi.visualElementPanel = [](void* key, const void*) -> void* {
        return key == resources[2].type ? &manager : nullptr;
    };
    genericStaticsApi.dofusCursorMaps[0] = {
        &live, &entries, &count, sizeof(Resource), offsetof(Resource, hash), offsetof(Resource, type)};
    genericStaticsApi.dofusCursorMapCount = 1;
    FormatUiMemoryDiagnostic(ui, sizeof(ui));
    CHECK(std::strstr(ui, "MEM_UI attached=1 detached=2 skipped_slots=0"));
    CHECK(std::strstr(ui, "detached_types=Sprite:2"));
    CHECK(!std::strstr(ui, "Discarded"));

    mapApi.addrInstanceField = &manager;
    mapApi.addrRes2HandleField = &live;
    mapApi.addrRes2HandleEntriesField = &entries;
    mapApi.addrRes2HandleCountField = &count;
    mapApi.addrRes2HandleFreeField = &removed;
    mapApi.res2HandleEntryStride = sizeof(Resource);
    mapApi.res2HandleHashOffset = offsetof(Resource, hash);
    mapApi.res2HandleKeyOffset = offsetof(Resource, type);
    mapApi.addrSceneInstField = &scenes;
    mapApi.addrSceneInstCountField = &count;
    mapApi.addrRmField = &manager;
    mapApi.rmOpCacheField = &operations;
    mapApi.rmOpCacheCountField = &count;
    mapApi.rmOpCacheFreeField = &removed;
    mapApi.rmInstOpsField = &instances;
    mapApi.rmInstOpsCountField = &count;
    mapApi.rmDefCbField = &callbacks;
    mapApi.rmDefCbSizeField = &count;
    CheckSpriteReferences();

    StaticRefField ref{&current, nullptr, false};
    ref.countField = &count;
    ref.freeCountField = &removed;
    strcpy_s(ref.label.data(), ref.label.size(), "Items");
    genericStaticsApi.refs.push_back(ref);
    ObservedStaticField global{&sharedList, &count, &removed};
    strcpy_s(global.label.data(), global.label.size(), "Shared");
    genericStaticsApi.observedGlobals.push_back(global);
    EmitSample(1);

    // The active view's saved entry is stale until the next context switch.
    void* hostFields[]{&host};
    void* inactiveCopy[]{&stale};
    genericStaticsRefs[0] = hostFields;
    genericStaticsRefs[1] = inactiveCopy;
    activeGenericStaticsSession = 1;
    operations.free = 7;
    instances.count = 1;
    pendingEntities.resize(2);
    EmitSample(9);
}

} // namespace shared_engine
