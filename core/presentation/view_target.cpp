#include "view_target.h"
#include "view_api.h"
#include "runtime/journal.h"
#include "session_slots.h"
#include <cstdio>
#include <initializer_list>
#include <utility>

namespace shared_engine {

bool RetainPreviousTargets(const VueApi& graphics, ViewTarget& state, void* cameraTarget, void* panelTarget) {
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

void AttachViewTarget(const VueApi& graphics, ViewTarget& state, void* texture, void* camera, void* panel) {
    state.clearColor = graphics.effaceFond(panel, nullptr);
    // On runtimes without a depth getter, preserve the borrowed panel as-is.
    state.depthChanged = graphics.effaceProfondeur && !graphics.effaceProfondeur(panel, nullptr);
    state.attached = true;
    graphics.cibleCamera(camera, texture, nullptr);
    graphics.ciblePanneau(panel, texture, nullptr);
    graphics.regleEffacement(panel, false, nullptr);
    if (state.depthChanged) graphics.regleEffacementProfondeur(panel, true, nullptr);
}

void ReleaseViewTarget(const VueApi& graphics, ViewTarget& state, void*& textureHandle,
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
                graphics.cibleCamera(camera, original, nullptr);
            if (graphics.isAlive(panel, nullptr) && graphics.panelTexture(panel, nullptr) == texture)
                graphics.ciblePanneau(panel, original, nullptr);
        } else if (saved.attached && texture) {
            void* camera = graphics.target(cameraHandle);
            void* panel = graphics.target(panelHandle);
            if (graphics.isAlive(camera, nullptr) && graphics.cameraTexture(camera, nullptr) == texture) {
                graphics.cibleCamera(camera, saved.previousCamera ? graphics.target(saved.previousCamera) : nullptr, nullptr);
            }
            if (graphics.isAlive(panel, nullptr) && graphics.panelTexture(panel, nullptr) == texture) {
                graphics.ciblePanneau(panel, saved.previousPanel ? graphics.target(saved.previousPanel) : nullptr, nullptr);
                graphics.regleEffacement(panel, saved.clearColor, nullptr);
                if (saved.depthChanged) graphics.regleEffacementProfondeur(panel, false, nullptr);
            }
        }
        // Restore the camera immediately, but transfer ownership when GPU retirement is deferred.
        if (detachedOwned) *detachedOwned = std::exchange(handle, nullptr);
        else if (texture && graphics.isAlive(texture, nullptr)) graphics.detruitObjet(texture, nullptr);
    }
    for (void* retained : {handle, saved.previousCamera, saved.previousPanel, saved.borrowedBeforeResize}) {
        if (retained) graphics.release(retained);
    }
}

void LogTargetFailure(int slot, const char* cause, PresentationExtent expected) {
    char message[160]{};
    std::snprintf(message, sizeof(message), "view=%s session=%c expected=%ux%u",
                  cause, LettreSession(slot), expected.width, expected.height);
    Log(message);
}

bool ValidateViewTexture(const VueApi& graphics, int slot, void* texture, int width, int height) {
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
                  LettreSession(slot), width, height, actualWidth, actualHeight);
    Log(message);
    return false;
}

} // namespace shared_engine
