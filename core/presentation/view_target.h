#pragma once

#include "presentation_extent.h"

namespace shared_engine {

struct VueApi;

// The window may borrow a texture or own a replacement. Only a replacement
// needs the previous camera and panel settings for rollback.
struct ViewTarget {
    void* previousCamera{};
    void* previousPanel{};
    bool owned{};
    bool attached{};
    bool clearColor{};
    bool depthChanged{};
    void* borrowedBeforeResize{};
};

bool RetainPreviousTargets(const VueApi& api, ViewTarget& state, void* cameraTarget, void* panelTarget);
void AttachViewTarget(const VueApi& api, ViewTarget& state, void* texture, void* camera, void* panel);
void ReleaseViewTarget(const VueApi& api, ViewTarget& state, void*& textureHandle,
                       void* cameraHandle, void* panelHandle, void** detachedOwned = nullptr);
bool ValidateViewTexture(const VueApi& api, int slot, void* texture, int width, int height);
void LogTargetFailure(int slot, const char* cause, PresentationExtent expected);

} // namespace shared_engine
