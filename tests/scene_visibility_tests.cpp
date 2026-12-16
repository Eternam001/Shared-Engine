#include "presentation/view_state.h"
#include "sessions/session_state.h"
#include "sessions/ui_state.h"
#include "world/map_state.h"
#include "world/world_state.h"
#include "test_check.h"
#include <limits>
#include <string>

namespace {
using namespace shared_engine;
int camera, frustum, hovered, held, sibling, arrow;
int releases, exits, projections;
bool focused, hasPosition, expired;
Vec3 projected{};

void ResetSelection() {
    hoveredFrustumElements[1] = &hovered;
    pressedFrustumElements[1] = &held;
    prevFrustumLeftButton[1] = true;
    releases = exits = projections = 0;
}

void VerifyClear(int expectedProjections) {
    UpdateFrustum(1);
    CHECK(releases == 2 && exits == (expired ? 0 : 1));
    CHECK(projections == expectedProjections);
    CHECK(!hoveredFrustumElements[1] && !pressedFrustumElements[1] && !prevFrustumLeftButton[1]);
    CHECK(hoveredFrustumElements[2] == &sibling);
    UpdateFrustum(1);
    CHECK(releases == 2 && exits == (expired ? 0 : 1));
}

struct Shape {
    float center;
    bool active = true;
    int references = 0;
    std::string events{};
};

void VerifyBorderClicks() {
    Shape disabled{0, false}, left{0}, right{1};
    int collider;
    expired = false;
    secondaryFrustumHoverObserved = secondaryFrustumClickObserved = true;
    mapApi.frustumShapeFields = {nullptr, &disabled, &left, &right};
    mapApi.frustumColliderField = &collider;
    api.fieldGetValue = [](void* item, void* field, void* out) {
        if (item == &frustum) *static_cast<void**>(out) = field == &arrow ? nullptr : field;
        else {
            CHECK(field == mapApi.frustumColliderField);
            *static_cast<void**>(out) = item;
        }
    };
    viewApi.keepWeak = [](void* item, bool resurrect) {
        CHECK(!resurrect);
        ++static_cast<Shape*>(item)->references;
        return item;
    };
    viewApi.release = [](void* item) { CHECK(--static_cast<Shape*>(item)->references >= 0); };
    mapApi.isBehaviourEnabled = [](void* item, const void*) { return static_cast<Shape*>(item)->active; };
    mapApi.isObjectActiveInHierarchy = [](void*, const void*) { return true; };
    worldApi.componentGameObject = [](void* item, const void*) { return item; };
    viewInstancesApi.objectTransform = [](void* item, const void*) { return item; };
    mapApi.worldToLocal = [](void* item, Vec3 point, const void*) {
        point.x -= static_cast<Shape*>(item)->center;
        return point;
    };
    mapApi.frustumOnMouseEnter = [](void* item, const void*) { static_cast<Shape*>(item)->events += "enter "; };
    mapApi.frustumOnMouseOver = [](void* item, const void*) { static_cast<Shape*>(item)->events += "over "; };
    mapApi.frustumOnMouseExit = [](void* item, const void*) { static_cast<Shape*>(item)->events += "exit "; };
    mapApi.frustumOnMouseDown = [](void* item, const void*) { static_cast<Shape*>(item)->events += "down "; };
    mapApi.frustumOnMouseUpAsButton = [](void* item, const void*) { static_cast<Shape*>(item)->events += "click "; };
    auto move = [](float x, float y, bool down) {
        projected = {x, y, 0};
        worlds[1].buttons[0].isDown = down;
        UpdateFrustum(1);
    };

    move(-0.5f, 0.5f, true);
    move(0, 0, true);
    CHECK(left.references == 2);
    move(0, 0, false);
    CHECK(left.events == "enter over down over over click " && left.references == 1);
    left.events.clear();
    move(0, 0, true);
    move(1, 0, false);
    CHECK(left.events == "over down exit " && left.references == 0);
    CHECK(right.events == "enter over " && right.references == 1);
    move(1, -0.501f, false);
    CHECK(right.events == "enter over exit " && right.references == 0);
    CHECK(disabled.events.empty() && disabled.references == 0);
    CHECK(!hoveredFrustumElements[1] && !pressedFrustumElements[1] && hoveredFrustumElements[2] == &sibling);

    // Dragging off a UI overlay onto a map border while holding left-click must not click the border.
    left.events.clear();
    worlds[1].pointerOverUi = true;
    move(0, 0, true);
    worlds[1].pointerOverUi = false;
    move(0, 0, true);
    move(0, 0, false);
    CHECK(left.events == "enter over over " && left.references == 1);
    move(0, -0.501f, false);
    CHECK(left.references == 0);
}
}

namespace shared_engine {
bool IsInstanceAlive(void* item, void*) { return item == &camera; }
bool SessionMapFocus(int slot) { CHECK(slot == 1); return focused; }
bool SessionMapPosition(int slot, Vec3& position) {
    CHECK(slot == 1);
    position = {10, 20, 0};
    return hasPosition;
}
void ApplyLayerToHierarchy(void*, int, unsigned*, unsigned*, bool) { CHECK(false); }
void Log(const char*) { CHECK(false); }
}

int main() {
    using namespace shared_engine;
    secondaryFbeServices[1] = &frustum;
    hoveredFrustumElements[2] = &sibling;
    bootstraps[1].secondaryCamera = &camera;
    worlds[1].created = worlds[1].show = true;
    mapApiReady = viewInstancesApiReady = true;
    mapApi.frustumArrowField = &arrow;
    api.fieldGetValue = [](void* item, void* field, void* out) {
        CHECK(item == &frustum && field == &arrow);
        *static_cast<void**>(out) = nullptr;
    };
    viewApi.isAlive = [](void* item, const void*) { return item && !(expired && item == &hovered); };
    viewApi.target = [](void* ref) { return ref; };
    viewApi.release = [](void* ref) { CHECK(ref == &hovered || ref == &held); ++releases; };
    mapApi.frustumOnMouseExit = [](void* item, const void*) { CHECK(item == &hovered); ++exits; };
    viewInstancesApi.nearClipPlane = [](void* item, const void*) { CHECK(item == &camera); return 0.125f; };
    mapApi.screenToWorld = [](void* item, Vec3 point, const void*) {
        CHECK(item == &camera && point.x == 10 && point.y == 20 && point.z == 0.125f);
        ++projections;
        return projected;
    };
    ResetSelection();
    UpdateFrustum(0);
    UpdateFrustum(MAX_SESSIONS);
    CHECK(!releases && !exits);
    VerifyClear(0);
    focused = true;
    ResetSelection();
    VerifyClear(0);
    hasPosition = true;
    worlds[1].pointerOverUi = true;
    ResetSelection();
    VerifyClear(0);
    worlds[1].pointerOverUi = false;
    projected.x = std::numeric_limits<float>::quiet_NaN();
    ResetSelection();
    VerifyClear(1);
    expired = true;
    projected = {0, std::numeric_limits<float>::infinity(), 0};
    ResetSelection();
    VerifyClear(1);
    VerifyBorderClicks();
}
