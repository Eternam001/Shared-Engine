#include "view_state.h"
#include "sessions/session_state.h"
#include "sessions/ui_state.h"
#include <cstring>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

namespace {

const void* FindReadbackRequest(void* klass) {
    if (!klass) {
        return nullptr;
    }
    void* cursor = nullptr;
    while (const void* method = viewApi.methods(klass, &cursor)) {
        if (std::strcmp(viewApi.methodName(method), "Request") != 0 || viewApi.paramCount(method) != 4) {
            continue;
        }
        void* enumClass = viewApi.classFromType(viewApi.parameter(method, 2));
        if (enumClass && std::strcmp(api.classGetName(enumClass), "TextureFormat") == 0) {
            return method;
        }
    }
    return nullptr;
}

void* SafeGcTarget(void* handle) {
    return (handle && viewApi.rawTarget) ? viewApi.rawTarget(handle) : nullptr;
}

} // namespace

bool BindViewApi(HMODULE game) {
    if (!Resolve(game, "il2cpp_class_get_method_from_name", viewApi.method)
        || !Resolve(game, "il2cpp_class_get_methods", viewApi.methods)
        || !Resolve(game, "il2cpp_method_get_name", viewApi.methodName)
        || !Resolve(game, "il2cpp_method_get_param_count", viewApi.paramCount)
        || !Resolve(game, "il2cpp_method_get_param", viewApi.parameter)
        || !Resolve(game, "il2cpp_class_from_type", viewApi.classFromType)
        || !Resolve(game, "il2cpp_gchandle_new", viewApi.keep)
        || !Resolve(game, "il2cpp_gchandle_new_weakref", viewApi.keepWeak)
        || !Resolve(game, "il2cpp_gchandle_get_target", viewApi.rawTarget)
        || !Resolve(game, "il2cpp_gchandle_free", viewApi.release)) {
        return false;
    }
    // In 3.7.14.18, il2cpp_gchandle_get_target(0) dereferences address 0x20.
    viewApi.target = &SafeGcTarget;
    viewApi.cameraClass = FindClass("UnityEngine", "Camera");
    viewApi.panelClass = FindClass("UnityEngine.UIElements", "PanelSettings");
    viewApi.renderTextureClass = FindClass("UnityEngine", "RenderTexture");
    void* unityObject = FindClass("UnityEngine", "Object");
    void* texture = FindClass("UnityEngine", "Texture");
    void* behaviour = FindClass("UnityEngine", "Behaviour");
    void* panelRenderCount = FindClass("UnityEngine.UIElements", "UIElementsRuntimeUtility");
    void* asyncReadback = FindClass("UnityEngine.Rendering", "AsyncGPUReadback");
    void* readback = FindClass("UnityEngine.Rendering", "AsyncGPUReadbackRequest");
    Resolve(game, "il2cpp_resolve_icall", viewApi.resolveIcall);
    // The 3.8 client strips AsyncGPUReadback.Request(Texture, ...). Native D3D12 can run without it.
    BindMethod(FindReadbackRequest(asyncReadback), viewApi.request);
    viewApi.clearDepth = nullptr;
    if (viewApi.panelClass) {
        BindMethod(viewApi.panelClass, "get_clearDepthStencil", 0, viewApi.clearDepth);
    }
    if (void* dotween = FindClass("DG.Tweening", "DOTween")) {
        BindMethod(dotween, "SetTweensCapacity", 2, viewApi.setDotweenCapacity);
    }
    if (void* app = FindClass("UnityEngine", "Application")) {
        BindMethod(app, "SetStackTraceLogType", 2, viewApi.setStackTraceLogType);
    }
    if (void* qualitySettings = FindClass("UnityEngine", "QualitySettings")) {
        BindMethod(qualitySettings, "get_streamingMipmapsActive", 0, viewApi.getMipmapStreamingActive);
        BindMethod(qualitySettings, "set_streamingMipmapsActive", 1, viewApi.setMipmapStreamingActive);
        BindMethod(qualitySettings, "get_streamingMipmapsMemoryBudget", 0, viewApi.getMipmapStreamingBudget);
        BindMethod(qualitySettings, "set_streamingMipmapsMemoryBudget", 1, viewApi.setMipmapStreamingBudget);
        BindMethod(qualitySettings, "get_streamingMipmapsMaxLevelReduction", 0, viewApi.getMipmapStreamingMaxReduction);
        BindMethod(qualitySettings, "set_streamingMipmapsMaxLevelReduction", 1, viewApi.setMipmapStreamingMaxReduction);
    }
    return BindMethod(unityObject, "op_Implicit", 1, viewApi.isAlive)
        && BindMethod(viewApi.cameraClass, "get_targetTexture", 0, viewApi.cameraTexture)
        && BindMethod(viewApi.panelClass, "get_targetTexture", 0, viewApi.panelTexture)
        && BindMethod(texture, "get_width", 0, viewApi.width)
        && BindMethod(texture, "get_height", 0, viewApi.height)
        && BindMethod(FindClass("UnityEngine", "SystemInfo"), "get_graphicsDeviceType", 0, viewApi.graphicsDeviceType)
        && BindMethod(FindClass("UnityEngine", "Screen"), "get_fullScreenMode", 0, viewApi.screenMode)
        && BindMethod(FindClass("UnityEngine", "Application"), "get_targetFrameRate", 0, viewApi.targetFrameRate)
        && BindMethod(FindClass("UnityEngine", "Application"), "set_targetFrameRate", 1, viewApi.setTargetFrameRate)
        && BindMethod(FindClass("UnityEngine", "Application"), "set_backgroundLoadingPriority", 1, viewApi.setBackgroundLoadingPriority)
        && BindMethod(FindClass("UnityEngine", "QualitySettings"), "get_vSyncCount", 0, viewApi.currentVsync)
        && BindMethod(FindClass("UnityEngine", "QualitySettings"), "set_asyncUploadTimeSlice", 1, viewApi.setAsyncUploadTimeSlice)
        && BindMethod(viewApi.cameraClass, "get_pixelWidth", 0, viewApi.cameraWidth)
        && BindMethod(viewApi.cameraClass, "get_pixelHeight", 0, viewApi.cameraHeight)
        && BindMethod(viewApi.cameraClass, "set_targetTexture", 1, viewApi.setCameraTarget)
        && BindMethod(viewApi.panelClass, "set_targetTexture", 1, viewApi.setPanelTarget)
        && BindMethod(viewApi.panelClass, "get_clearColor", 0, viewApi.setClearColor)
        && BindMethod(viewApi.panelClass, "set_clearColor", 1, viewApi.setClearFlags)
        && BindMethod(viewApi.panelClass, "set_clearDepthStencil", 1, viewApi.setDepthClear)
        && BindMethod(behaviour, "get_enabled", 0, viewApi.activeCameraGetter)
        && BindMethod(behaviour, "set_enabled", 1, viewApi.activeCamera)
        && BindMethod(panelRenderCount, "RenderPanel", 2, viewApi.renderPanel)
        && BindMethod(viewApi.renderTextureClass, ".ctor", 3, viewApi.constructTexture)
        && BindMethod(viewApi.renderTextureClass, "Create", 0, viewApi.createTexture)
        && BindMethod(unityObject, "Destroy", 1, viewApi.destroyObject)
        && BindMethod(readback, "WaitForCompletion", 0, viewApi.waitForReadback)
        && BindMethod(readback, "get_done", 0, viewApi.done)
        && BindMethod(readback, "get_hasError", 0, viewApi.hasError)
        && BindMethod(readback, "get_layerCount", 0, viewApi.layers)
        && BindMethod(readback, "get_layerDataSize", 0, viewApi.layerBytes)
        && BindMethod(readback, "GetDataRaw", 1, viewApi.pixels);
}

bool BindViewInstancesApi(HMODULE gameModule) {
    size_t (*fieldOffset)(void*) = nullptr;
    if (!Resolve(gameModule, "il2cpp_field_get_offset", fieldOffset)) return false;
    void* parameters = FindClass("UnityEngine.ResourceManagement.ResourceProviders", "InstantiationParameters");
    void* parentField = parameters ? api.classGetFieldFromName(parameters, "m_Parent") : nullptr;
    viewInstancesApi.transformClass = FindClass("UnityEngine", "Transform");
    void* canvas = bootstrapApi.canvasClass;
    return parentField && fieldOffset(parentField) == offsetof(InstanceParameters, parent) + 16
        && viewInstancesApi.transformClass
        && BindMethod(bootstrapApi.objectClass, "get_transform", 0, viewInstancesApi.objectTransform)
        && BindMethod(canvas, "get_isRootCanvas", 0, viewInstancesApi.isRootCanvas)
        && BindMethod(canvas, "get_renderMode", 0, viewInstancesApi.canvasRenderMode)
        && BindMethod(canvas, "get_worldCamera", 0, viewInstancesApi.canvasCamera)
        && BindMethod(canvas, "get_planeDistance", 0, viewInstancesApi.canvasDistance)
        && BindMethod(canvas, "set_planeDistance", 1, viewInstancesApi.setCanvasDistance)
        && BindMethod(viewApi.cameraClass, "get_nearClipPlane", 0, viewInstancesApi.nearClipPlane)
        && BindMethod(viewApi.cameraClass, "get_farClipPlane", 0, viewInstancesApi.farClipPlane);
}

bool BindViewCompositionApi(HMODULE gameModule) {
    auto& composition = viewCompositionApi;
    return Resolve(gameModule, "il2cpp_array_new", composition.allocArray)
        && Resolve(gameModule, "il2cpp_gc_wbarrier_set_field", composition.writeArrayElement)
        && BindMethod(viewInstancesApi.transformClass, "SetParent", 2, composition.parent);
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
