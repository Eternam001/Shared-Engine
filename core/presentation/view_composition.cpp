#include "view_composition.h"
#include "render_target.h"
#include "view_target.h"
#include "view_state.h"
#include "sessions/session_state.h"

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

std::optional<ViewSource> ReadViewSource() {
    void* root = bootstrapApi.findObject(bootstrapApi.primaryUiTag(nullptr), nullptr);
    void* camera = bootstrapApi.mainCamera(nullptr);
    if (!viewApi.isAlive(root, nullptr) || !IsInstanceAlive(camera, viewApi.cameraClass)) return std::nullopt;
    void* documentType = UnityType(sessionApi.documentClass);
    if (!documentType) return std::nullopt;
    void* document = bootstrapApi.getComponent(root, documentType, nullptr);
    if (!IsInstanceAlive(document, sessionApi.documentClass)) return std::nullopt;
    void* panel = sessionApi.documentPanelSettings(document, nullptr);
    const auto extent = FitViewRenderExtent(viewApi.cameraWidth(camera, nullptr), viewApi.cameraHeight(camera, nullptr));
    if (!IsInstanceAlive(panel, viewApi.panelClass) || !extent.width) return std::nullopt;
    return ViewSource{camera, documentType, document, panel, extent};
}

bool PrepareViewGraphics(int slot, SecondaryBootstrap& view, const ViewSource& source) {
    // Record each allocation on the view immediately so its owner can clean up
    // partial construction. Keep both objects inactive until scene placement.
    bootstrapApi.setObjectActive(view.uiObject, false, nullptr);
    bootstrapApi.setObjectActive(view.secondaryCameraObject, false, nullptr);
    view.secondaryDocument = bootstrapApi.addComponent(view.uiObject, source.documentType, nullptr);
    view.secondaryCamera = bootstrapApi.addComponent(view.secondaryCameraObject, UnityType(viewApi.cameraClass), nullptr);
    view.secondaryPanel = sessionApi.cloneObject(source.panel, nullptr);
    // A failed clone must never hand ownership of the source panel to the new view.
    if (view.secondaryPanel == source.panel) view.secondaryPanel = nullptr;
    if (!IsInstanceAlive(view.secondaryDocument, sessionApi.documentClass)
        || !IsInstanceAlive(view.secondaryCamera, viewApi.cameraClass)
        || !IsInstanceAlive(view.secondaryPanel, viewApi.panelClass)) return false;
    view.texture = pointerApi.allocObject(viewApi.renderTextureClass);
    if (!view.texture || !CreateRenderTarget(view.texture, source.extent)) {
        LogTargetFailure(slot, view.texture ? "texture_create_failed" : "texture_alloc_failed",
                         source.extent);
        return false;
    }
    view.step = "configure_camera";
    ConfigureViewCamera(slot, source.camera, view.secondaryCamera, view.texture);
    ConfigureViewPanel(view.secondaryPanel, view.texture);
    return true;
}

void ActivateViewGraphics(const SecondaryBootstrap& view) {
    sessionApi.setPanelSettings(view.secondaryDocument, view.secondaryPanel, nullptr);
    bootstrapApi.setVisualTreeAsset(view.secondaryDocument, bootstrapApi.getVisualTreeAsset(view.hostDocument, nullptr), nullptr);
    bootstrapApi.setObjectActive(view.uiObject, true, nullptr);
    bootstrapApi.setObjectActive(view.secondaryCameraObject, true, nullptr);
}

#endif

} // namespace shared_engine
