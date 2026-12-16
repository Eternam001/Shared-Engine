#pragma once

#include "presentation_extent.h"

namespace shared_engine {

struct ViewApi;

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

bool RetainPreviousTargets(const ViewApi& api, ViewTarget& state, void* cameraTarget, void* panelTarget);
void AttachViewTarget(const ViewApi& api, ViewTarget& state, void* texture, void* camera, void* panel);
void ReleaseViewTarget(const ViewApi& api, ViewTarget& state, void*& textureHandle,
                       void* cameraHandle, void* panelHandle, void** detachedOwned = nullptr);
bool ValidateViewTexture(const ViewApi& api, int slot, void* texture, int width, int height);
void LogTargetFailure(int slot, const char* cause, PresentationExtent expected);

} // namespace shared_engine
