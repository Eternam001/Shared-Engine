#include "view_target.h"
#include "view_api.h"
#include "runtime/journal.h"
#include "session_slots.h"
#include <cstdio>
#include <initializer_list>
#include <utility>

namespace shared_engine {

bool RetainPreviousTargets(const ViewApi& graphics, ViewTarget& state, void* cameraTarget, void* panelTarget) {
    if (cameraTarget) {
        state.previousCamera = graphics.keep(cameraTarget, false);
        if (!state.previousCamera) return false;
    }
    if (panelTarget) {
        state.previousPanel = graphics.keep(panelTarget, false);
        if (!state.previousPanel) return false;
    }
    return true;
}

void AttachViewTarget(const ViewApi& graphics, ViewTarget& state, void* texture, void* camera, void* panel) {
    state.clearColor = graphics.setClearColor(panel, nullptr);
    // On runtimes without a depth getter, preserve the borrowed panel as-is.
    state.depthChanged = graphics.clearDepth && !graphics.clearDepth(panel, nullptr);
    state.attached = true;
    graphics.setCameraTarget(camera, texture, nullptr);
    graphics.setPanelTarget(panel, texture, nullptr);
    graphics.setClearFlags(panel, false, nullptr);
    if (state.depthChanged) graphics.setDepthClear(panel, true, nullptr);
}

void ReleaseViewTarget(const ViewApi& graphics, ViewTarget& state, void*& textureHandle,
                       void* cameraHandle, void* panelHandle, void** detachedOwned) {
    // Detach first. A failed initialization and a later close can both reach cleanup.
    const auto saved = std::exchange(state, ViewTarget{});
    void* handle = std::exchange(textureHandle, nullptr);
    if (saved.owned && handle) {
        void* texture = graphics.target(handle);
        if (saved.borrowedBeforeResize && texture) {
            void* original = graphics.target(saved.borrowedBeforeResize);
            if (original && !graphics.isAlive(original, nullptr)) original = nullptr;
            void* camera = graphics.target(cameraHandle);
            void* panel = graphics.target(panelHandle);
            if (graphics.isAlive(camera, nullptr) && graphics.cameraTexture(camera, nullptr) == texture)
                graphics.setCameraTarget(camera, original, nullptr);
            if (graphics.isAlive(panel, nullptr) && graphics.panelTexture(panel, nullptr) == texture)
                graphics.setPanelTarget(panel, original, nullptr);
        } else if (saved.attached && texture) {
            void* camera = graphics.target(cameraHandle);
            void* panel = graphics.target(panelHandle);
            if (graphics.isAlive(camera, nullptr) && graphics.cameraTexture(camera, nullptr) == texture) {
                graphics.setCameraTarget(camera, saved.previousCamera ? graphics.target(saved.previousCamera) : nullptr, nullptr);
            }
            if (graphics.isAlive(panel, nullptr) && graphics.panelTexture(panel, nullptr) == texture) {
                graphics.setPanelTarget(panel, saved.previousPanel ? graphics.target(saved.previousPanel) : nullptr, nullptr);
                graphics.setClearFlags(panel, saved.clearColor, nullptr);
                if (saved.depthChanged) graphics.setDepthClear(panel, false, nullptr);
            }
        }
        // Restore the camera immediately, but transfer ownership when GPU retirement is deferred.
        if (detachedOwned) *detachedOwned = std::exchange(handle, nullptr);
        else if (texture && graphics.isAlive(texture, nullptr)) graphics.destroyObject(texture, nullptr);
    }
    for (void* retained : {handle, saved.previousCamera, saved.previousPanel, saved.borrowedBeforeResize}) {
        if (retained) graphics.release(retained);
    }
}

void LogTargetFailure(int slot, const char* cause, PresentationExtent expected) {
    char message[160]{};
    std::snprintf(message, sizeof(message), "view=%s session=%c expected=%ux%u",
                  cause, SessionLetter(slot), expected.width, expected.height);
    Log(message);
}

bool ValidateViewTexture(const ViewApi& graphics, int slot, void* texture, int width, int height) {
    if (!texture || !graphics.isAlive(texture, nullptr)) {
        LogTargetFailure(slot, "texture_lost", {static_cast<unsigned>(width), static_cast<unsigned>(height)});
        return false;
    }
    const int actualWidth = graphics.width(texture, nullptr);
    const int actualHeight = graphics.height(texture, nullptr);
    if (width == actualWidth && height == actualHeight) return true;
    char message[160]{};
    std::snprintf(message, sizeof(message),
                  "view=texture_size_mismatch session=%c expected=%dx%d actual=%dx%d",
                  SessionLetter(slot), width, height, actualWidth, actualHeight);
    Log(message);
    return false;
}

} // namespace shared_engine
