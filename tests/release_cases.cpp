#include "test_check.h"

namespace shared_engine {

void CheckDeferredRelease() {
    static int releases{}, writes{};
    static std::int32_t count = 2;
    uiApiReady = bootstrapApiReady = true;
    uiApi.busPauseCountField = &count;
    uiApi.busClass = &writes;
    api.objectGetClass = [](void*) -> void* { return &writes; };
    api.fieldGetValue = [](void*, void*, void* out) { *static_cast<std::int32_t*>(out) = count; };
    bootstrapApi.writeField = [](void*, void*, void* value) {
        count = *static_cast<std::int32_t*>(value);
        ++writes;
    };
    viewApi.release = [](void* handle) { CHECK(handle == &count); ++releases; };
    auto& entry = deferredNetworkQueues[1];
    entry = {&count, true, 12};
    ReleaseDeferredNetworkQueue(1);
    ReleaseDeferredNetworkQueue(1);
    CHECK(count == 1 && writes == 1 && releases == 1);
    CHECK(!entry.busHandle && !entry.pausedByUs && entry.startFrame == -1);
    entry = {&count, false, 13};
    ReleaseDeferredNetworkQueue(1);
    CHECK(count == 1 && writes == 1 && releases == 2);
    entry = {&count, true, 14};
    viewApi.target = [](void*) -> void* { return nullptr; };
    ReleaseDeferredNetworkQueue(1);
    CHECK(count == 1 && writes == 1 && releases == 3);
}

} // namespace shared_engine
