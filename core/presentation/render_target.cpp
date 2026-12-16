#include "render_target.h"
#include "view_state.h"
#include "sessions/ui_state.h"
#include "world/map_state.h"
#include "world/world_state.h"

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

bool CreateRenderTarget(void* texture, PresentationExtent extent) {
    if (!texture || !extent.width || !extent.height || extent.width > INT32_MAX || extent.height > INT32_MAX)
        return false;
    constexpr int depthBits = 24;
    viewApi.constructTexture(texture, static_cast<int>(extent.width), static_cast<int>(extent.height),
                           depthBits, nullptr);
    return viewApi.createTexture(texture, nullptr);
}

void CopyCameraPose(void* source, void* destination) {
    if (!viewInstancesApiReady || !entityFactoryApi.unbox
        || !mapApi.getTransformPosition || !mapApi.setTransformPosition
        || !mapApi.getTransformRotation || !mapApi.setTransformRotation) return;
    void* sourceObject = worldApi.componentGameObject(source, nullptr);
    void* destinationObject = worldApi.componentGameObject(destination, nullptr);
    if (!viewApi.isAlive(sourceObject, nullptr) || !viewApi.isAlive(destinationObject, nullptr)) return;
    void* from = viewInstancesApi.objectTransform(sourceObject, nullptr);
    void* to = viewInstancesApi.objectTransform(destinationObject, nullptr);
    if (!from || !to) return;
    const auto copy = [from, to](const void* get, const void* set) {
        void* error = nullptr;
        void* value = pointerApi.invoke(get, from, nullptr, &error);
        if (error || !value) return;
        void* unboxed = entityFactoryApi.unbox(value);
        if (!unboxed) return;
        void* args[]{unboxed};
        pointerApi.invoke(set, to, args, &error);
    };
    copy(mapApi.getTransformPosition, mapApi.setTransformPosition);
    copy(mapApi.getTransformRotation, mapApi.setTransformRotation);
}

void ConfigureViewCamera(int slot, void* source, void* destination, void* texture) {
    // CopyFrom can replace the existing render target. Bind the texture last,
    // both on initial creation and when the scene supplies a new camera.
    mapApi.copyCameraFrom(destination, source, nullptr);
    SyncUrpCameraData(source, destination, slot);
    mapApi.eventsMask(destination, 0, nullptr);
    viewApi.setCameraTarget(destination, texture, nullptr);
}

void ConfigureViewPanel(void* panel, void* texture) {
    viewApi.setPanelTarget(panel, texture, nullptr);
    viewApi.setClearFlags(panel, false, nullptr);
    viewApi.setDepthClear(panel, true, nullptr);
}

#endif

} // namespace shared_engine
