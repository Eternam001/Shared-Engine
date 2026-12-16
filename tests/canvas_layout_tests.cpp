#include "presentation/view_state.h"
#include "sessions/session_state.h"
#include "sessions/ui_state.h"
#include "world/world_state.h"
#include "test_check.h"

namespace {

struct Canvas {
    bool root;
    int mode;
    void* camera;
    float distance;
};

int primary{}, secondary{}, other{};
Canvas overlay{true, 0, nullptr, 0};
Canvas visible{true, 1, &primary, 4};
Canvas farPlane{true, 1, nullptr, 10};
Canvas nested{false, 0, nullptr, 0};
Canvas unrelated{true, 1, &other, 20};
Canvas worldSpace{true, 2, nullptr, 0};
void* items[]{nullptr, &overlay, &visible, &farPlane, &nested, &unrelated, &worldSpace};
int changes = 0;
int distances = 0;

} // namespace

namespace shared_engine {
bool IsInstanceAlive(void* object, void*) { return object != nullptr; }
void ApplyLayerToHierarchy(void*, int, unsigned*, unsigned*, bool) {}
void CountPerfLayerSync(LayerSyncOrigin) {}
void Log(const char*) {}
} // namespace shared_engine

int main() {
    using namespace shared_engine;
    constexpr int slot = 1;
    int object{};
    viewApi.target = [](void* handle) { return handle; };
    sessionRenders[0].camera = &primary;
    bootstraps[slot].secondaryCamera = &secondary;
    worldApi.objectScene = [](void*, const void*) -> UnityScene { return 7; };
    worldApi.getRenderersInChildren = [](void*, void*, bool, const void*) -> void* { return items; };
    worldApi.arrayLength = [](void*) { return static_cast<std::uint32_t>(std::size(items)); };
    worldApi.arrayHeaderBytes = [] { return 0u; };
    viewInstancesApi.isRootCanvas = [](void* c, const void*) { return static_cast<Canvas*>(c)->root; };
    viewInstancesApi.canvasRenderMode = [](void* c, const void*) { return static_cast<Canvas*>(c)->mode; };
    viewInstancesApi.canvasCamera = [](void* c, const void*) { return static_cast<Canvas*>(c)->camera; };
    viewInstancesApi.canvasDistance = [](void* c, const void*) { return static_cast<Canvas*>(c)->distance; };
    viewInstancesApi.nearClipPlane = [](void*, const void*) { return 2.0f; };
    viewInstancesApi.farClipPlane = [](void*, const void*) { return 10.0f; };
    viewInstancesApi.setCanvasDistance = [](void* c, float value, const void*) {
        static_cast<Canvas*>(c)->distance = value;
        ++distances;
    };
    bootstrapApi.canvasRenderMode = [](void* c, int mode, const void*) { static_cast<Canvas*>(c)->mode = mode; };
    bootstrapApi.canvasCamera = [](void* c, void* camera, const void*) {
        static_cast<Canvas*>(c)->camera = camera;
        ++changes;
    };
    ConnectViewInstance(slot, &object);
    worlds[slot].created = true;
    ConnectViewInstance(slot, &object);
    CHECK(changes == 0 && distances == 0);
    sessionRenders[slot].scene = 7;
    ConnectViewInstance(slot, &object);
    CHECK(changes == 3 && distances == 2);
    CHECK(overlay.mode == 1 && overlay.camera == &secondary && overlay.distance == 6);
    CHECK(visible.camera == &secondary && visible.distance == 4);
    CHECK(farPlane.camera == &secondary && farPlane.distance == 6);
    CHECK(nested.camera == nullptr && unrelated.camera == &other && worldSpace.camera == nullptr);
    ConnectViewInstance(slot, &object);
    CHECK(changes == 3 && distances == 2);
}
