#include "presentation/view_state.h"
#include "sessions/ui_state.h"
#include "world/map_state.h"
#include "world/world_state.h"
#include "test_check.h"

#include <array>
#include <cstdio>

namespace shared_engine {
namespace {

struct Resource { int hash; const char* type; };
struct Collection { int count; int free; };
int entries{}, count{}, removed{}, manager{};
Resource resources[]{{1, "Sprite"}, {-1, "Discarded"}, {2, "Texture"}, {3, "Sprite"}};
Collection live{4, 1}, operations{13, 3}, instances{4, 0}, scenes{5, 0}, callbacks{2, 0};
Collection host{17, 3}, current{9, 2}, sharedList{6, 1}, stale{999, 0};

void Read(void* obj, void* field, void* out) {
    if (field == &entries) *static_cast<void**>(out) = resources;
    else if (field == &count) *static_cast<int*>(out) = static_cast<Collection*>(obj)->count;
    else if (field == &removed) *static_cast<int*>(out) = static_cast<Collection*>(obj)->free;
    else *static_cast<void**>(out) = field;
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
