#include "presentation/view_composition.h"
#include "presentation/render_target.h"
#include "presentation/view_state.h"
#include "sessions/session_state.h"
#include "world/map_state.h"
#include "world/world_state.h"
#include "test_check.h"
#include <string>
#include <vector>

namespace {
using namespace shared_engine;

int root, document, camera, panel, layout;
int nextDocument, nextCamera, nextPanel, texture;
bool uiActive, activeCameraGetter;
bool panelBound, layoutBound, cameraConfigured, panelConfigured;
bool textureReady, reusePanel;
bool textureConstructed, cameraCopied, urpCopied, eventsDisabled, panelTarget, clearColorDisabled;
int textureAllocations;
std::vector<std::string> messages;
int width = 7680;
void* missing = nullptr;

void InstallApi() {
    sessionApi.documentClass = &document;
    viewApi.cameraClass = &camera;
    viewApi.panelClass = &panel;
    viewApi.isAlive = [](void* item, const void*) { return item && item != missing; };
    bootstrapApi.primaryUiTag = [](const void*) -> void* { return &root; };
    bootstrapApi.findObject = [](void* tag, const void*) { return tag; };
    bootstrapApi.mainCamera = [](const void*) -> void* { return &camera; };
    bootstrapApi.getComponent = [](void* item, void* type, const void*) -> void* {
        CHECK(item == &root && type == &document);
        return &document;
    };
    sessionApi.documentPanelSettings = [](void* item, const void*) -> void* {
        CHECK(item == &document);
        return &panel;
    };
    viewApi.cameraWidth = [](void*, const void*) { return width; };
    viewApi.cameraHeight = [](void*, const void*) { return 4320; };
    viewApi.constructTexture = [](void* item, int w, int h, int depth, const void*) {
        CHECK(item == &texture && w == 3840 && h == 2160 && depth == 24);
        textureConstructed = true;
    };
    viewApi.createTexture = [](void* item, const void*) {
        CHECK(item == &texture && textureConstructed);
        textureConstructed = false;
        return textureReady;
    };
    mapApi.copyCameraFrom = [](void* dst, void* src, const void*) {
        CHECK(textureReady && src == &camera && dst == &nextCamera);
        cameraCopied = true;
    };
    mapApi.eventsMask = [](void* item, int mask, const void*) {
        CHECK(item == &nextCamera && mask == 0);
        eventsDisabled = true;
    };
    viewApi.setCameraTarget = [](void* item, void* target, const void*) {
        CHECK(cameraCopied && urpCopied && item == &nextCamera && target == &texture);
        cameraConfigured = true;
    };
    viewApi.setPanelTarget = [](void* item, void* target, const void*) {
        CHECK(item == &nextPanel && target == &texture);
        panelTarget = true;
    };
    viewApi.setClearFlags = [](void* item, bool value, const void*) {
        CHECK(item == &nextPanel && !value);
        clearColorDisabled = true;
    };
    viewApi.setDepthClear = [](void* item, bool value, const void*) {
        CHECK(item == &nextPanel && value);
        panelConfigured = true;
    };
    bootstrapApi.setObjectActive = [](void* item, bool active, const void*) {
        CHECK(item == &uiActive || item == &activeCameraGetter);
        if (active) CHECK(panelBound && layoutBound && cameraConfigured && panelConfigured);
        *static_cast<bool*>(item) = active;
    };
    bootstrapApi.addComponent = [](void* item, void* type, const void*) -> void* {
        CHECK(!uiActive && !activeCameraGetter);
        if (item == &uiActive && type == &document) return &nextDocument;
        CHECK(item == &activeCameraGetter && type == &camera);
        return &nextCamera;
    };
    sessionApi.cloneObject = [](void* item, const void*) -> void* {
        CHECK(item == &panel);
        return reusePanel ? &panel : &nextPanel;
    };
    pointerApi.allocObject = [](const void*) -> void* {
        ++textureAllocations;
        return missing == &texture ? nullptr : &texture;
    };
    sessionApi.setPanelSettings = [](void* item, void* settings, const void*) {
        CHECK(item == &nextDocument && settings == &nextPanel);
        panelBound = true;
    };
    bootstrapApi.getVisualTreeAsset = [](void* item, const void*) -> void* {
        CHECK(item == &document);
        return &layout;
    };
    bootstrapApi.setVisualTreeAsset = [](void* item, void* asset, const void*) {
        CHECK(item == &nextDocument && asset == &layout);
        layoutBound = true;
    };
}

void InitView(SecondaryBootstrap& view, const ViewSource& source) {
    uiActive = activeCameraGetter = true;
    view.uiObject = &uiActive;
    view.secondaryCameraObject = &activeCameraGetter;
    view.hostDocument = source.document;
}
} // namespace

namespace shared_engine {
void Log(const char* message) { messages.emplace_back(message); }
void* UnityType(void* type) { return type; }
bool IsInstanceAlive(void* item, void*) { return item && item != missing; }
void SyncUrpCameraData(void* source, void* destination, int slot) {
    CHECK(slot == 1 && source == &camera && destination == &nextCamera);
    urpCopied = true;
}
} // namespace shared_engine

int main() {
    InstallApi();
    for (auto* unavailable : {&root, &document, &camera, &panel}) {
        missing = unavailable;
        CHECK(!ReadViewSource());
    }
    missing = nullptr;
    width = 0;
    CHECK(!ReadViewSource());
    width = 7680;
    const auto source = ReadViewSource();
    CHECK(source);
    reusePanel = true;
    SecondaryBootstrap invalid{};
    InitView(invalid, *source);
    CHECK(!PrepareViewGraphics(1, invalid, *source));
    CHECK(!invalid.secondaryPanel && !uiActive && !activeCameraGetter && textureAllocations == 0);
    reusePanel = false;
    for (auto* unavailable : {&nextCamera, &nextDocument, &nextPanel, &texture}) {
        missing = unavailable;
        SecondaryBootstrap partial{};
        InitView(partial, *source);
        CHECK(!PrepareViewGraphics(1, partial, *source));
        CHECK(!partial.texture && !uiActive && !activeCameraGetter);
    }
    missing = nullptr;
    SecondaryBootstrap failed{};
    InitView(failed, *source);
    CHECK(!PrepareViewGraphics(1, failed, *source));
    CHECK(messages.size() == 2);
    CHECK(messages[0] == "view=texture_alloc_failed session=B expected=3840x2160");
    CHECK(messages[1] == "view=texture_create_failed session=B expected=3840x2160");
    CHECK(failed.secondaryPanel == &nextPanel && failed.texture == &texture);
    CHECK(failed.secondaryDocument == &nextDocument && failed.secondaryCamera == &nextCamera);
    CHECK(!cameraConfigured && !panelConfigured && !uiActive && !activeCameraGetter);
    CHECK(!cameraCopied && !eventsDisabled && !panelTarget && !clearColorDisabled);
    textureReady = true;
    SecondaryBootstrap view{};
    InitView(view, *source);
    CHECK(PrepareViewGraphics(1, view, *source));
    CHECK(cameraConfigured && panelConfigured && !panelBound && !layoutBound);
    CHECK(cameraCopied && eventsDisabled && panelTarget && clearColorDisabled);
    CHECK(!uiActive && !activeCameraGetter);
    ActivateViewGraphics(view);
    CHECK(uiActive && activeCameraGetter && panelBound && layoutBound);
    CHECK(messages.size() == 2);
}
