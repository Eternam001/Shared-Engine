#include "runtime/runtime_state.h"
#include "presentation/view_state.h"
#include "sessions/session_state.h"
#include "sessions/ui_state.h"
#include "sessions/options_state.h"
#include "world/map_state.h"
#include "world/world_state.h"
#include <client_symbols_generated.h>
#include <algorithm>
#include <cstring>

namespace shared_engine {

namespace {

std::uint8_t* FindUniqueBoehmExpansionClamp(HMODULE game) noexcept {
    if (!game) return nullptr;
    auto* base = reinterpret_cast<std::uint8_t*>(game);
    // Unity's bdwgc GC_collect_or_expand clamps every heap expansion to 0x1000 blocks (16 MiB).
    // With multiple accounts sharing a low initial heap, each +16 MiB step triggers a full
    // stop-the-world collection (100-320 ms). Locate the exact 3-immediate sequence in .text.
    static constexpr std::uint8_t kHead[24]{
        0x48, 0x8d, 0x1c, 0x07,                         // lea rbx, [rdi + rax]
        0x48, 0x81, 0xfb, 0x00, 0x10, 0x00, 0x00,       // cmp rbx, 0x1000
        0x76, 0x45,                                     // jbe +0x45
        0x85, 0xed,                                     // test ebp, ebp
        0x74, 0x07,                                     // je +7
        0xb8, 0x04, 0x00, 0x00, 0x00,                   // mov eax, 4
        0xeb, 0x15,                                     // jmp +0x15
    };
    static constexpr std::uint8_t kTail[41]{
        0x48, 0x8d, 0x1c, 0x38,                         // lea rbx, [rax + rdi]
        0x48, 0x81, 0xfb, 0x00, 0x10, 0x00, 0x00,       // cmp rbx, 0x1000
        0x76, 0x13,                                     // jbe +0x13
        0x48, 0xb8, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x0f, 0x00,
        0x48, 0x3b, 0xd8,                               // cmp rbx, rax
        0x48, 0x0f, 0x47, 0xd8,                         // cmova rbx, rax
        0xeb, 0x05,                                     // jmp +5
        0xbb, 0x00, 0x10, 0x00, 0x00,                   // mov ebx, 0x1000
        0x48, 0x8b, 0xcb,                               // mov rcx, rbx
        0xe8,                                           // call GC_expand_hp_inner
    };
    constexpr std::size_t kTailOffset = 45;
    constexpr std::size_t kSpanSize = kTailOffset + sizeof(kTail);

    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 0x1000) return nullptr;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return nullptr;
        const DWORD imageSize = nt->OptionalHeader.SizeOfImage;
        if (imageSize < 0x1000) return nullptr;

        const auto* sections = IMAGE_FIRST_SECTION(nt);
        std::uint8_t* found = nullptr;
        for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
            const auto& sec = sections[i];
            if ((sec.Characteristics & IMAGE_SCN_MEM_EXECUTE) == 0) continue;
            if (std::memcmp(sec.Name, ".text\0\0\0", 8) != 0) continue;
            const std::size_t rva = sec.VirtualAddress;
            const std::size_t size = sec.Misc.VirtualSize ? sec.Misc.VirtualSize : sec.SizeOfRawData;
            if (rva >= imageSize || size < kSpanSize || size > imageSize - rva) continue;
            std::uint8_t* cur = base + rva;
            std::uint8_t* end = cur + size - kSpanSize;
            while (cur <= end) {
                auto* hit = static_cast<std::uint8_t*>(std::memchr(cur, kHead[0], static_cast<std::size_t>(end - cur + 1)));
                if (!hit) break;
                if (std::memcmp(hit, kHead, sizeof(kHead)) == 0
                    && std::memcmp(hit + kTailOffset, kTail, sizeof(kTail)) == 0) {
                    if (found) return nullptr; // Require a unique match.
                    found = hit;
                }
                cur = hit + 1;
            }
        }
        return found;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

} // namespace

void ConfigureBoehmMaxHeapExpansion(HMODULE game) noexcept {
    static std::atomic<bool> attempted{false};
    if (!game || attempted.exchange(true, std::memory_order_acq_rel)) return;

    std::uint8_t* match = FindUniqueBoehmExpansionClamp(game);
    if (!match) return;

    MEMORYSTATUSEX memory{};
    memory.dwLength = sizeof(memory);
    const std::uint64_t totalMiB = GlobalMemoryStatusEx(&memory)
        ? (memory.ullTotalPhys / (1024ULL * 1024ULL))
        : 16384ULL;
    const std::uint32_t maxBlocks = totalMiB >= 24576ULL ? 0x10000u
        : (totalMiB > 12288ULL ? 0x8000u : 0x4000u);

    constexpr std::size_t kPatchSpan = 85;
    constexpr std::size_t kImmOffsets[3]{7, 52, 78};
    DWORD oldProt = 0;
    if (!VirtualProtect(match, kPatchSpan, PAGE_EXECUTE_READWRITE, &oldProt)) return;
    for (const std::size_t off : kImmOffsets) {
        std::memcpy(match + off, &maxBlocks, sizeof(maxBlocks));
    }
    DWORD ignored = 0;
    VirtualProtect(match, kPatchSpan, oldProt, &ignored);
    FlushInstructionCache(GetCurrentProcess(), match, kPatchSpan);

    char msg[80]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "gc=max_expansion_mb=%u",
                static_cast<unsigned>(maxBlocks >> 8));
    Log(msg);
}

bool BindApi(HMODULE game) {
    return Resolve(game, "il2cpp_domain_get", api.domainGet)
        && Resolve(game, "il2cpp_domain_get_assemblies", api.domainGetAssemblies)
        && Resolve(game, "il2cpp_assembly_get_image", api.assemblyGetImage)
        && Resolve(game, "il2cpp_class_from_name", api.classFromName)
        && Resolve(game, "il2cpp_class_get_field_from_name", api.classGetFieldFromName)
        && Resolve(game, "il2cpp_class_get_name", api.classGetName)
        && Resolve(game, "il2cpp_class_get_parent", api.classGetParent)
        && Resolve(game, "il2cpp_object_get_class", api.objectGetClass)
        && Resolve(game, "il2cpp_field_get_value", api.fieldGetValue)
        && Resolve(game, "il2cpp_string_chars", api.stringChars)
        && Resolve(game, "il2cpp_string_length", api.stringLength);
}


void* FindClass(const char* space, const char* name) {
    void* domain = api.domainGet();
    if (!domain) {
        return nullptr;
    }
    size_t count = 0;
    const void** assemblies = api.domainGetAssemblies(domain, &count);
    for (size_t i = 0; assemblies && i < count; ++i) {
        const void* image = api.assemblyGetImage(assemblies[i]);
        if (image) {
            if (void* klass = api.classFromName(image, space, name)) {
                return klass;
            }
        }
    }
    return nullptr;
}


void* ReferenceField(void* object, void* klass, const char* name) {
    void* result = nullptr;
    if (void* field = api.classGetFieldFromName(klass, name)) {
        api.fieldGetValue(object, field, &result);
    }
    return result;
}

#ifdef DOFUS_SHARED_ENGINE

void* NestedType(void* parent, const char* nameStr) {
    if (parent) {
        void* iterCursor = nullptr;
        while (const void* clsPtr = pointerApi.nestedTypes(parent, &iterCursor)) {
            void* type = const_cast<void*>(clsPtr);
            if (std::strcmp(api.classGetName(type), nameStr) == 0) {
                return type;
            }
        }
    }
    return nullptr;
}


bool IsInstanceAlive(void* object, void* klass) {
    return object && api.objectGetClass(object) == klass && viewApi.isAlive(object, nullptr);
}


const void* MethodWithParameter(void* clsPtr, const char* nameStr, void* paramVal) {
    if (!clsPtr || !paramVal) {
        return nullptr;
    }
    void* iterCursor = nullptr;
    while (const void* methodInfo = viewApi.methods(clsPtr, &iterCursor)) {
        if (std::strcmp(viewApi.methodName(methodInfo), nameStr) == 0 && viewApi.paramCount(methodInfo) == 1
            && viewApi.classFromType(viewApi.parameter(methodInfo, 0)) == paramVal) {
            return methodInfo;
        }
    }
    return nullptr;
}


// The host provides LieApiComptes through host_hooks.h.


bool BindSessionApi() {
    sessionApi.compositorClass = FindClass("Core.Engine.Compositor", "GameCompositor");
    sessionApi.documentClass = FindClass("UnityEngine.UIElements", "UIDocument");
    sessionApi.linkClass = FindClass("Ankama.Launcher", "ZaapLink");
    sessionApi.secondaryConnectionClass = FindClass("", symbols::Session_SecondaryConnectionClass);
    sessionApi.chatServiceClass = FindClass("", symbols::Session_ChatServiceClass);
    sessionApi.chatProviderClass = FindClass("", symbols::Session_ChatCredentialsProviderClass);
    void* chatConn = FindClass("", symbols::Session_ChatConnectionClass);
    void* launcher = FindClass("Ankama.Launcher", "LauncherConnection");
    if (!launcher || !sessionApi.secondaryConnectionClass || !sessionApi.compositorClass || !chatConn
        || !sessionApi.chatServiceClass || !sessionApi.chatProviderClass) {
        return false;
    }
    sessionApi.staticPrimaryLink = api.classGetFieldFromName(launcher, "s_zaapLink");
    sessionApi.compositorBusField = api.classGetFieldFromName(sessionApi.compositorClass, symbols::Compositor_BusField);
    sessionApi.connectionBusField = api.classGetFieldFromName(sessionApi.secondaryConnectionClass, symbols::Session_SecondaryConnectionBusField);
    sessionApi.chatBusField = api.classGetFieldFromName(sessionApi.chatServiceClass, symbols::Session_ChatServiceBusField);
    sessionApi.chatProviderField = api.classGetFieldFromName(chatConn, "credentialsProvider");
    const auto linkClass = sessionApi.linkClass;
    const auto objectClass = FindClass("UnityEngine", "Object");
    return sessionApi.staticPrimaryLink && sessionApi.compositorBusField && sessionApi.connectionBusField
        && sessionApi.chatBusField && sessionApi.chatProviderField
        && BindMethod(sessionApi.documentClass, "get_gameObject", 0, sessionApi.documentObject)
        && BindMethod(sessionApi.documentClass, "get_panelSettings", 0, sessionApi.documentPanelSettings)
        && BindMethod(sessionApi.documentClass, "set_panelSettings", 1, sessionApi.setPanelSettings)
        && BindMethod(MethodWithParameter(objectClass, "Instantiate", objectClass), sessionApi.cloneObject)
        && BindMethod(linkClass, "get_opened", 0, sessionApi.isLinkOpen)
        && BindMethod(linkClass, "Start", 0, sessionApi.openLink)
        && BindMethod(linkClass, "Stop", 0, sessionApi.closeLink)
        && BindMethod(linkClass, "RequestApiToken", 1, sessionApi.token)
        && BindMethod(linkClass, "GetSetting", 1, sessionApi.setting)
        && BindMethod(linkClass, "GetUserInfo", 0, sessionApi.identityObj)
        && BindMethod(linkClass, "GetLanguage", 0, sessionApi.language)
        && BindMethod(linkClass, "IsUpdateAvailable", 0, sessionApi.update)
        && BindMethod(linkClass, "SetLanguage", 1, sessionApi.changeLanguage);
}


bool BindUiApi(HMODULE gameModule) {
    size_t (*fieldOffset)(void*) = nullptr;
    void* (*nextField)(void*, void**) = nullptr;
    int (*fieldFlags)(const void*) = nullptr;
    const void* (*getFieldType)(const void*) = nullptr;
    if (!Resolve(gameModule, "il2cpp_field_get_offset", fieldOffset)
        || !Resolve(gameModule, "il2cpp_field_static_set_value", uiApi.writeStatic)) return false;
    uiApi.busClass = FindClass("", symbols::Bus_Class);
    if (!uiApi.busClass) return false;

    constexpr std::array<const char*, 4> classes{
        symbols::Ui_LayerServiceClass, symbols::Ui_ThemeServiceClass,
        symbols::Ui_ScreenServiceClass, symbols::Ui_TooltipServiceClass
    };
    constexpr std::array<const char*, 4> fieldsList{
        symbols::Ui_LayerServiceBusField, symbols::Ui_ThemeServiceBusField,
        symbols::Ui_ScreenServiceBusField, symbols::Ui_TooltipServiceBusField
    };
    for (size_t i = 0; i < classes.size(); ++i) {
        auto& service = uiApi.services[i];
        service.clsPtr = FindClass("", classes[i]);
        if (!service.clsPtr) return false;
        service.busField = api.classGetFieldFromName(service.clsPtr, fieldsList[i]);
        if (!service.busField) return false;
    }
    if (fieldOffset(uiApi.services[0].busField) != 0x18) return false;
#ifdef SHARED_ENGINE_HAS_VIEWPORT_LAYOUT
    // The existing document owner also manages the world viewport and its four UI masks.
    void* viewport = uiApi.services[UiApi::viewportIndex].clsPtr;
    BindMethod(viewApi.cameraClass, "get_rect", 0, uiApi.viewportRect);
    uiApi.viewportCameraField = api.classGetFieldFromName(viewport, symbols::Ui_ViewportCameraField);
    uiApi.viewportApplyRect = viewApi.method(viewport, symbols::Ui_ViewportApplyRectMethod, 0);
    uiApi.viewportLayoutBars = viewApi.method(viewport, symbols::Ui_ViewportLayoutBarsMethod, 0);
    if (!uiApi.viewportCameraField || !uiApi.viewportApplyRect || !uiApi.viewportLayoutBars) {
        Log("view=viewport_bindings_missing");
    }
#endif
    void* viewsClass = FindClass("", symbols::Ui_ViewHubBaseClass);
    void* viewsBus = viewsClass ? api.classGetFieldFromName(viewsClass, symbols::Ui_ViewHubBusField) : nullptr;
    if (!viewsBus || fieldOffset(viewsBus) != 0x18) return false;

    void* layersService = uiApi.services[0].clsPtr;
    for (size_t i = 0; i < symbols::Ui_LayerStaticFields.size(); ++i) {
        uiApi.layerFields[i] = api.classGetFieldFromName(layersService, symbols::Ui_LayerStaticFields[i]);
        if (!uiApi.layerFields[i] || fieldOffset(uiApi.layerFields[i]) != i * sizeof(void*)) return false;
    }
    uiApi.listField = api.classGetFieldFromName(layersService, symbols::Ui_LayerListField);
    if (!uiApi.listField || fieldOffset(uiApi.listField) != offsetof(UiLayout, listPtr)) return false;
    uiApi.visualLayerClass = FindClass("Core.Services.UI.Common", "Layer");
    if (!uiApi.visualLayerClass) return false;
    uiApi.layerOrderField = api.classGetFieldFromName(uiApi.visualLayerClass, symbols::Ui_LayerOrderField);
    uiApi.layerNameField = api.classGetFieldFromName(uiApi.visualLayerClass, symbols::Ui_LayerNameField);
    uiApi.layerCtor = viewApi.method(uiApi.visualLayerClass, ".ctor", 2);
    uiApi.widgetsManagerClass = FindClass("", symbols::Ui_WidgetsManagerClass);
    if (uiApi.widgetsManagerClass) {
        uiApi.widgetsManagerField = api.classGetFieldFromName(uiApi.widgetsManagerClass, symbols::Ui_WidgetsManagerBackingField);
    }
    BindMethod(FindClass("UnityEngine.UIElements", "VisualElement"), "get_panel", 0, uiApi.visualElementPanel);
    BindMethod(uiApi.busClass, symbols::Bus_ResumeMethod, 0, uiApi.resumingNetworkBus);
    // Resolve the network bus pauseCount field from metadata (Int32 at +0x18 in the observed layout).
    uiApi.busPauseCountField = nullptr;
    void* int32Class = FindClass("System", "Int32");
    if (int32Class
        && Resolve(gameModule, "il2cpp_class_get_fields", nextField)
        && Resolve(gameModule, "il2cpp_field_get_flags", fieldFlags)
        && Resolve(gameModule, "il2cpp_field_get_type", getFieldType)) {
        void* iter = nullptr;
        while (void* f = nextField(uiApi.busClass, &iter)) {
            if ((fieldFlags(f) & 0x10) != 0) continue;
            if (viewApi.classFromType(getFieldType(f)) == int32Class && fieldOffset(f) == 0x18) {
                uiApi.busPauseCountField = f;
                break;
            }
        }
    }
    return uiApi.layerOrderField && fieldOffset(uiApi.layerOrderField) == 0x10
        && uiApi.layerNameField && uiApi.layerCtor;
}


bool BindBootstrapApi(HMODULE gameModule) {
    if (!Resolve(gameModule, "il2cpp_class_get_type", bootstrapApi.classType)
        || !Resolve(gameModule, "il2cpp_type_get_object", bootstrapApi.objectType)
        || !Resolve(gameModule, "il2cpp_string_new", bootstrapApi.str)
        || !Resolve(gameModule, "il2cpp_field_set_value", bootstrapApi.writeField)
        || !Resolve(gameModule, "il2cpp_field_set_value_object", bootstrapApi.writeRefField)
        || !Resolve(gameModule, "il2cpp_raise_exception", bootstrapApi.throwException)) {
        return false;
    }
    void* iterCursor = nullptr;
    while (const void* methodInfo = viewApi.methods(sessionApi.linkClass, &iterCursor)) {
        if (std::strcmp(viewApi.methodName(methodInfo), ".ctor") == 0 && viewApi.paramCount(methodInfo) == 1) {
            void* clsPtr = viewApi.classFromType(viewApi.parameter(methodInfo, 0));
            if (clsPtr && std::strcmp(api.classGetName(clsPtr), "ZaapClientParameters") == 0) {
                bootstrapApi.paramsClass = clsPtr;
                bootstrapApi.linkCtor = methodInfo;
                break;
            }
        }
    }
    bootstrapApi.objectClass = FindClass("UnityEngine", "GameObject");
    bootstrapApi.canvasClass = FindClass("UnityEngine", "Canvas");
    bootstrapApi.exceptionClass = FindClass("System", "InvalidOperationException");
    if (!bootstrapApi.linkCtor || !bootstrapApi.objectClass || !bootstrapApi.exceptionClass) {
        return false;
    }
    bootstrapApi.objectCtor = viewApi.method(bootstrapApi.objectClass, ".ctor", 1);
    bootstrapApi.exceptionCtor = viewApi.method(bootstrapApi.exceptionClass, ".ctor", 1);
    void* task = FindClass("Cysharp.Threading.Tasks", "UniTask");
    void* type = FindClass("System", "Type");
    return bootstrapApi.objectCtor && bootstrapApi.exceptionCtor
        && BindMethod(bootstrapApi.paramsClass, "Valid", 0, bootstrapApi.paramsValid)
        && BindMethod(FindClass("System", "String"), "op_Equality", 2, bootstrapApi.stringsEqual)
        && BindMethod(task, "get_Status", 0, bootstrapApi.taskState)
        && BindMethod(NestedType(task, "Awaiter"), "GetResult", 0, bootstrapApi.taskResult)
        && BindMethod(FindClass(symbols::Session_PrimaryUiTagNamespace, symbols::Session_PrimaryUiTagClass),
                      symbols::Session_PrimaryUiTagMethod, 0, bootstrapApi.primaryUiTag)
        && BindMethod(bootstrapApi.objectClass, "FindWithTag", 1, bootstrapApi.findObject)
        && BindMethod(MethodWithParameter(bootstrapApi.objectClass, "GetComponent", type), bootstrapApi.getComponent)
        && BindMethod(MethodWithParameter(bootstrapApi.objectClass, "AddComponent", type), bootstrapApi.addComponent)
        && BindMethod(bootstrapApi.objectClass, "get_activeSelf", 0, bootstrapApi.isObjectActive)
        && BindMethod(bootstrapApi.objectClass, "SetActive", 1, bootstrapApi.setObjectActive)
        && BindMethod(FindClass("UnityEngine", "Object"), "DontDestroyOnLoad", 1, bootstrapApi.keepObject)
        && BindMethod(sessionApi.documentClass, "get_visualTreeAsset", 0, bootstrapApi.getVisualTreeAsset)
        && BindMethod(sessionApi.documentClass, "set_visualTreeAsset", 1, bootstrapApi.setVisualTreeAsset)
        && BindMethod(viewApi.cameraClass, "get_main", 0, bootstrapApi.mainCamera)
        && BindMethod(bootstrapApi.canvasClass, "set_renderMode", 1, bootstrapApi.canvasRenderMode)
        && BindMethod(bootstrapApi.canvasClass, "set_worldCamera", 1, bootstrapApi.canvasCamera);
}


bool BindMapApi(HMODULE gameModule) {
    const void* (*getFieldType)(const void*) = nullptr;
    if (!Resolve(gameModule, "il2cpp_field_get_type", getFieldType)) return false;
    mapApi.camera.clsPtr = FindClass("", symbols::World_CameraControllerClass);
    mapApi.loading.clsPtr = FindClass("", symbols::World_MapLoaderClass);
    mapApi.cells.clsPtr = FindClass("Core.World", "InteractiveCellManager");
    mapApi.iterCursor.clsPtr = FindClass("", symbols::World_CursorServiceClass);
    mapApi.interaction.clsPtr = FindClass("", symbols::World_InteractionServiceClass);
    mapApi.worldMask.clsPtr = FindClass("", symbols::World_MaskServiceClass);
    mapApi.frustum.clsPtr = FindClass("", symbols::World_FrustumServiceClass);
    mapApi.combatPreviewClass = FindClass("", symbols::Fight_PreviewServiceClass);
    mapApi.networkPlacementClass = FindClass("", symbols::Fight_PlacementNetClass);
    mapApi.placementServiceClass = FindClass("", symbols::Fight_PlacementServiceClass);
    mapApi.combatTurnClass = FindClass("", symbols::Fight_TurnServiceClass);
    mapApi.combatResumeClass = FindClass("", symbols::Fight_ReconnectServiceClass);
    mapApi.delegateClass = FindClass("System", "Delegate");
    mapApi.cellSelectionClass = FindClass("", symbols::Fight_CellSelectionClass);
    mapApi.dragAndDropClass = FindClass("Core.UILogic.Components.DragAndDrop", "DragAndDropManipulator");
    mapApi.contextMenuClass = FindClass("Core.UILogic.Components.ContextMenu", "DofusContextualMenuService");
    mapApi.fhwUiMapClass = FindClass("", symbols::Ui_MapUiClass);
    mapApi.epaTransitionClass = FindClass("", symbols::World_MapTransitionClass);
    mapApi.eybTitleClass = FindClass("", symbols::Ui_WindowTitleServiceClass);
    mapApi.animator2DClass = FindClass("Ankama.Animations", "Animator2D");
    mapApi.urpCameraDataClass = FindClass("UnityEngine.Rendering.Universal", "UniversalAdditionalCameraData");
    mapApi.ewmEntityIconsClass = FindClass("", symbols::Entities_IconServiceClass);
    mapApi.exuTextsClass = FindClass("", symbols::Entities_FloatingTextServiceClass);
    void* ewkClass = FindClass("", symbols::Entities_IconPoolClass);
    void* ueClass = FindClass("", symbols::World_MapRendererClass);
    void* tuClass = FindClass("", symbols::World_MapDataClass);
    void* ttClass = FindClass("", symbols::World_PreviousMapDataClass);
    if (!mapApi.camera.clsPtr || !mapApi.loading.clsPtr || !mapApi.cells.clsPtr
        || !mapApi.iterCursor.clsPtr || !mapApi.interaction.clsPtr
        || !mapApi.worldMask.clsPtr || !mapApi.frustum.clsPtr || !mapApi.combatPreviewClass
        || !mapApi.networkPlacementClass || !mapApi.placementServiceClass
        || !mapApi.combatTurnClass || !mapApi.combatResumeClass
        || !mapApi.delegateClass || !mapApi.cellSelectionClass
        || !mapApi.dragAndDropClass || !mapApi.contextMenuClass
        || !mapApi.fhwUiMapClass || !mapApi.epaTransitionClass
        || !mapApi.eybTitleClass || !mapApi.animator2DClass
        || !mapApi.urpCameraDataClass || !mapApi.ewmEntityIconsClass
        || !mapApi.exuTextsClass || !ewkClass
        || !ueClass || !tuClass || !ttClass) {
        return false;
    }
    mapApi.camera.busField = api.classGetFieldFromName(mapApi.camera.clsPtr, symbols::World_CameraControllerBusField);
    mapApi.loading.busField = api.classGetFieldFromName(mapApi.loading.clsPtr, symbols::World_MapLoaderBusField);
    mapApi.cells.busField = api.classGetFieldFromName(mapApi.cells.clsPtr, symbols::World_InteractiveCellsBusField);
    mapApi.iterCursor.busField = api.classGetFieldFromName(mapApi.iterCursor.clsPtr, symbols::World_CursorServiceBusField);
    mapApi.interaction.busField = api.classGetFieldFromName(mapApi.interaction.clsPtr, symbols::World_InteractionServiceBusField);
    mapApi.worldMask.busField = api.classGetFieldFromName(mapApi.worldMask.clsPtr, symbols::World_MaskServiceBusField);
    mapApi.frustum.busField = api.classGetFieldFromName(mapApi.frustum.clsPtr, symbols::World_FrustumServiceBusField);
    mapApi.combatPreviewBusField = api.classGetFieldFromName(mapApi.combatPreviewClass, symbols::Fight_PreviewServiceBusField);
    mapApi.placementServiceField = api.classGetFieldFromName(mapApi.networkPlacementClass, symbols::Fight_PlacementNetServiceField);
    mapApi.placementBusField = api.classGetFieldFromName(mapApi.placementServiceClass, symbols::Fight_PlacementServiceBusField);
    mapApi.combatTurnBusField = api.classGetFieldFromName(mapApi.combatTurnClass, symbols::Fight_TurnServiceBusField);
    mapApi.combatResumeBusField = api.classGetFieldFromName(mapApi.combatResumeClass, symbols::Fight_ReconnectServiceBusField);
    mapApi.delegateTargetField = api.classGetFieldFromName(mapApi.delegateClass, "m_target");
    mapApi.selectionRenderField = api.classGetFieldFromName(mapApi.cellSelectionClass, symbols::Fight_CellSelectionRendererField);
    mapApi.dragAndDropBusField = api.classGetFieldFromName(mapApi.dragAndDropClass, "m_messageBus");
    mapApi.contextMenuCellsField = api.classGetFieldFromName(mapApi.contextMenuClass, "m_interactiveCellService");
    mapApi.fhwUiMapElementField = api.classGetFieldFromName(mapApi.fhwUiMapClass, symbols::Ui_MapUiElementField);
    mapApi.fhwUiMapDragElementField = api.classGetFieldFromName(mapApi.fhwUiMapClass, symbols::Ui_MapUiDragElementField);
    mapApi.epaTransitionCameraField = api.classGetFieldFromName(mapApi.epaTransitionClass, symbols::World_MapTransitionCameraField);
    mapApi.epaTransitionObjectField = api.classGetFieldFromName(mapApi.epaTransitionClass, symbols::World_MapTransitionObjectField);
    mapApi.eybTitleBusField = api.classGetFieldFromName(mapApi.eybTitleClass, symbols::Ui_WindowTitleServiceBusField);
    mapApi.ueRenderedTuField = api.classGetFieldFromName(ueClass, symbols::World_MapRendererCurrentMapField);
    mapApi.ueRenderedTtField = api.classGetFieldFromName(ueClass, symbols::World_MapRendererPreviousMapField);
    mapApi.tuMapIdField = api.classGetFieldFromName(tuClass, symbols::World_MapDataIdField);
    mapApi.ttMapIdField = api.classGetFieldFromName(ttClass, symbols::World_PreviousMapDataIdField);
    mapApi.tuClass = tuClass;
    mapApi.tuWindDictField = api.classGetFieldFromName(tuClass, symbols::World_MapDataWindDictField);
    mapApi.tuWavesDictField = api.classGetFieldFromName(tuClass, symbols::World_MapDataWaveDictField);
    mapApi.tuNoiseTexField = api.classGetFieldFromName(tuClass, symbols::World_MapDataNoiseTextureField);
    mapApi.tuPostProcessField = api.classGetFieldFromName(tuClass, symbols::World_MapDataPostProcessField);
    mapApi.tuTexDictClass = mapApi.tuWindDictField
        ? viewApi.classFromType(getFieldType(mapApi.tuWindDictField)) : nullptr;
    mapApi.tuTexDictCountField = mapApi.tuTexDictClass
        ? api.classGetFieldFromName(mapApi.tuTexDictClass, "_count") : nullptr;
    mapApi.tuTexDictCtor = mapApi.tuTexDictClass ? viewApi.method(mapApi.tuTexDictClass, ".ctor", 0) : nullptr;
    mapApi.applyUeGlobalsMethod = viewApi.method(ueClass, symbols::World_MapRendererApplyGlobalsMethod, 0);
    mapApi.ueStagingField = api.classGetFieldFromName(ueClass, symbols::World_MapRendererStagingField);
    mapApi.eozStagingClass = FindClass("", symbols::World_StagingServiceClass);
    mapApi.eozStagingManagerField = mapApi.eozStagingClass
        ? api.classGetFieldFromName(mapApi.eozStagingClass, symbols::World_StagingManagerBackingField) : nullptr;
    void* stagingMgrClass = FindClass("Editor.AleCore.Data.Staging", "StagingManager");
    mapApi.stagingFreqManagerField = stagingMgrClass
        ? api.classGetFieldFromName(stagingMgrClass, "shaderFrequencyManager") : nullptr;
    void* freqMgrClass = FindClass("AleCore.Services", "ShaderFrequencyManager");
    mapApi.freqSyncOffsetField = freqMgrClass
        ? api.classGetFieldFromName(freqMgrClass, "loadedMapTimeSyncOffset") : nullptr;
    void* shaderConstClass = FindClass("Ankama.Animations.Rendering", "ShaderConstants");
    mapApi.syncTimeShaderIdField = shaderConstClass
        ? api.classGetFieldFromName(shaderConstClass, "SynchronisationTime") : nullptr;
    void* unityShaderClass = FindClass("UnityEngine", "Shader");
    mapApi.ttTexturesField = api.classGetFieldFromName(ttClass, symbols::World_PreviousMapDataTexturesField);
    void* texListClass = mapApi.ttTexturesField
        ? viewApi.classFromType(getFieldType(mapApi.ttTexturesField)) : nullptr;
    mapApi.texListItemsField = texListClass ? api.classGetFieldFromName(texListClass, "_items") : nullptr;
    mapApi.texListSizeField = texListClass ? api.classGetFieldFromName(texListClass, "_size") : nullptr;
    for (size_t i = 0; i < symbols::World_MapDataTextureFields.size(); ++i) {
        mapApi.tuTextureFields[i] = api.classGetFieldFromName(tuClass, symbols::World_MapDataTextureFields[i]);
    }
    mapApi.urpCameraDataType = UnityType(mapApi.urpCameraDataClass);
    mapApi.urp = UrpCameraFields::Read([](const char* name) {
        return api.classGetFieldFromName(mapApi.urpCameraDataClass, name);
    });
    mapApi.ewmIconsBusField = api.classGetFieldFromName(mapApi.ewmEntityIconsClass, symbols::Entities_IconServiceBusField);
    mapApi.ewmIconsObjectField = api.classGetFieldFromName(mapApi.ewmEntityIconsClass, symbols::Entities_IconServiceObjectField);
    mapApi.ewmIconsPoolField = api.classGetFieldFromName(mapApi.ewmEntityIconsClass, symbols::Entities_IconServicePoolField);
    mapApi.ewkPoolObjectField = api.classGetFieldFromName(ewkClass, symbols::Entities_IconPoolObjectField);
    mapApi.exuTextsParentField = api.classGetFieldFromName(mapApi.exuTextsClass, symbols::Entities_FloatingTextParentField);
    mapApi.animator2DType = UnityType(mapApi.animator2DClass);
    mapApi.animDefinitionField = api.classGetFieldFromName(mapApi.animator2DClass, "definition");
    mapApi.animSkinField = api.classGetFieldFromName(mapApi.animator2DClass, "skin");
    mapApi.animSkinsListField = api.classGetFieldFromName(mapApi.animator2DClass, symbols::Entities_AnimatorSkinsListField);
    void* skinsListClass = mapApi.animSkinsListField
        ? viewApi.classFromType(getFieldType(mapApi.animSkinsListField)) : nullptr;
    mapApi.skinsListItemsField = skinsListClass ? api.classGetFieldFromName(skinsListClass, "_items") : nullptr;
    mapApi.skinsListSizeField = skinsListClass ? api.classGetFieldFromName(skinsListClass, "_size") : nullptr;
    // Selective cleanup can run only when the map bundle cache is available.
    mapApi.uuClass = FindClass("", symbols::World_AssetBundleCacheClass);
    mapApi.uuDglbField = mapApi.uuClass ? api.classGetFieldFromName(mapApi.uuClass, symbols::World_AssetBundleCacheDictField) : nullptr;
    if (mapApi.uuClass) {
        BindMethod(mapApi.uuClass, "Release", 2, mapApi.uuReleaseMap);
    }
    void* (*getElemClass)(void*) = nullptr;
    std::int32_t (*arrayElemSize)(const void*) = nullptr;
    size_t (*uuFieldOffset)(void*) = nullptr;
    if (mapApi.uuDglbField && mapApi.uuReleaseMap
        && Resolve(gameModule, "il2cpp_class_get_element_class", getElemClass)
        && Resolve(gameModule, "il2cpp_class_array_element_size", arrayElemSize)
        && Resolve(gameModule, "il2cpp_field_get_offset", uuFieldOffset)) {
        void* dglbClass = viewApi.classFromType(getFieldType(mapApi.uuDglbField));
        if (dglbClass) {
            mapApi.dglbEntriesField = api.classGetFieldFromName(dglbClass, "_entries");
            mapApi.dglbCountField = api.classGetFieldFromName(dglbClass, "_count");
            void* dglbArrayClass = mapApi.dglbEntriesField
                ? viewApi.classFromType(getFieldType(mapApi.dglbEntriesField)) : nullptr;
            void* dglbEntryClass = dglbArrayClass ? getElemClass(dglbArrayClass) : nullptr;
            void* chHash = dglbEntryClass ? api.classGetFieldFromName(dglbEntryClass, "hashCode") : nullptr;
            void* chKey = dglbEntryClass ? api.classGetFieldFromName(dglbEntryClass, "key") : nullptr;
            void* chVal = dglbEntryClass ? api.classGetFieldFromName(dglbEntryClass, "value") : nullptr;
            if (dglbEntryClass && chHash && chKey && chVal) {
                const size_t offH = uuFieldOffset(chHash);
                const size_t offK = uuFieldOffset(chKey);
                const size_t offV = uuFieldOffset(chVal);
                if (offH >= 16 && offK >= 16 && offV >= 16) {
                    mapApi.dglbEntryStride = arrayElemSize(dglbEntryClass);
                    mapApi.dglbHashOffset = offH - 16;
                    mapApi.dglbKeyOffset = offK - 16;
                    mapApi.dglbValueOffset = offV - 16;
                    void* mapDictClass = viewApi.classFromType(getFieldType(chVal));
                    if (mapDictClass) {
                        mapApi.uuMapEntriesField = api.classGetFieldFromName(mapDictClass, "_entries");
                        mapApi.uuMapCountField = api.classGetFieldFromName(mapDictClass, "_count");
                        mapApi.uuMapFreeCountField = api.classGetFieldFromName(mapDictClass, "_freeCount");
                        void* mapArrayClass = mapApi.uuMapEntriesField
                            ? viewApi.classFromType(getFieldType(mapApi.uuMapEntriesField)) : nullptr;
                        void* mapEntryClass = mapArrayClass ? getElemClass(mapArrayClass) : nullptr;
                        void* chMapHash = mapEntryClass ? api.classGetFieldFromName(mapEntryClass, "hashCode") : nullptr;
                        void* chMapKey = mapEntryClass ? api.classGetFieldFromName(mapEntryClass, "key") : nullptr;
                        if (mapEntryClass && chMapHash && chMapKey) {
                            const size_t offMh = uuFieldOffset(chMapHash);
                            const size_t offMk = uuFieldOffset(chMapKey);
                            if (offMh >= 16 && offMk >= 16) {
                                mapApi.uuMapEntryStride = arrayElemSize(mapEntryClass);
                                mapApi.uuMapHashOffset = offMh - 16;
                                mapApi.uuMapKeyOffset = offMk - 16;
                            }
                        }
                    }
                }
            }
        }
    }
    // Copy map effect values individually to avoid bypassing GC write barriers.
    // The staging field is populated only between Preload and Load.
    mapApi.tuRefractionField = nullptr;
    mapApi.tuStagingTtField = nullptr;
    mapApi.tuValueFields.clear();
    void* (*mhyNextField)(void*, void**) = nullptr;
    int (*mhyFieldFlags)(const void*) = nullptr;
    bool (*tuIsValueType)(const void*) = nullptr;
    std::int32_t (*tuValueSize)(void*, std::uint32_t*) = nullptr;
    if (uuFieldOffset && mapApi.tuWavesDictField
        && Resolve(gameModule, "il2cpp_class_get_fields", mhyNextField)
        && Resolve(gameModule, "il2cpp_field_get_flags", mhyFieldFlags)
        && Resolve(gameModule, "il2cpp_class_is_valuetype", tuIsValueType)
        && Resolve(gameModule, "il2cpp_class_value_size", tuValueSize)) {
        const size_t minOffShader = uuFieldOffset(mapApi.tuWavesDictField) + sizeof(void*);
        void* boolClass = FindClass("System", "Boolean");
        bool stagingTtAmbiguous = false;
        void* iterTu = nullptr;
        while (void* fieldPtr = mhyNextField(tuClass, &iterTu)) {
            if ((mhyFieldFlags(fieldPtr) & 0x10) != 0) continue; // Instance fields only.
            const size_t off = uuFieldOffset(fieldPtr);
            void* fieldCls = viewApi.classFromType(getFieldType(fieldPtr));
            if (!fieldCls) continue;
            if (fieldCls == ttClass) {
                if (!mapApi.tuStagingTtField && !stagingTtAmbiguous) {
                    mapApi.tuStagingTtField = fieldPtr;
                } else {
                    mapApi.tuStagingTtField = nullptr;
                    stagingTtAmbiguous = true;
                }
                continue;
            }
            if (!tuIsValueType(fieldCls)) continue;
            if (off == 0x19 && fieldCls == boolClass && !mapApi.tuRefractionField) {
                mapApi.tuRefractionField = fieldPtr;
                continue;
            }
            if (off >= minOffShader) {
                std::uint32_t align = 0;
                const std::int32_t byteSize = tuValueSize(fieldCls, &align);
                if (byteSize > 0 && byteSize <= 512) {
                    mapApi.tuValueFields.push_back({fieldPtr, off, static_cast<std::size_t>(byteSize)});
                }
            }
        }
    }
    // In 3.8.0 the animation caches are dictionaries at +0x58 (definitions) and +0x38 (skins).
    // The HashSet at +0x30 lacks _freeCount.
    mapApi.mhyClass = FindClass("", symbols::World_AnimatedAssetCacheClass);
    if (mapApi.mhyClass && uuFieldOffset && mhyNextField && mhyFieldFlags) {
        void* iter = nullptr;
        while (void* fieldPtr = mhyNextField(mapApi.mhyClass, &iter)) {
            if ((mhyFieldFlags(fieldPtr) & 0x10) == 0) continue; // FIELD_ATTRIBUTE_STATIC
            const size_t off = uuFieldOffset(fieldPtr);
            if ((off == 0x58 || off == 0x50) && !mapApi.mhyFhodField) {
                void* cls = viewApi.classFromType(getFieldType(fieldPtr));
                void* cnt = cls ? api.classGetFieldFromName(cls, "_count") : nullptr;
                void* freeCnt = cls ? api.classGetFieldFromName(cls, "_freeCount") : nullptr;
                if (cnt && freeCnt) {
                    mapApi.mhyFhodField = fieldPtr;
                    mapApi.mhyFhodCountField = cnt;
                    mapApi.mhyFhodFreeCountField = freeCnt;
                }
            } else if ((off == 0x38 || off == 0x30) && !mapApi.mhyFhnyField) {
                void* cls = viewApi.classFromType(getFieldType(fieldPtr));
                void* cnt = cls ? api.classGetFieldFromName(cls, "_count") : nullptr;
                void* freeCnt = cls ? api.classGetFieldFromName(cls, "_freeCount") : nullptr;
                if (cnt && freeCnt) {
                    mapApi.mhyFhnyField = fieldPtr;
                    mapApi.mhyFhnyCountField = cnt;
                    mapApi.mhyFhnyFreeCountField = freeCnt;
                }
            }
        }
    }
    // Optional handles for periodic managed heap diagnostics.
    if (void* clsAddr = FindClass("UnityEngine.AddressableAssets", "Addressables")) {
        mapApi.addrInstanceField = api.classGetFieldFromName(clsAddr, "m_AddressablesInstance");
        void* clsImpl = mapApi.addrInstanceField ? viewApi.classFromType(getFieldType(mapApi.addrInstanceField)) : nullptr;
        if (clsImpl) {
            mapApi.addrRes2HandleField = api.classGetFieldFromName(clsImpl, "m_resultToHandle");
            if (void* clsR2h = mapApi.addrRes2HandleField ? viewApi.classFromType(getFieldType(mapApi.addrRes2HandleField)) : nullptr) {
                mapApi.addrRes2HandleEntriesField = api.classGetFieldFromName(clsR2h, "_entries");
                mapApi.addrRes2HandleCountField = api.classGetFieldFromName(clsR2h, "_count");
                mapApi.addrRes2HandleFreeField = api.classGetFieldFromName(clsR2h, "_freeCount");
                if (mapApi.addrRes2HandleEntriesField && getElemClass && arrayElemSize && uuFieldOffset) {
                    void* clsTab = viewApi.classFromType(getFieldType(mapApi.addrRes2HandleEntriesField));
                    void* clsEnt = clsTab ? getElemClass(clsTab) : nullptr;
                    void* chHash = clsEnt ? api.classGetFieldFromName(clsEnt, "hashCode") : nullptr;
                    void* chKey = clsEnt ? api.classGetFieldFromName(clsEnt, "key") : nullptr;
                    void* chVal = clsEnt ? api.classGetFieldFromName(clsEnt, "value") : nullptr;
                    if (clsEnt && chHash && chKey) {
                        const size_t offH = uuFieldOffset(chHash);
                        const size_t offK = uuFieldOffset(chKey);
                        if (offH >= 16 && offK >= 16) {
                            mapApi.res2HandleEntryStride = arrayElemSize(clsEnt);
                            mapApi.res2HandleHashOffset = offH - 16;
                            mapApi.res2HandleKeyOffset = offK - 16;
                        }
                    }
                    if (clsEnt && chVal) {
                        std::int32_t (*valueSize)(void*, std::uint32_t*) = nullptr;
                        if (Resolve(gameModule, "il2cpp_class_value_size", valueSize)) {
                            void* clsVal = viewApi.classFromType(getFieldType(chVal));
                            const size_t offV = uuFieldOffset(chVal);
                            std::uint32_t alignVal = 0;
                            const std::int32_t szVal = clsVal ? valueSize(clsVal, &alignVal) : 0;
                            if (offV >= 16 && szVal > 0 && szVal <= 64
                                && static_cast<std::int32_t>((offV - 16) + static_cast<size_t>(szVal)) <= mapApi.res2HandleEntryStride) {
                                mapApi.res2HandleValueOffset = offV - 16;
                                mapApi.res2HandleValueSize = szVal;
                                // AsyncOperationHandle is embedded in the entry. Both sets
                                // of metadata offsets include their respective boxed header.
                                void* op = api.classGetFieldFromName(clsVal, "m_InternalOp");
                                void* version = api.classGetFieldFromName(clsVal, "m_Version");
                                void* opType = op ? viewApi.classFromType(getFieldType(op)) : nullptr;
                                void* versionType = version ? viewApi.classFromType(getFieldType(version)) : nullptr;
                                if (opType && versionType && std::strcmp(api.classGetName(opType), "IAsyncOperation") == 0
                                    && std::strcmp(api.classGetName(versionType), "Int32") == 0) {
                                    const auto opOffset = uuFieldOffset(op);
                                    const auto versionOffset = uuFieldOffset(version);
                                    const auto end = 16 + static_cast<size_t>(szVal);
                                    if (opOffset >= 16 && opOffset + sizeof(void*) <= end
                                        && versionOffset >= 16 && versionOffset + sizeof(int) <= end) {
                                        mapApi.spriteOperationOffset = offV - 16 + (opOffset - 16);
                                        mapApi.spriteVersionOffset = offV - 16 + (versionOffset - 16);
                                    }
                                }
                            }
                        }
                    }
                }
            }
            if (viewApi.methods && viewApi.methodName && viewApi.paramCount && viewApi.parameter) {
                bool (*isGeneric)(const void*) = nullptr;
                Resolve(gameModule, "il2cpp_method_is_generic", isGeneric);
                void* iter = nullptr;
                while (const void* m = viewApi.methods(clsImpl, &iter)) {
                    const char* nm = viewApi.methodName(m);
                    if (!nm || std::strcmp(nm, "Release") != 0 || viewApi.paramCount(m) != 1) continue;
                    if (isGeneric && isGeneric(m)) continue;
                    const void* pType = viewApi.parameter(m, 0);
                    void* pCls = pType ? viewApi.classFromType(pType) : nullptr;
                    if (pCls && std::strcmp(api.classGetName(pCls), "AsyncOperationHandle") == 0) {
                        mapApi.addrReleaseHandleMethod = m;
                        break;
                    }
                }
            }
            mapApi.addrSceneInstField = api.classGetFieldFromName(clsImpl, "m_SceneInstances");
            if (void* clsScene = mapApi.addrSceneInstField ? viewApi.classFromType(getFieldType(mapApi.addrSceneInstField)) : nullptr) {
                mapApi.addrSceneInstCountField = api.classGetFieldFromName(clsScene, "_count");
            }
            mapApi.addrRmField = api.classGetFieldFromName(clsImpl, "m_ResourceManager");
            void* clsRm = mapApi.addrRmField ? viewApi.classFromType(getFieldType(mapApi.addrRmField)) : nullptr;
            if (clsRm) {
                mapApi.rmOpCacheField = api.classGetFieldFromName(clsRm, "m_AssetOperationCache");
                if (void* clsOp = mapApi.rmOpCacheField ? viewApi.classFromType(getFieldType(mapApi.rmOpCacheField)) : nullptr) {
                    mapApi.rmOpCacheCountField = api.classGetFieldFromName(clsOp, "_count");
                    mapApi.rmOpCacheFreeField = api.classGetFieldFromName(clsOp, "_freeCount");
                }
                mapApi.rmInstOpsField = api.classGetFieldFromName(clsRm, "m_TrackedInstanceOperations");
                if (void* clsInst = mapApi.rmInstOpsField ? viewApi.classFromType(getFieldType(mapApi.rmInstOpsField)) : nullptr) {
                    mapApi.rmInstOpsCountField = api.classGetFieldFromName(clsInst, "_count");
                }
                mapApi.rmDefCbField = api.classGetFieldFromName(clsRm, "m_DeferredCompleteCallbacks");
                if (void* clsDef = mapApi.rmDefCbField ? viewApi.classFromType(getFieldType(mapApi.rmDefCbField)) : nullptr) {
                    mapApi.rmDefCbSizeField = api.classGetFieldFromName(clsDef, "_size");
                }
            }
        }
    }
    bool zoneRenderersOk = true;
    for (size_t i = 0; i < symbols::World_ZoneRenderers.size(); ++i) {
        void* cls = FindClass("", symbols::World_ZoneRenderers[i].first);
        void* fieldPtr = cls ? api.classGetFieldFromName(cls, symbols::World_ZoneRenderers[i].second) : nullptr;
        mapApi.zoneRenders[i] = {cls, fieldPtr};
        if (!cls || !fieldPtr) zoneRenderersOk = false;
    }
    for (size_t i = 0; i < symbols::World_FrustumShapeFields.size(); ++i) {
        mapApi.frustumShapeFields[i] = api.classGetFieldFromName(mapApi.frustum.clsPtr, symbols::World_FrustumShapeFields[i]);
    }
    mapApi.frustumArrowField = api.classGetFieldFromName(mapApi.frustum.clsPtr, symbols::World_FrustumArrowField);
    void* frustumShapeClass = mapApi.frustumShapeFields[0]
        ? viewApi.classFromType(getFieldType(mapApi.frustumShapeFields[0])) : nullptr;
    mapApi.frustumColliderField = frustumShapeClass
        ? api.classGetFieldFromName(frustumShapeClass, symbols::World_FrustumColliderField) : nullptr;
    mapApi.eowCameraServiceClass = FindClass("", symbols::World_CameraServiceClass);
    mapApi.eowCameraField = mapApi.eowCameraServiceClass
        ? api.classGetFieldFromName(mapApi.eowCameraServiceClass, symbols::World_CameraServiceBackingField) : nullptr;
    mapApi.staticTilesParentField = api.classGetFieldFromName(mapApi.loading.clsPtr, symbols::World_MapLoaderTilesParentBackingField);
    mapApi.tjCameraDragClass = FindClass("", symbols::World_CameraDragClass);
    mapApi.staticCameraDragField = mapApi.tjCameraDragClass
        ? api.classGetFieldFromName(mapApi.tjCameraDragClass, symbols::World_CameraDragBackingField) : nullptr;
    void* transform = FindClass("UnityEngine", "Transform");
    void* behaviour = FindClass("UnityEngine", "Behaviour");
    if (transform) {
        mapApi.getTransformPosition = viewApi.method(transform, "get_position", 0);
        mapApi.setTransformPosition = viewApi.method(transform, "set_position", 1);
        mapApi.getTransformRotation = viewApi.method(transform, "get_rotation", 0);
        mapApi.setTransformRotation = viewApi.method(transform, "set_rotation", 1);
    }
    const auto frustumFieldsOk = std::all_of(mapApi.frustumShapeFields.begin(),
                                             mapApi.frustumShapeFields.end(),
                                             [](void* c) { return c != nullptr; });
    const auto tuTexFieldsOk = std::all_of(mapApi.tuTextureFields.begin(),
                                           mapApi.tuTextureFields.end(),
                                           [](void* c) { return c != nullptr; });
    return mapApi.camera.busField && mapApi.loading.busField && mapApi.cells.busField
        && mapApi.iterCursor.busField && mapApi.interaction.busField
        && mapApi.worldMask.busField && mapApi.frustum.busField && mapApi.combatPreviewBusField
        && mapApi.placementServiceField && mapApi.placementBusField
        && mapApi.combatTurnBusField && mapApi.combatResumeBusField
        && mapApi.delegateTargetField && mapApi.selectionRenderField && zoneRenderersOk
        && mapApi.dragAndDropBusField && mapApi.contextMenuCellsField
        && mapApi.fhwUiMapElementField && mapApi.epaTransitionCameraField
        && mapApi.epaTransitionObjectField && mapApi.eybTitleBusField
        && mapApi.ueRenderedTuField && mapApi.ueRenderedTtField
        && mapApi.tuMapIdField && mapApi.ttMapIdField
        && mapApi.tuClass && mapApi.tuWindDictField && mapApi.tuWavesDictField
        && mapApi.tuNoiseTexField && mapApi.tuPostProcessField
        && mapApi.tuTexDictClass && mapApi.tuTexDictCountField && mapApi.tuTexDictCtor && mapApi.applyUeGlobalsMethod
        && mapApi.ueStagingField && mapApi.eozStagingClass && mapApi.eozStagingManagerField
        && mapApi.stagingFreqManagerField && mapApi.freqSyncOffsetField && mapApi.syncTimeShaderIdField
        && BindMethod(unityShaderClass, "SetGlobalFloatImpl", 2, mapApi.shaderSetGlobalFloat)
        && mapApi.ttTexturesField && mapApi.texListItemsField && mapApi.texListSizeField && tuTexFieldsOk
        && mapApi.urpCameraDataType && mapApi.urp.Complete()
        && mapApi.ewmIconsBusField && mapApi.ewmIconsObjectField
        && mapApi.ewmIconsPoolField && mapApi.ewkPoolObjectField
        && mapApi.exuTextsParentField
        && mapApi.animator2DType && mapApi.animDefinitionField
        && mapApi.animSkinField && mapApi.animSkinsListField
        && mapApi.skinsListItemsField && mapApi.skinsListSizeField
        && frustumFieldsOk && mapApi.frustumArrowField && mapApi.frustumColliderField
        && mapApi.eowCameraServiceClass && mapApi.eowCameraField
        && mapApi.staticTilesParentField && mapApi.tjCameraDragClass && mapApi.staticCameraDragField
        && BindMethod(viewApi.cameraClass, "CopyFrom", 1, mapApi.copyCameraFrom)
        && BindMethod(viewApi.cameraClass, "set_eventMask", 1, mapApi.eventsMask)
        && BindMethod(viewApi.cameraClass, "get_orthographicSize", 0, mapApi.getOrthoSize)
        && BindMethod(viewApi.cameraClass, "set_orthographicSize", 1, mapApi.setOrthoSize)
        && BindMethod(viewApi.cameraClass, "ScreenToWorldPoint", 1, mapApi.screenToWorld)
        && BindMethod(transform, "InverseTransformPoint", 1, mapApi.worldToLocal)
        && BindMethod(behaviour, "get_isActiveAndEnabled", 0, mapApi.isBehaviourEnabled)
        && BindMethod(bootstrapApi.objectClass, "get_activeInHierarchy", 0, mapApi.isObjectActiveInHierarchy)
        && BindMethod(frustumShapeClass, "OnMouseEnter", 0, mapApi.frustumOnMouseEnter)
        && BindMethod(frustumShapeClass, "OnMouseOver", 0, mapApi.frustumOnMouseOver)
        && BindMethod(frustumShapeClass, "OnMouseExit", 0, mapApi.frustumOnMouseExit)
        && BindMethod(frustumShapeClass, "OnMouseDown", 0, mapApi.frustumOnMouseDown)
        && BindMethod(frustumShapeClass, "OnMouseUpAsButton", 0, mapApi.frustumOnMouseUpAsButton);
}


int SessionFromMapService(const MapServiceApi& service, void* owner) {
    if (!owner || api.objectGetClass(owner) != service.clsPtr) {
        return UNKNOWN_SESSION;
    }
    void* bus = nullptr;
    api.fieldGetValue(owner, service.busField, &bus);
    if (!bus) return UNKNOWN_SESSION;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        const auto* session = publishedSessions[s].load(std::memory_order_acquire);
        if (session && bus == session->bus) return s;
    }
    return 0;
}


bool BindWorldApi(HMODULE gameModule) {
    void* scene = FindClass("UnityEngine.SceneManagement", "Scene");
    void* sceneManager = FindClass("UnityEngine.SceneManagement", "SceneManager");
    void* compPtr = FindClass("UnityEngine", "Component");
    void* unityObj = FindClass("UnityEngine", "Object");
    void* physicsScene = FindClass("UnityEngine", "Physics");
    void* capture = FindClass("UnityEngine.UIElements", "PointerCaptureHelper");
    void* panelObj = FindClass("UnityEngine.UIElements", "Panel");
    worldApi.visualClass = FindClass("UnityEngine.UIElements", "VisualElement");
    worldApi.renderClass = FindClass("", symbols::World_MapRendererClass);
    worldApi.renderField = api.classGetFieldFromName(mapApi.loading.clsPtr, symbols::World_MapLoaderRenderField);
    worldApi.nativePtrField = unityObj ? api.classGetFieldFromName(unityObj, "m_CachedPtr") : nullptr;
    worldApi.rendererClass = FindClass("UnityEngine", "Renderer");
    const void* rootsMethod = scene ? viewApi.method(scene, "GetRootGameObjects", 1) : nullptr;
    worldApi.objectListClass = rootsMethod ? viewApi.classFromType(viewApi.parameter(rootsMethod, 0)) : nullptr;
    worldApi.objectListCtor = worldApi.objectListClass ? viewApi.method(worldApi.objectListClass, ".ctor", 0) : nullptr;
    worldApi.clearRootList = worldApi.objectListClass ? viewApi.method(worldApi.objectListClass, "Clear", 0) : nullptr;
    worldApi.listItemsField = worldApi.objectListClass ? api.classGetFieldFromName(worldApi.objectListClass, "_items") : nullptr;
    worldApi.listSizeField = worldApi.objectListClass ? api.classGetFieldFromName(worldApi.objectListClass, "_size") : nullptr;
    // GetComponents(Type, List<Component>) exposes the closed list type compiled by Unity.
    const void* componentsMethod = viewApi.method(bootstrapApi.objectClass, "GetComponents", 2);
    if (componentsMethod) {
        void* clsPtr = viewApi.classFromType(viewApi.parameter(componentsMethod, 1));
        worldApi.componentListClass = clsPtr;
        if (clsPtr) {
            worldApi.componentListCtor = viewApi.method(clsPtr, ".ctor", 0);
            worldApi.clearComponentList = viewApi.method(clsPtr, "Clear", 0);
            worldApi.componentListItemsField = api.classGetFieldFromName(clsPtr, "_items");
            worldApi.componentListSizeField = api.classGetFieldFromName(clsPtr, "_size");
            if (worldApi.componentListCtor && worldApi.clearComponentList
                && worldApi.componentListItemsField && worldApi.componentListSizeField) {
                BindMethod(bootstrapApi.objectClass, "GetComponentsInternal", 6, worldApi.getRenderersInChildrenList);
            }
        }
    }
    if (void* resources = FindClass("UnityEngine", "Resources")) {
        BindMethod(resources, "UnloadUnusedAssets", 0, worldApi.unloadUnusedAssets);
    }
    Resolve(gameModule, "il2cpp_gc_collect", worldApi.gcCollect);
    return worldApi.renderClass && worldApi.renderField && worldApi.nativePtrField
        && worldApi.rendererClass && worldApi.visualClass
        && worldApi.objectListClass && worldApi.objectListCtor
        && worldApi.listItemsField && worldApi.listSizeField
        && Resolve(gameModule, "il2cpp_resolve_icall", worldApi.resolveIcall)
        && Resolve(gameModule, "il2cpp_string_length", worldApi.getStringLength)
        && Resolve(gameModule, "il2cpp_array_length", worldApi.arrayLength)
        && Resolve(gameModule, "il2cpp_array_object_header_size", worldApi.arrayHeaderBytes)
        && BindMethod(scene, "IsValid", 0, worldApi.isSceneValid)
        && BindMethod(scene, "get_isLoaded", 0, worldApi.isSceneLoaded)
        && BindMethod(sceneManager, "GetActiveScene", 0, worldApi.activeScene)
        && BindMethod(sceneManager, "UnloadSceneAsync", 2, worldApi.unloadScene)
        && BindMethod(sceneManager, "MoveGameObjectToScene", 2, worldApi.moveObjectToScene)
        && BindMethod(bootstrapApi.objectClass, "get_scene", 0, worldApi.objectScene)
        && BindMethod(bootstrapApi.objectClass, "get_layer", 0, worldApi.getObjectLayer)
        && BindMethod(bootstrapApi.objectClass, "set_layer", 1, worldApi.setObjectLayer)
        && BindMethod(rootsMethod, worldApi.getSceneRoots)
        && BindMethod(viewApi.cameraClass, "get_scene", 0, worldApi.getCameraScene)
        && BindMethod(viewApi.cameraClass, "set_scene", 1, worldApi.setCameraScene)
        && BindMethod(viewApi.cameraClass, "get_cullingMask", 0, worldApi.getCameraCullingMask)
        && BindMethod(viewApi.cameraClass, "set_cullingMask", 1, worldApi.setCameraCullingMask)
        && BindMethod(viewApi.cameraClass, "get_allCamerasCount", 0, worldApi.cameraCount)
        && BindMethod(viewApi.cameraClass, "get_allCameras", 0, worldApi.getAllCameras)
        && BindMethod(bootstrapApi.objectClass, "GetComponentInChildren", 2, worldApi.getFirstChildComponent)
        && BindMethod(bootstrapApi.objectClass, "GetComponentsInChildren", 2, worldApi.getRenderersInChildren)
        && BindMethod(compPtr, "get_gameObject", 0, worldApi.componentGameObject)
        && BindMethod(physicsScene, "get_defaultPhysicsScene", 0, worldApi.defaultPhysicsScene)
        && BindMethod(capture, "GetCapturingElement", 2, worldApi.pointerCaptured)
        && BindMethod(sessionApi.documentClass, "get_rootVisualElement", 0, worldApi.documentRootElement)
        && BindMethod(panelObj, "get_visualTree", 0, worldApi.panelRootElement)
        && BindMethod(panelObj, "Pick", 2, worldApi.pickElement)
        && BindMethod(worldApi.visualClass, "get_parent", 0, worldApi.visualElementParent)
        && BindMethod(worldApi.visualClass, "get_worldBound", 0, worldApi.elementWorldBound)
        && BindMethod(worldApi.visualClass, "get_pickingMode", 0, worldApi.selectionMode);
}


bool BindOptionsStateApi(HMODULE gameModule) {
    auto& stateObj = optionsStateApi;
    stateObj.cache = FindClass("Core.Services.Player.OptionsService", "CachedDataService");
    void* typeOption = FindClass("Core.Engine.OptionJSON", "OptionJson`1");
    if (!stateObj.cache || !typeOption) return false;
    stateObj.bus = api.classGetFieldFromName(stateObj.cache, "m_bus");
    stateObj.containers = {api.classGetFieldFromName(stateObj.cache, "<dofusOptionsContainer>k__BackingField"),
                       api.classGetFieldFromName(stateObj.cache, "<uiPresetOptionsContainer>k__BackingField")};
    stateObj.mirrorFields = {api.classGetFieldFromName(stateObj.cache, "<computerOptionsLoaded>k__BackingField"),
                          api.classGetFieldFromName(stateObj.cache, "<accountOptionsLoaded>k__BackingField"),
                          api.classGetFieldFromName(stateObj.cache, "<characterOptionsLoaded>k__BackingField")};
    const bool ok = stateObj.bus && stateObj.containers[0] && stateObj.containers[1]
        && stateObj.mirrorFields[0] && stateObj.mirrorFields[1] && stateObj.mirrorFields[2]
        && api.classGetFieldFromName(typeOption, "<dataStoreBinding>k__BackingField")
        && Resolve(gameModule, "il2cpp_field_get_offset", stateObj.fieldOffset)
        && Resolve(gameModule, "il2cpp_class_get_fields", stateObj.nextField)
        && Resolve(gameModule, "il2cpp_field_get_type", stateObj.getFieldType)
        && Resolve(gameModule, "il2cpp_field_get_flags", stateObj.fieldFlags);
    if (!ok) return false;
    stateObj.saveAllMethod = viewApi.method(stateObj.cache, "SaveAllOptionsManager", 1);

    // Only computer-wide preferences propagate between views. Login, connection,
    // window geometry and internal state remain local.
    stateObj.sharedOptions.clear();
    stateObj.sliderValueClass = FindClass("Core.UILogic.Config", "SliderValue");
    stateObj.sliderMuteField = stateObj.sliderValueClass
        ? api.classGetFieldFromName(stateObj.sliderValueClass, "isMute") : nullptr;
    stateObj.sliderValueField = stateObj.sliderValueClass
        ? api.classGetFieldFromName(stateObj.sliderValueClass, "value") : nullptr;
    stateObj.sliderMuteOffset = stateObj.sliderMuteField ? stateObj.fieldOffset(stateObj.sliderMuteField) : 0;
    stateObj.sliderValueOffset = stateObj.sliderValueField ? stateObj.fieldOffset(stateObj.sliderValueField) : 0;
    const bool sliderReady = stateObj.sliderValueClass && stateObj.sliderMuteField && stateObj.sliderValueField
        && stateObj.sliderMuteOffset >= 16 && stateObj.sliderValueOffset >= 16;

    void* containerClass = viewApi.classFromType(stateObj.getFieldType(stateObj.containers[0]));
    if (containerClass) {
        struct SharedOptionDesc {
            const char* nameStr;
            SharedOptionKind type;
            bool isFps;
            bool isAudio;
        };
        constexpr SharedOptionDesc OPTIONS_MACHINE_SYNC[] = {
            // Graphics and performance
            {"fps", SharedOptionKind::Integer, true, false},
            {"vsync", SharedOptionKind::Boolean, false, false},
            {"antiAliasingMode", SharedOptionKind::Integer, false, false},
            {"msaaQuality", SharedOptionKind::Integer, false, false},
            {"smaaQuality", SharedOptionKind::Integer, false, false},
            {"dofusQuality", SharedOptionKind::Integer, false, false},
            {"currentTexturePack", SharedOptionKind::Integer, false, false},
            {"renderingScale", SharedOptionKind::Slider, false, false},
            {"allowMapEffects", SharedOptionKind::Boolean, false, false},
            {"allowAnimShake", SharedOptionKind::Boolean, false, false},
            {"displayAuras", SharedOptionKind::Boolean, false, false},
            {"alwaysShowAuraOnFront", SharedOptionKind::Boolean, false, false},
            {"maxEffectCount", SharedOptionKind::Integer, false, false},
            // Global audio
            {"volumeGlobal", SharedOptionKind::Slider, false, true},
            {"volumeMenu", SharedOptionKind::Slider, false, true},
            {"volumeAmbiance", SharedOptionKind::Slider, false, true},
            {"volumeBarks", SharedOptionKind::Slider, false, true},
            {"volumeSfx", SharedOptionKind::Slider, false, true},
            {"volumeMusic", SharedOptionKind::Slider, false, true},
            {"playSoundAtTurnStart", SharedOptionKind::Boolean, false, false},
            {"playSoundOnPrivateMessage", SharedOptionKind::Boolean, false, false},
            {"playSoundOnTeamMessage", SharedOptionKind::Boolean, false, false},
            {"playSoundOnGuildMessage", SharedOptionKind::Boolean, false, false},
            {"playSoundOnAllianceMessage", SharedOptionKind::Boolean, false, false},
            {"playSoundOnPartyMessage", SharedOptionKind::Boolean, false, false},
            // Interface and interaction
            {"windowTransparency", SharedOptionKind::Boolean, false, false},
            {"lockUI", SharedOptionKind::Boolean, false, false},
            {"mapArrowColor", SharedOptionKind::Integer, false, false},
            {"currentTheme", SharedOptionKind::Integer, false, false},
            {"globalFontSize", SharedOptionKind::Integer, false, false},
            {"uiScale", SharedOptionKind::Integer, false, false},
            {"useDefaultScale", SharedOptionKind::Boolean, false, false},
            {"swipeToSwitchMap", SharedOptionKind::Boolean, false, false},
            {"swipeHorizontalSwitch", SharedOptionKind::Boolean, false, false},
            {"swipeVerticalSwitch", SharedOptionKind::Boolean, false, false},
            {"swipeSensitivity", SharedOptionKind::Slider, false, false},
            {"displayTime", SharedOptionKind::Boolean, false, false},
            {"displayShortcut", SharedOptionKind::Boolean, false, false},
            {"displayInfoPrefix", SharedOptionKind::Boolean, false, false},
            {"chatShowDamageElementIcon", SharedOptionKind::Boolean, false, false},
            {"showEveryMonsters", SharedOptionKind::Boolean, false, false},
            {"displayBreedPictoForWindow", SharedOptionKind::Boolean, false, false},
        };
        for (const auto& desc : OPTIONS_MACHINE_SYNC) {
            if (desc.type == SharedOptionKind::Slider && !sliderReady) continue;
            void* containerFieldPtr = api.classGetFieldFromName(containerClass, desc.nameStr);
            if (!containerFieldPtr) continue;
            void* clsOpt = viewApi.classFromType(stateObj.getFieldType(containerFieldPtr));
            while (clsOpt && std::strcmp(api.classGetName(clsOpt), "OptionJson`1") != 0) {
                clsOpt = api.classGetParent(clsOpt);
            }
            if (!clsOpt) continue;
            void* chVal = api.classGetFieldFromName(clsOpt, "m_value");
            void* chNot = api.classGetFieldFromName(clsOpt, "notifyChange");
            const void* mSet = viewApi.method(clsOpt, "set_property", 1);
            if (chVal && chNot && mSet) {
                stateObj.sharedOptions.push_back(
                    {containerFieldPtr, chVal, chNot, mSet, desc.type, desc.isFps, desc.isAudio});
            }
        }
    }
    return true;
}


bool BindEntityFactoryApi(HMODULE gameModule) {
    auto& previousFactory = entityFactoryApi;
    previousFactory.entitiesClass = FindClass("", symbols::Entities_FactoryClass);
    previousFactory.solversClass = FindClass("", symbols::Entities_SolversClass);
    previousFactory.optionsClass = FindClass("", symbols::Entities_OptionsClass);
    previousFactory.wsClass = FindClass("", symbols::Entities_WsClass);
    previousFactory.yhClass = FindClass("", symbols::Entities_YhClass);
    previousFactory.tnClass = FindClass("", symbols::Entities_TnClass);
    previousFactory.looksClass = FindClass("", symbols::Entities_LookServiceClass);
    previousFactory.gwnClass = FindClass("", symbols::Entities_ConverterDictClass);
    previousFactory.gwmClass = FindClass("", symbols::Entities_ConverterRegClass);
    previousFactory.evsClass = FindClass("", symbols::Entities_RegistryEvsClass);
    previousFactory.objectClass = FindClass("System", "Object");
    void* managerObj = FindClass("", symbols::Entities_ManagerClass);
    void* population = FindClass("", symbols::Entities_PopulationClass);
    void* render = FindClass("", symbols::Entities_RenderServiceClass);
    void* animObj = FindClass("CoreAnimated", "Animated");
    void* playerObj = FindClass("", symbols::Entities_PlayerClass);
    void* entityInfo = FindClass("Core.Services.Entities.EntityInformationServices", "EntityInfo");
    void* entityLook = FindClass("Core.Rendering.Look", "EntityLook");
    if (!previousFactory.entitiesClass || !previousFactory.solversClass || !previousFactory.objectClass || !previousFactory.optionsClass
        || !previousFactory.wsClass || !previousFactory.yhClass || !previousFactory.tnClass || !previousFactory.looksClass
        || !previousFactory.gwnClass || !previousFactory.gwmClass || !previousFactory.evsClass
        || !managerObj || !population || !render || !animObj || !playerObj) return false;
    previousFactory.initBusField = api.classGetFieldFromName(managerObj, symbols::Entities_ManagerBusField);
    previousFactory.populationServiceField = api.classGetFieldFromName(population, symbols::Entities_PopulationServiceField);
    previousFactory.populationBusField = api.classGetFieldFromName(render, symbols::Entities_RenderServiceBusField);
    previousFactory.entityObjectField = api.classGetFieldFromName(animObj, symbols::Entities_AnimatedObjectField);
    previousFactory.looksPlayerField = api.classGetFieldFromName(previousFactory.looksClass, symbols::Entities_LookPlayerField);
    previousFactory.evsRegistryField = api.classGetFieldFromName(previousFactory.evsClass, symbols::Entities_RegistryEvsField);
    previousFactory.compositorRegistryField = api.classGetFieldFromName(sessionApi.compositorClass, symbols::Compositor_RegistryField);
    previousFactory.nullRefExceptionClass = FindClass("System", "NullReferenceException");
    previousFactory.populateMethod = viewApi.method(population, symbols::Entities_PopulationMethod, 1);
    previousFactory.playerIdMethod = viewApi.method(playerObj, symbols::Entities_PlayerIdMethod, 0);
    previousFactory.playerLookMethod = viewApi.method(playerObj, symbols::Entities_PlayerLookMethod, 0);
    for (size_t k = 0; k < symbols::Entities_PopulationDepFields.size(); ++k) {
        previousFactory.populationDependencies[k] = api.classGetFieldFromName(render, symbols::Entities_PopulationDepFields[k]);
    }
    size_t i = 0;
    for (const char* nameStr : symbols::Entities_FactoryRefFields) previousFactory.references[i++] = api.classGetFieldFromName(previousFactory.entitiesClass, nameStr);
    for (const char* nameStr : symbols::Entities_SolversRefFields) previousFactory.references[i++] = api.classGetFieldFromName(previousFactory.solversClass, nameStr);
    for (const char* nameStr : symbols::Entities_OptionsRefFields) previousFactory.references[i++] = api.classGetFieldFromName(previousFactory.optionsClass, nameStr);
    previousFactory.references[i++] = api.classGetFieldFromName(previousFactory.wsClass, symbols::Entities_WsField);
    for (const char* nameStr : symbols::Entities_YhRefFields) previousFactory.references[i++] = api.classGetFieldFromName(previousFactory.yhClass, nameStr);
    for (const char* nameStr : symbols::Entities_TnRefFields) previousFactory.references[i++] = api.classGetFieldFromName(previousFactory.tnClass, nameStr);
    previousFactory.references[i++] = api.classGetFieldFromName(previousFactory.looksClass, symbols::Entities_LookStaticField);
    previousFactory.previousConverters = {api.classGetFieldFromName(previousFactory.gwnClass, symbols::Entities_ConverterDictField),
                               api.classGetFieldFromName(previousFactory.gwmClass, symbols::Entities_ConverterRegField)};
    previousFactory.tileBounds = {api.classGetFieldFromName(previousFactory.entitiesClass, symbols::Entities_FactoryBoundsFields[0]),
                       api.classGetFieldFromName(previousFactory.entitiesClass, symbols::Entities_FactoryBoundsFields[1])};
    const auto hasField = [](void* fieldPtr) { return fieldPtr != nullptr; };
    return previousFactory.initBusField && previousFactory.populationServiceField && previousFactory.populationBusField && previousFactory.entityObjectField
        && previousFactory.looksPlayerField && previousFactory.evsRegistryField && previousFactory.compositorRegistryField
        && previousFactory.nullRefExceptionClass && previousFactory.playerIdMethod && previousFactory.playerLookMethod
        && BindMethod(previousFactory.populateMethod, previousFactory.originalPopulate)
        && BindMethod(previousFactory.looksClass, symbols::Entities_LookCacheMethod, 1, previousFactory.cachedLook)
        && BindMethod(entityLook, symbols::Entities_LookCopyMethod, 0, previousFactory.copyLook)
        && BindMethod(entityInfo, symbols::Entities_InfoIdMethod, 0, previousFactory.entityId)
        && Resolve(gameModule, "il2cpp_object_get_virtual_method", previousFactory.virtualMethod)
        && Resolve(gameModule, "il2cpp_object_unbox", previousFactory.unbox)
        && std::all_of(previousFactory.references.begin(), previousFactory.references.end(), hasField)
        && std::all_of(previousFactory.previousConverters.begin(), previousFactory.previousConverters.end(), hasField)
        && std::all_of(previousFactory.tileBounds.begin(), previousFactory.tileBounds.end(), hasField)
        && std::all_of(previousFactory.populationDependencies.begin(), previousFactory.populationDependencies.end(), hasField)
        && BindMethod(previousFactory.entitiesClass, symbols::Entities_FactoryInitMethod, 3, previousFactory.initEntities)
        && BindMethod(previousFactory.solversClass, symbols::Entities_SolversInitMethod, 2, previousFactory.initSolvers)
        && Resolve(gameModule, "il2cpp_field_static_set_value", previousFactory.writeStatic);
}


bool BindPopulationResume() {
    auto& previousFactory = entityFactoryApi;
    void* population = FindClass("", symbols::Entities_PopulationClass);
    void* context = FindClass("", symbols::Entities_PopulationContextClass);
    void* infos = FindClass("", symbols::Entities_PopulationInfosClass);
    void* actorList = FindClass("", symbols::Entities_PopulationActorsClass);
    void* looks = FindClass("", symbols::Entities_LookServiceClass);
    if (!population || !context || !infos || !actorList || !looks) return false;
    previousFactory.populationContextField = api.classGetFieldFromName(population, symbols::Entities_PopulationContextField);
    previousFactory.infosRegistryMethod = viewApi.method(context, symbols::Entities_PopulationInfosMethod, 0);
    previousFactory.actorsRegistryMethod = viewApi.method(context, symbols::Entities_PopulationActorsMethod, 0);
    previousFactory.infoByIdMethod = viewApi.method(infos, symbols::Entities_PopulationInfoByIdMethod, 1);
    previousFactory.actorByIdMethod = viewApi.method(actorList, symbols::Entities_PopulationActorByIdMethod, 1);
    previousFactory.lookMethod = viewApi.method(looks, symbols::Entities_LookResolveMethod, 1);
    return previousFactory.populationContextField && previousFactory.infosRegistryMethod && previousFactory.actorsRegistryMethod
        && previousFactory.infoByIdMethod && previousFactory.actorByIdMethod && previousFactory.lookMethod;
}


int OwningSecondarySession(void* service, void* busField) {
    if (!service || !busField || !secondaryOptions || GetCurrentThreadId() != mainThread) return 0;
    void* bus = nullptr;
    api.fieldGetValue(service, busField, &bus);
    if (!bus) return 0;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (bus == InterlockedCompareExchangePointer(&secondaryOptions[s - 1].bus, nullptr, nullptr)) {
            return s;
        }
    }
    return 0;
}


int SessionFromScene(UnityScene scene) {
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (worlds[s].created && sessionRenders[s].scene == scene) return s;
    }
    return 0;
}


#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
