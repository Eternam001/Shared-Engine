#include "view_state.h"
#include "sessions/session_state.h"
#include "sessions/ui_state.h"
#include "world/world_state.h"

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

void ConnectViewInstance(int s, void* objPtr) {
    if (!IsSecondarySession(s) || !IsInstanceAlive(objPtr, bootstrapApi.objectClass) || !worlds[s].created
        || worldApi.objectScene(objPtr, nullptr) != sessionRenders[s].scene) return;
    ApplyLayerToHierarchy(objPtr, SessionLayer(s));
    worlds[s].layersToSync = true;
    CountPerfLayerSync(LayerSyncOrigin::ViewInstance);

    auto& bootstrap = bootstraps[s];
    void* documents = bootstrap.secondaryPanel ? worldApi.getRenderersInChildren(objPtr, sharedDocumentType, true, nullptr) : nullptr;
    if (documents) {
        const auto itemCount = worldApi.arrayLength(documents);
        auto* compArray = reinterpret_cast<void**>(static_cast<char*>(documents) + worldApi.arrayHeaderBytes());
        for (std::uint32_t i = 0; i < itemCount; ++i) {
            void* document = compArray[i];
            if (!IsInstanceAlive(document, sessionApi.documentClass)
                || sessionApi.documentPanelSettings(document, nullptr) == bootstrap.secondaryPanel) continue;
            sessionApi.setPanelSettings(document, bootstrap.secondaryPanel, nullptr);
            if (!secondaryPrefabDocumentObserved) {
                secondaryPrefabDocumentObserved = true;
                LogVerbose("ui=prefab_document_bound");
            }
        }
    }

    void* listPtr = worldApi.getRenderersInChildren(objPtr, sharedCanvasType, true, nullptr);
    if (!listPtr) return;
    const auto itemCount = worldApi.arrayLength(listPtr);
    auto* canvases = reinterpret_cast<void**>(static_cast<char*>(listPtr) + worldApi.arrayHeaderBytes());
    const void* hostCamera = viewApi.target(sessionRenders[0].camera);
    void* cameraS = bootstrap.secondaryCamera;
    constexpr int overlay = 0;
    constexpr int cameraSpace = 1;
    for (std::uint32_t i = 0; i < itemCount; ++i) {
        void* canvas = canvases[i];
        if (!canvas || !viewInstancesApi.isRootCanvas(canvas, nullptr)) continue;
        const auto mode = viewInstancesApi.canvasRenderMode(canvas, nullptr);
        const void* camera = viewInstancesApi.canvasCamera(canvas, nullptr);
        if (mode != overlay && (mode != cameraSpace || (camera && camera != hostCamera))) continue;
        const float nearPlane = viewInstancesApi.nearClipPlane(cameraS, nullptr);
        const float farPlane = viewInstancesApi.farClipPlane(cameraS, nullptr);
        const float distance = viewInstancesApi.canvasDistance(canvas, nullptr);
        if (farPlane > nearPlane && (distance <= nearPlane || distance >= farPlane)) {
            viewInstancesApi.setCanvasDistance(canvas, nearPlane + (farPlane - nearPlane) * 0.5f, nullptr);
        }
        bootstrapApi.canvasCamera(canvas, cameraS, nullptr);
        bootstrapApi.canvasRenderMode(canvas, cameraSpace, nullptr);
        if (!secondaryRootCanvasObserved) {
            secondaryRootCanvasObserved = true;
            LogVerbose("ui=root_canvas_bound");
        }
    }
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
