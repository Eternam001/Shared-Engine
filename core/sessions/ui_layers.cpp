#include "ui_state.h"
#include "session_state.h"
#include "presentation/view_state.h"

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

namespace {

std::array<UiLayout, MAX_SESSIONS> uiLayouts{};
std::array<void*, MAX_SESSIONS> sessionLayersHandles{};
std::array<void*, LAYER_COUNT> hostOriginalLayers{};
bool hostOriginalsInit = false;
void* hostLayersHandle = nullptr;
int activeVisualLayers = 0;

bool BuildLayers(int s, UiLayout& layout) {
    if (!IsSecondarySession(s)) return false;
    void* exception = nullptr;
    void* hostList = nullptr;
    if (hostLayersHandle) {
        hostList = viewApi.target(hostLayersHandle);
    } else {
        pointerApi.readStatic(uiApi.listField, &hostList);
        if (!hostList) return false;
        hostLayersHandle = viewApi.keep(hostList, false);
        if (!hostLayersHandle) return false;
    }
    if (!hostList) return false;
    void* listClass = api.objectGetClass(hostList);
    const void* ctorMethod = viewApi.method(listClass, ".ctor", 0);
    const void* added = viewApi.method(listClass, "Add", 1);
    if (!ctorMethod || !added) return false;
    layout.listPtr = pointerApi.allocObject(listClass);
    if (!layout.listPtr) return false;
    sessionLayersHandles[s] = viewApi.keep(layout.listPtr, true);
    if (!sessionLayersHandles[s]) return false;
    pointerApi.invoke(ctorMethod, layout.listPtr, nullptr, &exception);
    if (exception) return false;

    // Preserve the original host descriptors so slot 0 can be restored after the last view closes.
    for (size_t i = 0; i < layout.visualLayers.size(); ++i) {
        void* original = nullptr;
        void* nameStr = nullptr;
        int orderVal = -1;
        if (hostOriginalsInit) {
            original = hostOriginalLayers[i];
        } else {
            pointerApi.readStatic(uiApi.layerFields[i], &original);
        }
        if (!original || api.objectGetClass(original) != uiApi.visualLayerClass) return false;
        api.fieldGetValue(original, uiApi.layerOrderField, &orderVal);
        api.fieldGetValue(original, uiApi.layerNameField, &nameStr);
        if (orderVal != static_cast<int>(i) || !nameStr) return false;
        void* layerObj = pointerApi.allocObject(uiApi.visualLayerClass);
        if (!layerObj) return false;
        void* description[]{&orderVal, nameStr};
        pointerApi.invoke(uiApi.layerCtor, layerObj, description, &exception);
        if (exception) return false;
        void* entryItem[]{layerObj};
        pointerApi.invoke(added, layout.listPtr, entryItem, &exception);
        if (exception) return false;
        layout.visualLayers[i] = layerObj;
        layout.originalLayers[i] = original;
    }
    if (!hostOriginalsInit) {
        hostOriginalLayers = layout.originalLayers;
        hostOriginalsInit = true;
    }
    return true;
}

} // namespace

int ActiveLayerSlot() noexcept { return activeVisualLayers; }

bool PrepareSecondaryLayers(int s) {
    auto* opt = SessionOptionsFor(s);
    if (!opt) return false;
    UiLayout newObj{};
    if (!BuildLayers(s, newObj)) {
        if (sessionLayersHandles[s]) {
            viewApi.release(sessionLayersHandles[s]);
            sessionLayersHandles[s] = nullptr;
        }
        Log("ui=layers_unavailable");
        return false;
    }
    uiLayouts[s] = newObj;
    InterlockedExchangePointer(&opt->layout, &uiLayouts[s]);
    LogVerbose("ui=layers_isolated");
    return true;
}

void ReleaseSecondaryLayers(int s) {
    if (!IsSecondarySession(s)) return;
    if (activeVisualLayers == s) {
        SwitchVisualLayers(0);
    }
    if (auto* opt = SessionOptionsFor(s)) {
        InterlockedExchangePointer(&opt->layout, nullptr);
    }
    if (sessionLayersHandles[s]) {
        viewApi.release(sessionLayersHandles[s]);
        sessionLayersHandles[s] = nullptr;
    }
    uiLayouts[s] = {};
}

void SwitchVisualLayers(int destTarget) {
    if (!IsValidSession(destTarget) || destTarget == activeVisualLayers || !hostLayersHandle) return;
    if (IsSecondarySession(destTarget)) {
        if (!sessionLayersHandles[destTarget]) return;
        const auto& visualLayers = uiLayouts[destTarget].visualLayers;
        for (size_t i = 0; i < visualLayers.size(); ++i) {
            uiApi.writeStatic(uiApi.layerFields[i], visualLayers[i]);
        }
        uiApi.writeStatic(uiApi.listField, viewApi.target(sessionLayersHandles[destTarget]));
        activeVisualLayers = destTarget;
        return;
    }
    if (!hostOriginalsInit) return;
    for (size_t i = 0; i < hostOriginalLayers.size(); ++i) {
        uiApi.writeStatic(uiApi.layerFields[i], hostOriginalLayers[i]);
    }
    uiApi.writeStatic(uiApi.listField, viewApi.target(hostLayersHandle));
    activeVisualLayers = 0;
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
