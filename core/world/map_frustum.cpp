#include "map_state.h"
#include "world_state.h"
#include "presentation/view_state.h"
#include "presentation/renderers/gdi_presenter.h"
#include "sessions/session_state.h"
#include "sessions/ui_state.h"
#include <algorithm>
#include <cmath>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

void UpdateFrustum(int s) {
    if (!IsSecondarySession(s) || !secondaryFbeServices[s] || !mapApiReady || !viewInstancesApiReady || !worlds[s].created
        || !IsInstanceAlive(bootstraps[s].secondaryCamera, viewApi.cameraClass)) {
        return;
    }
    if (!SessionMapFocus(s) && !hoveredFrustumElements[s] && !pressedFrustumElements[s]) {
        return;
    }
    void* frustum = viewApi.target(secondaryFbeServices[s]);
    if (!frustum) return;
    void* cameraS = bootstraps[s].secondaryCamera;
    auto& m = worlds[s];
    const int sessionLayerIdx = SessionLayer(s);

    auto leaveHover = [s]() {
        if (hoveredFrustumElements[s]) {
            void* prevItem = viewApi.target(hoveredFrustumElements[s]);
            viewApi.release(hoveredFrustumElements[s]);
            hoveredFrustumElements[s] = nullptr;
            if (viewApi.isAlive(prevItem, nullptr)) {
                mapApi.frustumOnMouseExit(prevItem, nullptr);
            }
        }
        if (pressedFrustumElements[s]) {
            viewApi.release(pressedFrustumElements[s]);
            pressedFrustumElements[s] = nullptr;
        }
        // Keep tracking a held button across UI overlays so leaving UI onto a border cannot forge a click.
        prevFrustumLeftButton[s] = worlds[s].buttons[0].isDown;
    };

    void* arrowObj = nullptr;
    api.fieldGetValue(frustum, mapApi.frustumArrowField, &arrowObj);
    if (viewApi.isAlive(arrowObj, nullptr)) {
        void* arrowElem = worldApi.componentGameObject(arrowObj, nullptr);
        if (viewApi.isAlive(arrowElem, nullptr) && worldApi.getObjectLayer(arrowElem, nullptr) != sessionLayerIdx) {
            ApplyLayerToHierarchy(arrowElem, sessionLayerIdx);
        }
    }

    Vec3 screenPos{};
    if (!m.show || !SessionMapFocus(s) || m.pointerOverUi || !SessionMapPosition(s, screenPos)) {
        leaveHover();
        return;
    }
    screenPos.z = viewInstancesApi.nearClipPlane(cameraS, nullptr);
    const Vec3 worldPos = mapApi.screenToWorld(cameraS, screenPos, nullptr);
    if (!std::isfinite(worldPos.x) || !std::isfinite(worldPos.y)) {
        leaveHover();
        return;
    }

    void* destTarget = nullptr;
    for (void* fieldPtr : mapApi.frustumShapeFields) {
        void* shapeObj = nullptr;
        api.fieldGetValue(frustum, fieldPtr, &shapeObj);
        if (!viewApi.isAlive(shapeObj, nullptr) || !mapApi.isBehaviourEnabled(shapeObj, nullptr)) continue;
        void* objPtr = worldApi.componentGameObject(shapeObj, nullptr);
        if (!viewApi.isAlive(objPtr, nullptr) || !mapApi.isObjectActiveInHierarchy(objPtr, nullptr)) continue;
        void* collider = nullptr;
        api.fieldGetValue(shapeObj, mapApi.frustumColliderField, &collider);
        if (!viewApi.isAlive(collider, nullptr) || !mapApi.isBehaviourEnabled(collider, nullptr)) continue;
        void* transform = viewInstancesApi.objectTransform(objPtr, nullptr);
        if (!transform) continue;
        const Vec3 local = mapApi.worldToLocal(transform, worldPos, nullptr);
        if (std::fabs(local.x) <= 0.5f && std::fabs(local.y) <= 0.5f) {
            destTarget = shapeObj;
            break;
        }
    }

    void* prevItem = hoveredFrustumElements[s] ? viewApi.target(hoveredFrustumElements[s]) : nullptr;
    if (prevItem != destTarget) {
        if (hoveredFrustumElements[s]) {
            viewApi.release(hoveredFrustumElements[s]);
            hoveredFrustumElements[s] = nullptr;
        }
        if (viewApi.isAlive(prevItem, nullptr)) {
            mapApi.frustumOnMouseExit(prevItem, nullptr);
        }
        if (destTarget) {
            hoveredFrustumElements[s] = viewApi.keepWeak(destTarget, false);
            mapApi.frustumOnMouseEnter(destTarget, nullptr);
            if (!secondaryFrustumHoverObserved) {
                secondaryFrustumHoverObserved = true;
                LogVerbose("map=border_hover");
            }
        }
    }
    if (destTarget) {
        mapApi.frustumOnMouseOver(destTarget, nullptr);
    }

    const bool leftButton = m.buttons[0].isDown;
    if (leftButton && !prevFrustumLeftButton[s]) {
        if (pressedFrustumElements[s]) {
            viewApi.release(pressedFrustumElements[s]);
            pressedFrustumElements[s] = nullptr;
        }
        if (destTarget) {
            pressedFrustumElements[s] = viewApi.keepWeak(destTarget, false);
            mapApi.frustumOnMouseDown(destTarget, nullptr);
        }
    } else if (!leftButton && prevFrustumLeftButton[s]) {
        void* pressedList = pressedFrustumElements[s] ? viewApi.target(pressedFrustumElements[s]) : nullptr;
        if (pressedFrustumElements[s]) {
            viewApi.release(pressedFrustumElements[s]);
            pressedFrustumElements[s] = nullptr;
        }
        if (destTarget && pressedList == destTarget) {
            mapApi.frustumOnMouseUpAsButton(destTarget, nullptr);
            if (!secondaryFrustumClickObserved) {
                secondaryFrustumClickObserved = true;
                LogVerbose("map=border_click");
            }
        }
    }
    prevFrustumLeftButton[s] = leftButton;
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
