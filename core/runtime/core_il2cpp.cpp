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

void* TypeImbrique(void* parent, const char* nom) {
    if (parent) {
        void* curseur = nullptr;
        while (const void* classe = pointeurApi.typesImbriques(parent, &curseur)) {
            void* type = const_cast<void*>(classe);
            if (std::strcmp(api.classGetName(type), nom) == 0) {
                return type;
            }
        }
    }
    return nullptr;
}


bool InstanceVivante(void* object, void* klass) {
    return object && api.objectGetClass(object) == klass && vueApi.isAlive(object, nullptr);
}


const void* MethodeAvecParametre(void* classe, const char* nom, void* parametre) {
    if (!classe || !parametre) {
        return nullptr;
    }
    void* curseur = nullptr;
    while (const void* methode = vueApi.methods(classe, &curseur)) {
        if (std::strcmp(vueApi.methodName(methode), nom) == 0 && vueApi.paramCount(methode) == 1
            && vueApi.classFromType(vueApi.parameter(methode, 0)) == parametre) {
            return methode;
        }
    }
    return nullptr;
}


// The host provides LieApiComptes through host_hooks.h.


bool LieApiSession() {
    apiSession.classeCompositeur = FindClass("Core.Engine.Compositor", "GameCompositor");
    apiSession.classeDocument = FindClass("UnityEngine.UIElements", "UIDocument");
    apiSession.classeLien = FindClass("Ankama.Launcher", "ZaapLink");
    apiSession.classeSecondaireConnexion = FindClass("", symbols::Session_SecondaryConnectionClass);
    apiSession.classeServiceChat = FindClass("", symbols::Session_ChatServiceClass);
    apiSession.classeFournisseurChat = FindClass("", symbols::Session_ChatCredentialsProviderClass);
    void* connexionChat = FindClass("", symbols::Session_ChatConnectionClass);
    void* launcher = FindClass("Ankama.Launcher", "LauncherConnection");
    if (!launcher || !apiSession.classeSecondaireConnexion || !apiSession.classeCompositeur || !connexionChat
        || !apiSession.classeServiceChat || !apiSession.classeFournisseurChat) {
        return false;
    }
    apiSession.lienPrimaireStatique = api.classGetFieldFromName(launcher, "s_zaapLink");
    apiSession.champBusCompositeur = api.classGetFieldFromName(apiSession.classeCompositeur, symbols::Compositor_BusField);
    apiSession.champBusConnexion = api.classGetFieldFromName(apiSession.classeSecondaireConnexion, symbols::Session_SecondaryConnectionBusField);
    apiSession.champBusChat = api.classGetFieldFromName(apiSession.classeServiceChat, symbols::Session_ChatServiceBusField);
    apiSession.champFournisseurChat = api.classGetFieldFromName(connexionChat, "credentialsProvider");
    const auto classeLien = apiSession.classeLien;
    const auto classeObjet = FindClass("UnityEngine", "Object");
    return apiSession.lienPrimaireStatique && apiSession.champBusCompositeur && apiSession.champBusConnexion
        && apiSession.champBusChat && apiSession.champFournisseurChat
        && BindMethod(apiSession.classeDocument, "get_gameObject", 0, apiSession.objetDocument)
        && BindMethod(apiSession.classeDocument, "get_panelSettings", 0, apiSession.reglagesDocument)
        && BindMethod(apiSession.classeDocument, "set_panelSettings", 1, apiSession.affecteReglages)
        && BindMethod(MethodeAvecParametre(classeObjet, "Instantiate", classeObjet), apiSession.dupliqueObjet)
        && BindMethod(classeLien, "get_opened", 0, apiSession.lienOuvert)
        && BindMethod(classeLien, "Start", 0, apiSession.ouvreLien)
        && BindMethod(classeLien, "Stop", 0, apiSession.fermeLien)
        && BindMethod(classeLien, "RequestApiToken", 1, apiSession.jeton)
        && BindMethod(classeLien, "GetSetting", 1, apiSession.reglage)
        && BindMethod(classeLien, "GetUserInfo", 0, apiSession.identite)
        && BindMethod(classeLien, "GetLanguage", 0, apiSession.langue)
        && BindMethod(classeLien, "IsUpdateAvailable", 0, apiSession.miseAJour)
        && BindMethod(classeLien, "SetLanguage", 1, apiSession.changeLangue);
}


bool LieApiInterface(HMODULE jeu) {
    size_t (*offsetChamp)(void*) = nullptr;
    void* (*champSuivant)(void*, void**) = nullptr;
    int (*drapeauxChamp)(const void*) = nullptr;
    const void* (*typeChamp)(const void*) = nullptr;
    if (!Resolve(jeu, "il2cpp_field_get_offset", offsetChamp)
        || !Resolve(jeu, "il2cpp_field_static_set_value", apiInterface.ecritStatique)) return false;
    apiInterface.classeBus = FindClass("", symbols::Bus_Class);
    if (!apiInterface.classeBus) return false;

    constexpr std::array<const char*, 4> classes{
        symbols::Ui_LayerServiceClass, symbols::Ui_ThemeServiceClass,
        symbols::Ui_ScreenServiceClass, symbols::Ui_TooltipServiceClass
    };
    constexpr std::array<const char*, 4> champs{
        symbols::Ui_LayerServiceBusField, symbols::Ui_ThemeServiceBusField,
        symbols::Ui_ScreenServiceBusField, symbols::Ui_TooltipServiceBusField
    };
    for (size_t i = 0; i < classes.size(); ++i) {
        auto& service = apiInterface.services[i];
        service.classe = FindClass("", classes[i]);
        if (!service.classe) return false;
        service.champBus = api.classGetFieldFromName(service.classe, champs[i]);
        if (!service.champBus) return false;
    }
    if (offsetChamp(apiInterface.services[0].champBus) != 0x18) return false;
#ifdef SHARED_ENGINE_HAS_VIEWPORT_LAYOUT
    // The existing document owner also manages the world viewport and its four UI masks.
    void* viewport = apiInterface.services[ApiInterface::viewportIndex].classe;
    BindMethod(vueApi.cameraClass, "get_rect", 0, apiInterface.viewportRect);
    apiInterface.viewportCameraField = api.classGetFieldFromName(viewport, symbols::Ui_ViewportCameraField);
    apiInterface.viewportApplyRect = vueApi.method(viewport, symbols::Ui_ViewportApplyRectMethod, 0);
    apiInterface.viewportLayoutBars = vueApi.method(viewport, symbols::Ui_ViewportLayoutBarsMethod, 0);
    if (!apiInterface.viewportCameraField || !apiInterface.viewportApplyRect || !apiInterface.viewportLayoutBars) {
        Log("view=viewport_bindings_missing");
    }
#endif
    void* classeVues = FindClass("", symbols::Ui_ViewHubBaseClass);
    void* busVues = classeVues ? api.classGetFieldFromName(classeVues, symbols::Ui_ViewHubBusField) : nullptr;
    if (!busVues || offsetChamp(busVues) != 0x18) return false;

    void* serviceCalques = apiInterface.services[0].classe;
    for (size_t i = 0; i < symbols::Ui_LayerStaticFields.size(); ++i) {
        apiInterface.champsCalques[i] = api.classGetFieldFromName(serviceCalques, symbols::Ui_LayerStaticFields[i]);
        if (!apiInterface.champsCalques[i] || offsetChamp(apiInterface.champsCalques[i]) != i * sizeof(void*)) return false;
    }
    apiInterface.champListe = api.classGetFieldFromName(serviceCalques, symbols::Ui_LayerListField);
    if (!apiInterface.champListe || offsetChamp(apiInterface.champListe) != offsetof(DispositionInterface, liste)) return false;
    apiInterface.classeCalque = FindClass("Core.Services.UI.Common", "Layer");
    if (!apiInterface.classeCalque) return false;
    apiInterface.champOrdre = api.classGetFieldFromName(apiInterface.classeCalque, symbols::Ui_LayerOrderField);
    apiInterface.champNom = api.classGetFieldFromName(apiInterface.classeCalque, symbols::Ui_LayerNameField);
    apiInterface.constructeurCalque = vueApi.method(apiInterface.classeCalque, ".ctor", 2);
    apiInterface.classeGestionnaireWidgets = FindClass("", symbols::Ui_WidgetsManagerClass);
    if (apiInterface.classeGestionnaireWidgets) {
        apiInterface.champGestionnaireWidgets = api.classGetFieldFromName(apiInterface.classeGestionnaireWidgets, symbols::Ui_WidgetsManagerBackingField);
    }
    BindMethod(FindClass("UnityEngine.UIElements", "VisualElement"), "get_panel", 0, apiInterface.panneauVisuel);
    BindMethod(apiInterface.classeBus, symbols::Bus_ResumeMethod, 0, apiInterface.reprendBusReseau);
    // Resolve the network bus pauseCount field from metadata (Int32 at +0x18 in the observed layout).
    apiInterface.champPauseCountBus = nullptr;
    void* classeInt32 = FindClass("System", "Int32");
    if (classeInt32
        && Resolve(jeu, "il2cpp_class_get_fields", champSuivant)
        && Resolve(jeu, "il2cpp_field_get_flags", drapeauxChamp)
        && Resolve(jeu, "il2cpp_field_get_type", typeChamp)) {
        void* iter = nullptr;
        while (void* f = champSuivant(apiInterface.classeBus, &iter)) {
            if ((drapeauxChamp(f) & 0x10) != 0) continue;
            if (vueApi.classFromType(typeChamp(f)) == classeInt32 && offsetChamp(f) == 0x18) {
                apiInterface.champPauseCountBus = f;
                break;
            }
        }
    }
    return apiInterface.champOrdre && offsetChamp(apiInterface.champOrdre) == 0x10
        && apiInterface.champNom && apiInterface.constructeurCalque;
}


bool LieApiAmorcage(HMODULE jeu) {
    if (!Resolve(jeu, "il2cpp_class_get_type", apiAmorcage.typeClasse)
        || !Resolve(jeu, "il2cpp_type_get_object", apiAmorcage.objetType)
        || !Resolve(jeu, "il2cpp_string_new", apiAmorcage.chaine)
        || !Resolve(jeu, "il2cpp_field_set_value", apiAmorcage.ecritChamp)
        || !Resolve(jeu, "il2cpp_field_set_value_object", apiAmorcage.ecritReference)
        || !Resolve(jeu, "il2cpp_raise_exception", apiAmorcage.leveException)) {
        return false;
    }
    void* curseur = nullptr;
    while (const void* methode = vueApi.methods(apiSession.classeLien, &curseur)) {
        if (std::strcmp(vueApi.methodName(methode), ".ctor") == 0 && vueApi.paramCount(methode) == 1) {
            void* classe = vueApi.classFromType(vueApi.parameter(methode, 0));
            if (classe && std::strcmp(api.classGetName(classe), "ZaapClientParameters") == 0) {
                apiAmorcage.classeParametres = classe;
                apiAmorcage.constructeurLien = methode;
                break;
            }
        }
    }
    apiAmorcage.classeObjet = FindClass("UnityEngine", "GameObject");
    apiAmorcage.classeCanvas = FindClass("UnityEngine", "Canvas");
    apiAmorcage.classeException = FindClass("System", "InvalidOperationException");
    if (!apiAmorcage.constructeurLien || !apiAmorcage.classeObjet || !apiAmorcage.classeException) {
        return false;
    }
    apiAmorcage.constructeurObjet = vueApi.method(apiAmorcage.classeObjet, ".ctor", 1);
    apiAmorcage.constructeurException = vueApi.method(apiAmorcage.classeException, ".ctor", 1);
    void* tache = FindClass("Cysharp.Threading.Tasks", "UniTask");
    void* type = FindClass("System", "Type");
    return apiAmorcage.constructeurObjet && apiAmorcage.constructeurException
        && BindMethod(apiAmorcage.classeParametres, "Valid", 0, apiAmorcage.parametresValides)
        && BindMethod(FindClass("System", "String"), "op_Equality", 2, apiAmorcage.chainesEgales)
        && BindMethod(tache, "get_Status", 0, apiAmorcage.etatTache)
        && BindMethod(TypeImbrique(tache, "Awaiter"), "GetResult", 0, apiAmorcage.resultatTache)
        && BindMethod(FindClass(symbols::Session_PrimaryUiTagNamespace, symbols::Session_PrimaryUiTagClass),
                      symbols::Session_PrimaryUiTagMethod, 0, apiAmorcage.tagInterfacePrimaire)
        && BindMethod(apiAmorcage.classeObjet, "FindWithTag", 1, apiAmorcage.trouveObjet)
        && BindMethod(MethodeAvecParametre(apiAmorcage.classeObjet, "GetComponent", type), apiAmorcage.litComposant)
        && BindMethod(MethodeAvecParametre(apiAmorcage.classeObjet, "AddComponent", type), apiAmorcage.ajouteComposant)
        && BindMethod(apiAmorcage.classeObjet, "get_activeSelf", 0, apiAmorcage.objetActif)
        && BindMethod(apiAmorcage.classeObjet, "SetActive", 1, apiAmorcage.activeObjet)
        && BindMethod(FindClass("UnityEngine", "Object"), "DontDestroyOnLoad", 1, apiAmorcage.conserveObjet)
        && BindMethod(apiSession.classeDocument, "get_visualTreeAsset", 0, apiAmorcage.litUxml)
        && BindMethod(apiSession.classeDocument, "set_visualTreeAsset", 1, apiAmorcage.affecteUxml)
        && BindMethod(vueApi.cameraClass, "get_main", 0, apiAmorcage.cameraPrincipale)
        && BindMethod(apiAmorcage.classeCanvas, "set_renderMode", 1, apiAmorcage.modeCanvas)
        && BindMethod(apiAmorcage.classeCanvas, "set_worldCamera", 1, apiAmorcage.cameraCanvas);
}


bool LieApiCarte(HMODULE jeu) {
    const void* (*typeChamp)(const void*) = nullptr;
    if (!Resolve(jeu, "il2cpp_field_get_type", typeChamp)) return false;
    apiCarte.camera.classe = FindClass("", symbols::World_CameraControllerClass);
    apiCarte.chargement.classe = FindClass("", symbols::World_MapLoaderClass);
    apiCarte.cellules.classe = FindClass("Core.World", "InteractiveCellManager");
    apiCarte.curseur.classe = FindClass("", symbols::World_CursorServiceClass);
    apiCarte.interaction.classe = FindClass("", symbols::World_InteractionServiceClass);
    apiCarte.masqueMonde.classe = FindClass("", symbols::World_MaskServiceClass);
    apiCarte.frustum.classe = FindClass("", symbols::World_FrustumServiceClass);
    apiCarte.classePrevisuCombat = FindClass("", symbols::Fight_PreviewServiceClass);
    apiCarte.classePlacementReseau = FindClass("", symbols::Fight_PlacementNetClass);
    apiCarte.classeServicePlacement = FindClass("", symbols::Fight_PlacementServiceClass);
    apiCarte.classeTourCombat = FindClass("", symbols::Fight_TurnServiceClass);
    apiCarte.classeRepriseCombat = FindClass("", symbols::Fight_ReconnectServiceClass);
    apiCarte.classeDelegue = FindClass("System", "Delegate");
    apiCarte.classeSelectionCellules = FindClass("", symbols::Fight_CellSelectionClass);
    apiCarte.classeDragAndDrop = FindClass("Core.UILogic.Components.DragAndDrop", "DragAndDropManipulator");
    apiCarte.classeMenuContextuel = FindClass("Core.UILogic.Components.ContextMenu", "DofusContextualMenuService");
    apiCarte.classeCarteUiFhw = FindClass("", symbols::Ui_MapUiClass);
    apiCarte.classeTransitionEpa = FindClass("", symbols::World_MapTransitionClass);
    apiCarte.classeTitreEyb = FindClass("", symbols::Ui_WindowTitleServiceClass);
    apiCarte.classeAnimator2D = FindClass("Ankama.Animations", "Animator2D");
    apiCarte.classeUrpCameraData = FindClass("UnityEngine.Rendering.Universal", "UniversalAdditionalCameraData");
    apiCarte.classeIconesEntitesEwm = FindClass("", symbols::Entities_IconServiceClass);
    apiCarte.classeTextesExu = FindClass("", symbols::Entities_FloatingTextServiceClass);
    void* classeEwk = FindClass("", symbols::Entities_IconPoolClass);
    void* classeUe = FindClass("", symbols::World_MapRendererClass);
    void* classeTu = FindClass("", symbols::World_MapDataClass);
    void* classeTt = FindClass("", symbols::World_PreviousMapDataClass);
    if (!apiCarte.camera.classe || !apiCarte.chargement.classe || !apiCarte.cellules.classe
        || !apiCarte.curseur.classe || !apiCarte.interaction.classe
        || !apiCarte.masqueMonde.classe || !apiCarte.frustum.classe || !apiCarte.classePrevisuCombat
        || !apiCarte.classePlacementReseau || !apiCarte.classeServicePlacement
        || !apiCarte.classeTourCombat || !apiCarte.classeRepriseCombat
        || !apiCarte.classeDelegue || !apiCarte.classeSelectionCellules
        || !apiCarte.classeDragAndDrop || !apiCarte.classeMenuContextuel
        || !apiCarte.classeCarteUiFhw || !apiCarte.classeTransitionEpa
        || !apiCarte.classeTitreEyb || !apiCarte.classeAnimator2D
        || !apiCarte.classeUrpCameraData || !apiCarte.classeIconesEntitesEwm
        || !apiCarte.classeTextesExu || !classeEwk
        || !classeUe || !classeTu || !classeTt) {
        return false;
    }
    apiCarte.camera.champBus = api.classGetFieldFromName(apiCarte.camera.classe, symbols::World_CameraControllerBusField);
    apiCarte.chargement.champBus = api.classGetFieldFromName(apiCarte.chargement.classe, symbols::World_MapLoaderBusField);
    apiCarte.cellules.champBus = api.classGetFieldFromName(apiCarte.cellules.classe, symbols::World_InteractiveCellsBusField);
    apiCarte.curseur.champBus = api.classGetFieldFromName(apiCarte.curseur.classe, symbols::World_CursorServiceBusField);
    apiCarte.interaction.champBus = api.classGetFieldFromName(apiCarte.interaction.classe, symbols::World_InteractionServiceBusField);
    apiCarte.masqueMonde.champBus = api.classGetFieldFromName(apiCarte.masqueMonde.classe, symbols::World_MaskServiceBusField);
    apiCarte.frustum.champBus = api.classGetFieldFromName(apiCarte.frustum.classe, symbols::World_FrustumServiceBusField);
    apiCarte.champBusPrevisuCombat = api.classGetFieldFromName(apiCarte.classePrevisuCombat, symbols::Fight_PreviewServiceBusField);
    apiCarte.champServicePlacement = api.classGetFieldFromName(apiCarte.classePlacementReseau, symbols::Fight_PlacementNetServiceField);
    apiCarte.champBusPlacement = api.classGetFieldFromName(apiCarte.classeServicePlacement, symbols::Fight_PlacementServiceBusField);
    apiCarte.champBusTourCombat = api.classGetFieldFromName(apiCarte.classeTourCombat, symbols::Fight_TurnServiceBusField);
    apiCarte.champBusRepriseCombat = api.classGetFieldFromName(apiCarte.classeRepriseCombat, symbols::Fight_ReconnectServiceBusField);
    apiCarte.champCibleDelegue = api.classGetFieldFromName(apiCarte.classeDelegue, "m_target");
    apiCarte.champRenduSelection = api.classGetFieldFromName(apiCarte.classeSelectionCellules, symbols::Fight_CellSelectionRendererField);
    apiCarte.champBusDragAndDrop = api.classGetFieldFromName(apiCarte.classeDragAndDrop, "m_messageBus");
    apiCarte.champCellulesMenuContextuel = api.classGetFieldFromName(apiCarte.classeMenuContextuel, "m_interactiveCellService");
    apiCarte.champElementCarteUiFhw = api.classGetFieldFromName(apiCarte.classeCarteUiFhw, symbols::Ui_MapUiElementField);
    apiCarte.champElementDragCarteUiFhw = api.classGetFieldFromName(apiCarte.classeCarteUiFhw, symbols::Ui_MapUiDragElementField);
    apiCarte.champCameraTransitionEpa = api.classGetFieldFromName(apiCarte.classeTransitionEpa, symbols::World_MapTransitionCameraField);
    apiCarte.champObjetTransitionEpa = api.classGetFieldFromName(apiCarte.classeTransitionEpa, symbols::World_MapTransitionObjectField);
    apiCarte.champBusTitreEyb = api.classGetFieldFromName(apiCarte.classeTitreEyb, symbols::Ui_WindowTitleServiceBusField);
    apiCarte.champTuRenduUe = api.classGetFieldFromName(classeUe, symbols::World_MapRendererCurrentMapField);
    apiCarte.champTtRenduUe = api.classGetFieldFromName(classeUe, symbols::World_MapRendererPreviousMapField);
    apiCarte.champMapIdTu = api.classGetFieldFromName(classeTu, symbols::World_MapDataIdField);
    apiCarte.champMapIdTt = api.classGetFieldFromName(classeTt, symbols::World_PreviousMapDataIdField);
    apiCarte.classeTu = classeTu;
    apiCarte.champDictVentTu = api.classGetFieldFromName(classeTu, symbols::World_MapDataWindDictField);
    apiCarte.champDictVaguesTu = api.classGetFieldFromName(classeTu, symbols::World_MapDataWaveDictField);
    apiCarte.champTexBruitTu = api.classGetFieldFromName(classeTu, symbols::World_MapDataNoiseTextureField);
    apiCarte.champPostProcessTu = api.classGetFieldFromName(classeTu, symbols::World_MapDataPostProcessField);
    apiCarte.classeDictTexTu = apiCarte.champDictVentTu
        ? vueApi.classFromType(typeChamp(apiCarte.champDictVentTu)) : nullptr;
    apiCarte.champDictTexCompte = apiCarte.classeDictTexTu
        ? api.classGetFieldFromName(apiCarte.classeDictTexTu, "_count") : nullptr;
    apiCarte.ctorDictTexTu = apiCarte.classeDictTexTu ? vueApi.method(apiCarte.classeDictTexTu, ".ctor", 0) : nullptr;
    apiCarte.methodeAppliqueGlobalesUe = vueApi.method(classeUe, symbols::World_MapRendererApplyGlobalsMethod, 0);
    apiCarte.champStagingUe = api.classGetFieldFromName(classeUe, symbols::World_MapRendererStagingField);
    apiCarte.classeStagingEoz = FindClass("", symbols::World_StagingServiceClass);
    apiCarte.champStagingManagerEoz = apiCarte.classeStagingEoz
        ? api.classGetFieldFromName(apiCarte.classeStagingEoz, symbols::World_StagingManagerBackingField) : nullptr;
    void* classeStagingMgr = FindClass("Editor.AleCore.Data.Staging", "StagingManager");
    apiCarte.champFreqManagerStaging = classeStagingMgr
        ? api.classGetFieldFromName(classeStagingMgr, "shaderFrequencyManager") : nullptr;
    void* classeFreqMgr = FindClass("AleCore.Services", "ShaderFrequencyManager");
    apiCarte.champSyncOffsetFreq = classeFreqMgr
        ? api.classGetFieldFromName(classeFreqMgr, "loadedMapTimeSyncOffset") : nullptr;
    void* classeShaderConst = FindClass("Ankama.Animations.Rendering", "ShaderConstants");
    apiCarte.champIdSyncTimeShader = classeShaderConst
        ? api.classGetFieldFromName(classeShaderConst, "SynchronisationTime") : nullptr;
    void* classeShaderUnity = FindClass("UnityEngine", "Shader");
    apiCarte.champTexturesTt = api.classGetFieldFromName(classeTt, symbols::World_PreviousMapDataTexturesField);
    void* classeListeTex = apiCarte.champTexturesTt
        ? vueApi.classFromType(typeChamp(apiCarte.champTexturesTt)) : nullptr;
    apiCarte.champListeTexItems = classeListeTex ? api.classGetFieldFromName(classeListeTex, "_items") : nullptr;
    apiCarte.champListeTexTaille = classeListeTex ? api.classGetFieldFromName(classeListeTex, "_size") : nullptr;
    for (size_t i = 0; i < symbols::World_MapDataTextureFields.size(); ++i) {
        apiCarte.champsTexturesTu[i] = api.classGetFieldFromName(classeTu, symbols::World_MapDataTextureFields[i]);
    }
    apiCarte.typeUrpCameraData = TypeUnity(apiCarte.classeUrpCameraData);
    apiCarte.urp = UrpCameraFields::Read([](const char* name) {
        return api.classGetFieldFromName(apiCarte.classeUrpCameraData, name);
    });
    apiCarte.champBusIconesEwm = api.classGetFieldFromName(apiCarte.classeIconesEntitesEwm, symbols::Entities_IconServiceBusField);
    apiCarte.champObjetIconesEwm = api.classGetFieldFromName(apiCarte.classeIconesEntitesEwm, symbols::Entities_IconServiceObjectField);
    apiCarte.champPoolIconesEwm = api.classGetFieldFromName(apiCarte.classeIconesEntitesEwm, symbols::Entities_IconServicePoolField);
    apiCarte.champObjetPoolEwk = api.classGetFieldFromName(classeEwk, symbols::Entities_IconPoolObjectField);
    apiCarte.champParentTextesExu = api.classGetFieldFromName(apiCarte.classeTextesExu, symbols::Entities_FloatingTextParentField);
    apiCarte.typeAnimator2D = TypeUnity(apiCarte.classeAnimator2D);
    apiCarte.champAnimDefinition = api.classGetFieldFromName(apiCarte.classeAnimator2D, "definition");
    apiCarte.champAnimSkin = api.classGetFieldFromName(apiCarte.classeAnimator2D, "skin");
    apiCarte.champAnimSkinsListe = api.classGetFieldFromName(apiCarte.classeAnimator2D, symbols::Entities_AnimatorSkinsListField);
    void* classeListeSkins = apiCarte.champAnimSkinsListe
        ? vueApi.classFromType(typeChamp(apiCarte.champAnimSkinsListe)) : nullptr;
    apiCarte.champListeSkinsItems = classeListeSkins ? api.classGetFieldFromName(classeListeSkins, "_items") : nullptr;
    apiCarte.champListeSkinsTaille = classeListeSkins ? api.classGetFieldFromName(classeListeSkins, "_size") : nullptr;
    // Selective cleanup can run only when the map bundle cache is available.
    apiCarte.classeUu = FindClass("", symbols::World_AssetBundleCacheClass);
    apiCarte.champDglbUu = apiCarte.classeUu ? api.classGetFieldFromName(apiCarte.classeUu, symbols::World_AssetBundleCacheDictField) : nullptr;
    if (apiCarte.classeUu) {
        BindMethod(apiCarte.classeUu, "Release", 2, apiCarte.releaseCarteUu);
    }
    void* (*elementClasse)(void*) = nullptr;
    std::int32_t (*tailleElemTableau)(const void*) = nullptr;
    size_t (*offsetChampUu)(void*) = nullptr;
    if (apiCarte.champDglbUu && apiCarte.releaseCarteUu
        && Resolve(jeu, "il2cpp_class_get_element_class", elementClasse)
        && Resolve(jeu, "il2cpp_class_array_element_size", tailleElemTableau)
        && Resolve(jeu, "il2cpp_field_get_offset", offsetChampUu)) {
        void* classeDglb = vueApi.classFromType(typeChamp(apiCarte.champDglbUu));
        if (classeDglb) {
            apiCarte.champEntriesDglb = api.classGetFieldFromName(classeDglb, "_entries");
            apiCarte.champCountDglb = api.classGetFieldFromName(classeDglb, "_count");
            void* classeTabDglb = apiCarte.champEntriesDglb
                ? vueApi.classFromType(typeChamp(apiCarte.champEntriesDglb)) : nullptr;
            void* classeEntreeDglb = classeTabDglb ? elementClasse(classeTabDglb) : nullptr;
            void* chHash = classeEntreeDglb ? api.classGetFieldFromName(classeEntreeDglb, "hashCode") : nullptr;
            void* chKey = classeEntreeDglb ? api.classGetFieldFromName(classeEntreeDglb, "key") : nullptr;
            void* chVal = classeEntreeDglb ? api.classGetFieldFromName(classeEntreeDglb, "value") : nullptr;
            if (classeEntreeDglb && chHash && chKey && chVal) {
                const size_t offH = offsetChampUu(chHash);
                const size_t offK = offsetChampUu(chKey);
                const size_t offV = offsetChampUu(chVal);
                if (offH >= 16 && offK >= 16 && offV >= 16) {
                    apiCarte.tailleEntreeDglb = tailleElemTableau(classeEntreeDglb);
                    apiCarte.offsetHashDglb = offH - 16;
                    apiCarte.offsetKeyDglb = offK - 16;
                    apiCarte.offsetValueDglb = offV - 16;
                    void* classeDictMap = vueApi.classFromType(typeChamp(chVal));
                    if (classeDictMap) {
                        apiCarte.champEntriesMapUu = api.classGetFieldFromName(classeDictMap, "_entries");
                        apiCarte.champCountMapUu = api.classGetFieldFromName(classeDictMap, "_count");
                        apiCarte.champFreeCountMapUu = api.classGetFieldFromName(classeDictMap, "_freeCount");
                        void* classeTabMap = apiCarte.champEntriesMapUu
                            ? vueApi.classFromType(typeChamp(apiCarte.champEntriesMapUu)) : nullptr;
                        void* classeEntreeMap = classeTabMap ? elementClasse(classeTabMap) : nullptr;
                        void* chMapHash = classeEntreeMap ? api.classGetFieldFromName(classeEntreeMap, "hashCode") : nullptr;
                        void* chMapKey = classeEntreeMap ? api.classGetFieldFromName(classeEntreeMap, "key") : nullptr;
                        if (classeEntreeMap && chMapHash && chMapKey) {
                            const size_t offMh = offsetChampUu(chMapHash);
                            const size_t offMk = offsetChampUu(chMapKey);
                            if (offMh >= 16 && offMk >= 16) {
                                apiCarte.tailleEntreeMapUu = tailleElemTableau(classeEntreeMap);
                                apiCarte.offsetHashMapUu = offMh - 16;
                                apiCarte.offsetKeyMapUu = offMk - 16;
                            }
                        }
                    }
                }
            }
        }
    }
    // Copy map effect values individually to avoid bypassing GC write barriers.
    // The staging field is populated only between Preload and Load.
    apiCarte.champRefractionTu = nullptr;
    apiCarte.champStagingTtTu = nullptr;
    apiCarte.champsValeurTu.clear();
    void* (*champSuivantMhy)(void*, void**) = nullptr;
    int (*drapeauxChampMhy)(const void*) = nullptr;
    bool (*estTypeValeurTu)(const void*) = nullptr;
    std::int32_t (*tailleValeurTu)(void*, std::uint32_t*) = nullptr;
    if (offsetChampUu && apiCarte.champDictVaguesTu
        && Resolve(jeu, "il2cpp_class_get_fields", champSuivantMhy)
        && Resolve(jeu, "il2cpp_field_get_flags", drapeauxChampMhy)
        && Resolve(jeu, "il2cpp_class_is_valuetype", estTypeValeurTu)
        && Resolve(jeu, "il2cpp_class_value_size", tailleValeurTu)) {
        const size_t minOffShader = offsetChampUu(apiCarte.champDictVaguesTu) + sizeof(void*);
        void* classeBool = FindClass("System", "Boolean");
        bool stagingTtAmbigu = false;
        void* iterTu = nullptr;
        while (void* champ = champSuivantMhy(classeTu, &iterTu)) {
            if ((drapeauxChampMhy(champ) & 0x10) != 0) continue; // Instance fields only.
            const size_t off = offsetChampUu(champ);
            void* clsChamp = vueApi.classFromType(typeChamp(champ));
            if (!clsChamp) continue;
            if (clsChamp == classeTt) {
                if (!apiCarte.champStagingTtTu && !stagingTtAmbigu) {
                    apiCarte.champStagingTtTu = champ;
                } else {
                    apiCarte.champStagingTtTu = nullptr;
                    stagingTtAmbigu = true;
                }
                continue;
            }
            if (!estTypeValeurTu(clsChamp)) continue;
            if (off == 0x19 && clsChamp == classeBool && !apiCarte.champRefractionTu) {
                apiCarte.champRefractionTu = champ;
                continue;
            }
            if (off >= minOffShader) {
                std::uint32_t align = 0;
                const std::int32_t taille = tailleValeurTu(clsChamp, &align);
                if (taille > 0 && taille <= 512) {
                    apiCarte.champsValeurTu.push_back({champ, off, static_cast<std::size_t>(taille)});
                }
            }
        }
    }
    // In 3.8.0 the animation caches are dictionaries at +0x58 (definitions) and +0x38 (skins).
    // The HashSet at +0x30 lacks _freeCount.
    apiCarte.classeMhy = FindClass("", symbols::World_AnimatedAssetCacheClass);
    if (apiCarte.classeMhy && offsetChampUu && champSuivantMhy && drapeauxChampMhy) {
        void* iter = nullptr;
        while (void* champ = champSuivantMhy(apiCarte.classeMhy, &iter)) {
            if ((drapeauxChampMhy(champ) & 0x10) == 0) continue; // FIELD_ATTRIBUTE_STATIC
            const size_t off = offsetChampUu(champ);
            if ((off == 0x58 || off == 0x50) && !apiCarte.champFhodMhy) {
                void* cls = vueApi.classFromType(typeChamp(champ));
                void* cnt = cls ? api.classGetFieldFromName(cls, "_count") : nullptr;
                void* freeCnt = cls ? api.classGetFieldFromName(cls, "_freeCount") : nullptr;
                if (cnt && freeCnt) {
                    apiCarte.champFhodMhy = champ;
                    apiCarte.champCountFhodMhy = cnt;
                    apiCarte.champFreeCountFhodMhy = freeCnt;
                }
            } else if ((off == 0x38 || off == 0x30) && !apiCarte.champFhnyMhy) {
                void* cls = vueApi.classFromType(typeChamp(champ));
                void* cnt = cls ? api.classGetFieldFromName(cls, "_count") : nullptr;
                void* freeCnt = cls ? api.classGetFieldFromName(cls, "_freeCount") : nullptr;
                if (cnt && freeCnt) {
                    apiCarte.champFhnyMhy = champ;
                    apiCarte.champCountFhnyMhy = cnt;
                    apiCarte.champFreeCountFhnyMhy = freeCnt;
                }
            }
        }
    }
    // Optional handles for periodic managed heap diagnostics.
    if (void* clsAddr = FindClass("UnityEngine.AddressableAssets", "Addressables")) {
        apiCarte.champAddrInstance = api.classGetFieldFromName(clsAddr, "m_AddressablesInstance");
        void* clsImpl = apiCarte.champAddrInstance ? vueApi.classFromType(typeChamp(apiCarte.champAddrInstance)) : nullptr;
        if (clsImpl) {
            apiCarte.champAddrRes2Handle = api.classGetFieldFromName(clsImpl, "m_resultToHandle");
            if (void* clsR2h = apiCarte.champAddrRes2Handle ? vueApi.classFromType(typeChamp(apiCarte.champAddrRes2Handle)) : nullptr) {
                apiCarte.champAddrRes2HandleEntries = api.classGetFieldFromName(clsR2h, "_entries");
                apiCarte.champAddrRes2HandleCount = api.classGetFieldFromName(clsR2h, "_count");
                apiCarte.champAddrRes2HandleFree = api.classGetFieldFromName(clsR2h, "_freeCount");
                if (apiCarte.champAddrRes2HandleEntries && elementClasse && tailleElemTableau && offsetChampUu) {
                    void* clsTab = vueApi.classFromType(typeChamp(apiCarte.champAddrRes2HandleEntries));
                    void* clsEnt = clsTab ? elementClasse(clsTab) : nullptr;
                    void* chHash = clsEnt ? api.classGetFieldFromName(clsEnt, "hashCode") : nullptr;
                    void* chKey = clsEnt ? api.classGetFieldFromName(clsEnt, "key") : nullptr;
                    void* chVal = clsEnt ? api.classGetFieldFromName(clsEnt, "value") : nullptr;
                    if (clsEnt && chHash && chKey) {
                        const size_t offH = offsetChampUu(chHash);
                        const size_t offK = offsetChampUu(chKey);
                        if (offH >= 16 && offK >= 16) {
                            apiCarte.tailleEntreeRes2Handle = tailleElemTableau(clsEnt);
                            apiCarte.offsetHashRes2Handle = offH - 16;
                            apiCarte.offsetKeyRes2Handle = offK - 16;
                        }
                    }
                    if (clsEnt && chVal) {
                        std::int32_t (*tailleValeur)(void*, std::uint32_t*) = nullptr;
                        if (Resolve(jeu, "il2cpp_class_value_size", tailleValeur)) {
                            void* clsVal = vueApi.classFromType(typeChamp(chVal));
                            const size_t offV = offsetChampUu(chVal);
                            std::uint32_t alignVal = 0;
                            const std::int32_t szVal = clsVal ? tailleValeur(clsVal, &alignVal) : 0;
                            if (offV >= 16 && szVal > 0 && szVal <= 64
                                && static_cast<std::int32_t>((offV - 16) + static_cast<size_t>(szVal)) <= apiCarte.tailleEntreeRes2Handle) {
                                apiCarte.offsetValueRes2Handle = offV - 16;
                                apiCarte.tailleValueRes2Handle = szVal;
                            }
                        }
                    }
                }
            }
            if (vueApi.methods && vueApi.methodName && vueApi.paramCount && vueApi.parameter) {
                bool (*estGenerique)(const void*) = nullptr;
                Resolve(jeu, "il2cpp_method_is_generic", estGenerique);
                void* iter = nullptr;
                while (const void* m = vueApi.methods(clsImpl, &iter)) {
                    const char* nm = vueApi.methodName(m);
                    if (!nm || std::strcmp(nm, "Release") != 0 || vueApi.paramCount(m) != 1) continue;
                    if (estGenerique && estGenerique(m)) continue;
                    const void* pType = vueApi.parameter(m, 0);
                    void* pCls = pType ? vueApi.classFromType(pType) : nullptr;
                    if (pCls && std::strcmp(api.classGetName(pCls), "AsyncOperationHandle") == 0) {
                        apiCarte.methodeAddrReleaseHandle = m;
                        break;
                    }
                }
            }
            apiCarte.champAddrSceneInst = api.classGetFieldFromName(clsImpl, "m_SceneInstances");
            if (void* clsScene = apiCarte.champAddrSceneInst ? vueApi.classFromType(typeChamp(apiCarte.champAddrSceneInst)) : nullptr) {
                apiCarte.champAddrSceneInstCount = api.classGetFieldFromName(clsScene, "_count");
            }
            apiCarte.champAddrRm = api.classGetFieldFromName(clsImpl, "m_ResourceManager");
            void* clsRm = apiCarte.champAddrRm ? vueApi.classFromType(typeChamp(apiCarte.champAddrRm)) : nullptr;
            if (clsRm) {
                apiCarte.champRmOpCache = api.classGetFieldFromName(clsRm, "m_AssetOperationCache");
                if (void* clsOp = apiCarte.champRmOpCache ? vueApi.classFromType(typeChamp(apiCarte.champRmOpCache)) : nullptr) {
                    apiCarte.champRmOpCacheCount = api.classGetFieldFromName(clsOp, "_count");
                    apiCarte.champRmOpCacheFree = api.classGetFieldFromName(clsOp, "_freeCount");
                }
                apiCarte.champRmInstOps = api.classGetFieldFromName(clsRm, "m_TrackedInstanceOperations");
                if (void* clsInst = apiCarte.champRmInstOps ? vueApi.classFromType(typeChamp(apiCarte.champRmInstOps)) : nullptr) {
                    apiCarte.champRmInstOpsCount = api.classGetFieldFromName(clsInst, "_count");
                }
                apiCarte.champRmDefCb = api.classGetFieldFromName(clsRm, "m_DeferredCompleteCallbacks");
                if (void* clsDef = apiCarte.champRmDefCb ? vueApi.classFromType(typeChamp(apiCarte.champRmDefCb)) : nullptr) {
                    apiCarte.champRmDefCbSize = api.classGetFieldFromName(clsDef, "_size");
                }
            }
        }
    }
    bool rendusZonesOk = true;
    for (size_t i = 0; i < symbols::World_ZoneRenderers.size(); ++i) {
        void* cls = FindClass("", symbols::World_ZoneRenderers[i].first);
        void* champ = cls ? api.classGetFieldFromName(cls, symbols::World_ZoneRenderers[i].second) : nullptr;
        apiCarte.rendusZones[i] = {cls, champ};
        if (!cls || !champ) rendusZonesOk = false;
    }
    for (size_t i = 0; i < symbols::World_FrustumShapeFields.size(); ++i) {
        apiCarte.champsFrustumFormes[i] = api.classGetFieldFromName(apiCarte.frustum.classe, symbols::World_FrustumShapeFields[i]);
    }
    apiCarte.champFrustumFleche = api.classGetFieldFromName(apiCarte.frustum.classe, symbols::World_FrustumArrowField);
    void* classeFrustumShape = apiCarte.champsFrustumFormes[0]
        ? vueApi.classFromType(typeChamp(apiCarte.champsFrustumFormes[0])) : nullptr;
    apiCarte.champColliderFrustum = classeFrustumShape
        ? api.classGetFieldFromName(classeFrustumShape, symbols::World_FrustumColliderField) : nullptr;
    apiCarte.classeServiceCameraEow = FindClass("", symbols::World_CameraServiceClass);
    apiCarte.champCameraEow = apiCarte.classeServiceCameraEow
        ? api.classGetFieldFromName(apiCarte.classeServiceCameraEow, symbols::World_CameraServiceBackingField) : nullptr;
    apiCarte.champParentTuilesStatique = api.classGetFieldFromName(apiCarte.chargement.classe, symbols::World_MapLoaderTilesParentBackingField);
    apiCarte.classeCameraDragTj = FindClass("", symbols::World_CameraDragClass);
    apiCarte.champDragCameraStatique = apiCarte.classeCameraDragTj
        ? api.classGetFieldFromName(apiCarte.classeCameraDragTj, symbols::World_CameraDragBackingField) : nullptr;
    void* transform = FindClass("UnityEngine", "Transform");
    void* comportement = FindClass("UnityEngine", "Behaviour");
    if (transform) {
        apiCarte.litPositionTransform = vueApi.method(transform, "get_position", 0);
        apiCarte.ecritPositionTransform = vueApi.method(transform, "set_position", 1);
        apiCarte.litRotationTransform = vueApi.method(transform, "get_rotation", 0);
        apiCarte.ecritRotationTransform = vueApi.method(transform, "set_rotation", 1);
    }
    const auto champsFrustumOk = std::all_of(apiCarte.champsFrustumFormes.begin(),
                                             apiCarte.champsFrustumFormes.end(),
                                             [](void* c) { return c != nullptr; });
    const auto champsTexTuOk = std::all_of(apiCarte.champsTexturesTu.begin(),
                                           apiCarte.champsTexturesTu.end(),
                                           [](void* c) { return c != nullptr; });
    return apiCarte.camera.champBus && apiCarte.chargement.champBus && apiCarte.cellules.champBus
        && apiCarte.curseur.champBus && apiCarte.interaction.champBus
        && apiCarte.masqueMonde.champBus && apiCarte.frustum.champBus && apiCarte.champBusPrevisuCombat
        && apiCarte.champServicePlacement && apiCarte.champBusPlacement
        && apiCarte.champBusTourCombat && apiCarte.champBusRepriseCombat
        && apiCarte.champCibleDelegue && apiCarte.champRenduSelection && rendusZonesOk
        && apiCarte.champBusDragAndDrop && apiCarte.champCellulesMenuContextuel
        && apiCarte.champElementCarteUiFhw && apiCarte.champCameraTransitionEpa
        && apiCarte.champObjetTransitionEpa && apiCarte.champBusTitreEyb
        && apiCarte.champTuRenduUe && apiCarte.champTtRenduUe
        && apiCarte.champMapIdTu && apiCarte.champMapIdTt
        && apiCarte.classeTu && apiCarte.champDictVentTu && apiCarte.champDictVaguesTu
        && apiCarte.champTexBruitTu && apiCarte.champPostProcessTu
        && apiCarte.classeDictTexTu && apiCarte.champDictTexCompte && apiCarte.ctorDictTexTu && apiCarte.methodeAppliqueGlobalesUe
        && apiCarte.champStagingUe && apiCarte.classeStagingEoz && apiCarte.champStagingManagerEoz
        && apiCarte.champFreqManagerStaging && apiCarte.champSyncOffsetFreq && apiCarte.champIdSyncTimeShader
        && BindMethod(classeShaderUnity, "SetGlobalFloatImpl", 2, apiCarte.shaderSetGlobalFloat)
        && apiCarte.champTexturesTt && apiCarte.champListeTexItems && apiCarte.champListeTexTaille && champsTexTuOk
        && apiCarte.typeUrpCameraData && apiCarte.urp.Complete()
        && apiCarte.champBusIconesEwm && apiCarte.champObjetIconesEwm
        && apiCarte.champPoolIconesEwm && apiCarte.champObjetPoolEwk
        && apiCarte.champParentTextesExu
        && apiCarte.typeAnimator2D && apiCarte.champAnimDefinition
        && apiCarte.champAnimSkin && apiCarte.champAnimSkinsListe
        && apiCarte.champListeSkinsItems && apiCarte.champListeSkinsTaille
        && champsFrustumOk && apiCarte.champFrustumFleche && apiCarte.champColliderFrustum
        && apiCarte.classeServiceCameraEow && apiCarte.champCameraEow
        && apiCarte.champParentTuilesStatique && apiCarte.classeCameraDragTj && apiCarte.champDragCameraStatique
        && BindMethod(vueApi.cameraClass, "CopyFrom", 1, apiCarte.copieCamera)
        && BindMethod(vueApi.cameraClass, "set_eventMask", 1, apiCarte.masqueEvenements)
        && BindMethod(vueApi.cameraClass, "get_orthographicSize", 0, apiCarte.litTailleOrtho)
        && BindMethod(vueApi.cameraClass, "set_orthographicSize", 1, apiCarte.ecritTailleOrtho)
        && BindMethod(vueApi.cameraClass, "ScreenToWorldPoint", 1, apiCarte.ecranVersMonde)
        && BindMethod(transform, "InverseTransformPoint", 1, apiCarte.mondeVersLocal)
        && BindMethod(comportement, "get_isActiveAndEnabled", 0, apiCarte.comportementActif)
        && BindMethod(apiAmorcage.classeObjet, "get_activeInHierarchy", 0, apiCarte.objetActifHierarchie)
        && BindMethod(classeFrustumShape, "OnMouseEnter", 0, apiCarte.frustumOnMouseEnter)
        && BindMethod(classeFrustumShape, "OnMouseOver", 0, apiCarte.frustumOnMouseOver)
        && BindMethod(classeFrustumShape, "OnMouseExit", 0, apiCarte.frustumOnMouseExit)
        && BindMethod(classeFrustumShape, "OnMouseDown", 0, apiCarte.frustumOnMouseDown)
        && BindMethod(classeFrustumShape, "OnMouseUpAsButton", 0, apiCarte.frustumOnMouseUpAsButton);
}


int SessionDuServiceCarte(const ServiceCarte& service, void* proprietaire) {
    if (!proprietaire || api.objectGetClass(proprietaire) != service.classe) {
        return SESSION_INDETERMINEE;
    }
    void* bus = nullptr;
    api.fieldGetValue(proprietaire, service.champBus, &bus);
    if (!bus) return SESSION_INDETERMINEE;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        const auto* session = sessionsPubliees[s].load(std::memory_order_acquire);
        if (session && bus == session->bus) return s;
    }
    return 0;
}


bool LieApiMonde(HMODULE jeu) {
    void* scene = FindClass("UnityEngine.SceneManagement", "Scene");
    void* sceneManager = FindClass("UnityEngine.SceneManagement", "SceneManager");
    void* composant = FindClass("UnityEngine", "Component");
    void* objetUnity = FindClass("UnityEngine", "Object");
    void* physique = FindClass("UnityEngine", "Physics");
    void* capture = FindClass("UnityEngine.UIElements", "PointerCaptureHelper");
    void* panneau = FindClass("UnityEngine.UIElements", "Panel");
    apiMonde.classeVisuel = FindClass("UnityEngine.UIElements", "VisualElement");
    apiMonde.classeRendu = FindClass("", symbols::World_MapRendererClass);
    apiMonde.champRendu = api.classGetFieldFromName(apiCarte.chargement.classe, symbols::World_MapLoaderRenderField);
    apiMonde.champPointeurNatif = objetUnity ? api.classGetFieldFromName(objetUnity, "m_CachedPtr") : nullptr;
    apiMonde.classeRenderer = FindClass("UnityEngine", "Renderer");
    const void* methodeRacines = scene ? vueApi.method(scene, "GetRootGameObjects", 1) : nullptr;
    apiMonde.classeListeObjets = methodeRacines ? vueApi.classFromType(vueApi.parameter(methodeRacines, 0)) : nullptr;
    apiMonde.constructeurListeObjets = apiMonde.classeListeObjets ? vueApi.method(apiMonde.classeListeObjets, ".ctor", 0) : nullptr;
    apiMonde.clearRootList = apiMonde.classeListeObjets ? vueApi.method(apiMonde.classeListeObjets, "Clear", 0) : nullptr;
    apiMonde.champItemsListe = apiMonde.classeListeObjets ? api.classGetFieldFromName(apiMonde.classeListeObjets, "_items") : nullptr;
    apiMonde.champTailleListe = apiMonde.classeListeObjets ? api.classGetFieldFromName(apiMonde.classeListeObjets, "_size") : nullptr;
    // GetComponents(Type, List<Component>) exposes the closed list type compiled by Unity.
    const void* methodeComposants = vueApi.method(apiAmorcage.classeObjet, "GetComponents", 2);
    if (methodeComposants) {
        void* classe = vueApi.classFromType(vueApi.parameter(methodeComposants, 1));
        apiMonde.classeListeComposants = classe;
        if (classe) {
            apiMonde.constructeurListeComposants = vueApi.method(classe, ".ctor", 0);
            apiMonde.videListeComposants = vueApi.method(classe, "Clear", 0);
            apiMonde.champItemsListeComposants = api.classGetFieldFromName(classe, "_items");
            apiMonde.champTailleListeComposants = api.classGetFieldFromName(classe, "_size");
            if (apiMonde.constructeurListeComposants && apiMonde.videListeComposants
                && apiMonde.champItemsListeComposants && apiMonde.champTailleListeComposants) {
                BindMethod(apiAmorcage.classeObjet, "GetComponentsInternal", 6, apiMonde.objetsRendusDansListe);
            }
        }
    }
    if (void* resources = FindClass("UnityEngine", "Resources")) {
        BindMethod(resources, "UnloadUnusedAssets", 0, apiMonde.dechargeAssetsInutilises);
    }
    Resolve(jeu, "il2cpp_gc_collect", apiMonde.collecteGc);
    return apiMonde.classeRendu && apiMonde.champRendu && apiMonde.champPointeurNatif
        && apiMonde.classeRenderer && apiMonde.classeVisuel
        && apiMonde.classeListeObjets && apiMonde.constructeurListeObjets
        && apiMonde.champItemsListe && apiMonde.champTailleListe
        && Resolve(jeu, "il2cpp_resolve_icall", apiMonde.resolveIcall)
        && Resolve(jeu, "il2cpp_string_length", apiMonde.longueurChaine)
        && Resolve(jeu, "il2cpp_array_length", apiMonde.tailleTableau)
        && Resolve(jeu, "il2cpp_array_object_header_size", apiMonde.enteteTableau)
        && BindMethod(scene, "IsValid", 0, apiMonde.sceneValide)
        && BindMethod(scene, "get_isLoaded", 0, apiMonde.sceneChargee)
        && BindMethod(sceneManager, "GetActiveScene", 0, apiMonde.sceneActive)
        && BindMethod(sceneManager, "UnloadSceneAsync", 2, apiMonde.dechargeScene)
        && BindMethod(sceneManager, "MoveGameObjectToScene", 2, apiMonde.deplaceObjet)
        && BindMethod(apiAmorcage.classeObjet, "get_scene", 0, apiMonde.sceneObjet)
        && BindMethod(apiAmorcage.classeObjet, "get_layer", 0, apiMonde.coucheObjet)
        && BindMethod(apiAmorcage.classeObjet, "set_layer", 1, apiMonde.affecteCoucheObjet)
        && BindMethod(methodeRacines, apiMonde.racinesScene)
        && BindMethod(vueApi.cameraClass, "get_scene", 0, apiMonde.sceneCamera)
        && BindMethod(vueApi.cameraClass, "set_scene", 1, apiMonde.affecteSceneCamera)
        && BindMethod(vueApi.cameraClass, "get_cullingMask", 0, apiMonde.masqueCamera)
        && BindMethod(vueApi.cameraClass, "set_cullingMask", 1, apiMonde.affecteMasqueCamera)
        && BindMethod(vueApi.cameraClass, "get_allCamerasCount", 0, apiMonde.nombreCameras)
        && BindMethod(vueApi.cameraClass, "get_allCameras", 0, apiMonde.toutesCameras)
        && BindMethod(apiAmorcage.classeObjet, "GetComponentInChildren", 2, apiMonde.premierComposantEnfant)
        && BindMethod(apiAmorcage.classeObjet, "GetComponentsInChildren", 2, apiMonde.objetsRendus)
        && BindMethod(composant, "get_gameObject", 0, apiMonde.objetComposant)
        && BindMethod(physique, "get_defaultPhysicsScene", 0, apiMonde.physiqueParDefaut)
        && BindMethod(capture, "GetCapturingElement", 2, apiMonde.capturePointeur)
        && BindMethod(apiSession.classeDocument, "get_rootVisualElement", 0, apiMonde.racineDocument)
        && BindMethod(panneau, "get_visualTree", 0, apiMonde.racinePanneau)
        && BindMethod(panneau, "Pick", 2, apiMonde.choisitElement)
        && BindMethod(apiMonde.classeVisuel, "get_parent", 0, apiMonde.parentVisuel)
        && BindMethod(apiMonde.classeVisuel, "get_worldBound", 0, apiMonde.limitesElement)
        && BindMethod(apiMonde.classeVisuel, "get_pickingMode", 0, apiMonde.modeSelection);
}


bool LieApiEtatOptions(HMODULE jeu) {
    auto& etat = apiEtatOptions;
    etat.cache = FindClass("Core.Services.Player.OptionsService", "CachedDataService");
    void* typeOption = FindClass("Core.Engine.OptionJSON", "OptionJson`1");
    if (!etat.cache || !typeOption) return false;
    etat.bus = api.classGetFieldFromName(etat.cache, "m_bus");
    etat.conteneurs = {api.classGetFieldFromName(etat.cache, "<dofusOptionsContainer>k__BackingField"),
                       api.classGetFieldFromName(etat.cache, "<uiPresetOptionsContainer>k__BackingField")};
    etat.champsTemoins = {api.classGetFieldFromName(etat.cache, "<computerOptionsLoaded>k__BackingField"),
                          api.classGetFieldFromName(etat.cache, "<accountOptionsLoaded>k__BackingField"),
                          api.classGetFieldFromName(etat.cache, "<characterOptionsLoaded>k__BackingField")};
    const bool ok = etat.bus && etat.conteneurs[0] && etat.conteneurs[1]
        && etat.champsTemoins[0] && etat.champsTemoins[1] && etat.champsTemoins[2]
        && api.classGetFieldFromName(typeOption, "<dataStoreBinding>k__BackingField")
        && Resolve(jeu, "il2cpp_field_get_offset", etat.offsetChamp)
        && Resolve(jeu, "il2cpp_class_get_fields", etat.champSuivant)
        && Resolve(jeu, "il2cpp_field_get_type", etat.typeChamp)
        && Resolve(jeu, "il2cpp_field_get_flags", etat.drapeauxChamp);
    if (!ok) return false;
    etat.methodeSaveAll = vueApi.method(etat.cache, "SaveAllOptionsManager", 1);

    // Only computer-wide preferences propagate between views. Login, connection,
    // window geometry and internal state remain local.
    etat.optionsPartagees.clear();
    etat.classeSliderValue = FindClass("Core.UILogic.Config", "SliderValue");
    etat.champSliderMute = etat.classeSliderValue
        ? api.classGetFieldFromName(etat.classeSliderValue, "isMute") : nullptr;
    etat.champSliderValue = etat.classeSliderValue
        ? api.classGetFieldFromName(etat.classeSliderValue, "value") : nullptr;
    etat.offsetSliderMute = etat.champSliderMute ? etat.offsetChamp(etat.champSliderMute) : 0;
    etat.offsetSliderValue = etat.champSliderValue ? etat.offsetChamp(etat.champSliderValue) : 0;
    const bool sliderPret = etat.classeSliderValue && etat.champSliderMute && etat.champSliderValue
        && etat.offsetSliderMute >= 16 && etat.offsetSliderValue >= 16;

    void* classeConteneur = vueApi.classFromType(etat.typeChamp(etat.conteneurs[0]));
    if (classeConteneur) {
        struct DescOptionPartagee {
            const char* nom;
            TypeOptionPartagee type;
            bool estFps;
            bool estAudio;
        };
        constexpr DescOptionPartagee OPTIONS_MACHINE_SYNC[] = {
            // Graphics and performance
            {"fps", TypeOptionPartagee::Entier, true, false},
            {"vsync", TypeOptionPartagee::Booleen, false, false},
            {"antiAliasingMode", TypeOptionPartagee::Entier, false, false},
            {"msaaQuality", TypeOptionPartagee::Entier, false, false},
            {"smaaQuality", TypeOptionPartagee::Entier, false, false},
            {"dofusQuality", TypeOptionPartagee::Entier, false, false},
            {"currentTexturePack", TypeOptionPartagee::Entier, false, false},
            {"renderingScale", TypeOptionPartagee::Slider, false, false},
            {"allowMapEffects", TypeOptionPartagee::Booleen, false, false},
            {"allowAnimShake", TypeOptionPartagee::Booleen, false, false},
            {"displayAuras", TypeOptionPartagee::Booleen, false, false},
            {"alwaysShowAuraOnFront", TypeOptionPartagee::Booleen, false, false},
            {"maxEffectCount", TypeOptionPartagee::Entier, false, false},
            // Global audio
            {"volumeGlobal", TypeOptionPartagee::Slider, false, true},
            {"volumeMenu", TypeOptionPartagee::Slider, false, true},
            {"volumeAmbiance", TypeOptionPartagee::Slider, false, true},
            {"volumeBarks", TypeOptionPartagee::Slider, false, true},
            {"volumeSfx", TypeOptionPartagee::Slider, false, true},
            {"volumeMusic", TypeOptionPartagee::Slider, false, true},
            {"playSoundAtTurnStart", TypeOptionPartagee::Booleen, false, false},
            {"playSoundOnPrivateMessage", TypeOptionPartagee::Booleen, false, false},
            {"playSoundOnTeamMessage", TypeOptionPartagee::Booleen, false, false},
            {"playSoundOnGuildMessage", TypeOptionPartagee::Booleen, false, false},
            {"playSoundOnAllianceMessage", TypeOptionPartagee::Booleen, false, false},
            {"playSoundOnPartyMessage", TypeOptionPartagee::Booleen, false, false},
            // Interface and interaction
            {"windowTransparency", TypeOptionPartagee::Booleen, false, false},
            {"lockUI", TypeOptionPartagee::Booleen, false, false},
            {"mapArrowColor", TypeOptionPartagee::Entier, false, false},
            {"currentTheme", TypeOptionPartagee::Entier, false, false},
            {"globalFontSize", TypeOptionPartagee::Entier, false, false},
            {"uiScale", TypeOptionPartagee::Entier, false, false},
            {"useDefaultScale", TypeOptionPartagee::Booleen, false, false},
            {"swipeToSwitchMap", TypeOptionPartagee::Booleen, false, false},
            {"swipeHorizontalSwitch", TypeOptionPartagee::Booleen, false, false},
            {"swipeVerticalSwitch", TypeOptionPartagee::Booleen, false, false},
            {"swipeSensitivity", TypeOptionPartagee::Slider, false, false},
            {"displayTime", TypeOptionPartagee::Booleen, false, false},
            {"displayShortcut", TypeOptionPartagee::Booleen, false, false},
            {"displayInfoPrefix", TypeOptionPartagee::Booleen, false, false},
            {"chatShowDamageElementIcon", TypeOptionPartagee::Booleen, false, false},
            {"showEveryMonsters", TypeOptionPartagee::Booleen, false, false},
            {"displayBreedPictoForWindow", TypeOptionPartagee::Booleen, false, false},
        };
        for (const auto& desc : OPTIONS_MACHINE_SYNC) {
            if (desc.type == TypeOptionPartagee::Slider && !sliderPret) continue;
            void* champCont = api.classGetFieldFromName(classeConteneur, desc.nom);
            if (!champCont) continue;
            void* clsOpt = vueApi.classFromType(etat.typeChamp(champCont));
            while (clsOpt && std::strcmp(api.classGetName(clsOpt), "OptionJson`1") != 0) {
                clsOpt = api.classGetParent(clsOpt);
            }
            if (!clsOpt) continue;
            void* chVal = api.classGetFieldFromName(clsOpt, "m_value");
            void* chNot = api.classGetFieldFromName(clsOpt, "notifyChange");
            const void* mSet = vueApi.method(clsOpt, "set_property", 1);
            if (chVal && chNot && mSet) {
                etat.optionsPartagees.push_back(
                    {champCont, chVal, chNot, mSet, desc.type, desc.estFps, desc.estAudio});
            }
        }
    }
    return true;
}


bool LieApiFabriqueEntites(HMODULE jeu) {
    auto& fabrique = apiFabriqueEntites;
    fabrique.classeEntites = FindClass("", symbols::Entities_FactoryClass);
    fabrique.classeSolvers = FindClass("", symbols::Entities_SolversClass);
    fabrique.classeOptions = FindClass("", symbols::Entities_OptionsClass);
    fabrique.classeWs = FindClass("", symbols::Entities_WsClass);
    fabrique.classeYh = FindClass("", symbols::Entities_YhClass);
    fabrique.classeTn = FindClass("", symbols::Entities_TnClass);
    fabrique.classeApparences = FindClass("", symbols::Entities_LookServiceClass);
    fabrique.classeGwn = FindClass("", symbols::Entities_ConverterDictClass);
    fabrique.classeGwm = FindClass("", symbols::Entities_ConverterRegClass);
    fabrique.classeEvs = FindClass("", symbols::Entities_RegistryEvsClass);
    fabrique.classeObjet = FindClass("System", "Object");
    void* gestionnaire = FindClass("", symbols::Entities_ManagerClass);
    void* population = FindClass("", symbols::Entities_PopulationClass);
    void* rendu = FindClass("", symbols::Entities_RenderServiceClass);
    void* anime = FindClass("CoreAnimated", "Animated");
    void* joueur = FindClass("", symbols::Entities_PlayerClass);
    void* infoEntite = FindClass("Core.Services.Entities.EntityInformationServices", "EntityInfo");
    void* apparence = FindClass("Core.Rendering.Look", "EntityLook");
    if (!fabrique.classeEntites || !fabrique.classeSolvers || !fabrique.classeObjet || !fabrique.classeOptions
        || !fabrique.classeWs || !fabrique.classeYh || !fabrique.classeTn || !fabrique.classeApparences
        || !fabrique.classeGwn || !fabrique.classeGwm || !fabrique.classeEvs
        || !gestionnaire || !population || !rendu || !anime || !joueur) return false;
    fabrique.champBusInit = api.classGetFieldFromName(gestionnaire, symbols::Entities_ManagerBusField);
    fabrique.champServicePopulation = api.classGetFieldFromName(population, symbols::Entities_PopulationServiceField);
    fabrique.champBusPopulation = api.classGetFieldFromName(rendu, symbols::Entities_RenderServiceBusField);
    fabrique.champObjetEntite = api.classGetFieldFromName(anime, symbols::Entities_AnimatedObjectField);
    fabrique.champJoueurApparences = api.classGetFieldFromName(fabrique.classeApparences, symbols::Entities_LookPlayerField);
    fabrique.champRegistreEvs = api.classGetFieldFromName(fabrique.classeEvs, symbols::Entities_RegistryEvsField);
    fabrique.champRegistreCompositeur = api.classGetFieldFromName(apiSession.classeCompositeur, symbols::Compositor_RegistryField);
    fabrique.classeExceptionNulle = FindClass("System", "NullReferenceException");
    fabrique.methodePopulation = vueApi.method(population, symbols::Entities_PopulationMethod, 1);
    fabrique.methodeIdJoueur = vueApi.method(joueur, symbols::Entities_PlayerIdMethod, 0);
    fabrique.methodeApparenceJoueur = vueApi.method(joueur, symbols::Entities_PlayerLookMethod, 0);
    for (size_t k = 0; k < symbols::Entities_PopulationDepFields.size(); ++k) {
        fabrique.dependancesPopulation[k] = api.classGetFieldFromName(rendu, symbols::Entities_PopulationDepFields[k]);
    }
    size_t i = 0;
    for (const char* nom : symbols::Entities_FactoryRefFields) fabrique.references[i++] = api.classGetFieldFromName(fabrique.classeEntites, nom);
    for (const char* nom : symbols::Entities_SolversRefFields) fabrique.references[i++] = api.classGetFieldFromName(fabrique.classeSolvers, nom);
    for (const char* nom : symbols::Entities_OptionsRefFields) fabrique.references[i++] = api.classGetFieldFromName(fabrique.classeOptions, nom);
    fabrique.references[i++] = api.classGetFieldFromName(fabrique.classeWs, symbols::Entities_WsField);
    for (const char* nom : symbols::Entities_YhRefFields) fabrique.references[i++] = api.classGetFieldFromName(fabrique.classeYh, nom);
    for (const char* nom : symbols::Entities_TnRefFields) fabrique.references[i++] = api.classGetFieldFromName(fabrique.classeTn, nom);
    fabrique.references[i++] = api.classGetFieldFromName(fabrique.classeApparences, symbols::Entities_LookStaticField);
    fabrique.convertisseurs = {api.classGetFieldFromName(fabrique.classeGwn, symbols::Entities_ConverterDictField),
                               api.classGetFieldFromName(fabrique.classeGwm, symbols::Entities_ConverterRegField)};
    fabrique.bornes = {api.classGetFieldFromName(fabrique.classeEntites, symbols::Entities_FactoryBoundsFields[0]),
                       api.classGetFieldFromName(fabrique.classeEntites, symbols::Entities_FactoryBoundsFields[1])};
    const auto champExiste = [](void* champ) { return champ != nullptr; };
    return fabrique.champBusInit && fabrique.champServicePopulation && fabrique.champBusPopulation && fabrique.champObjetEntite
        && fabrique.champJoueurApparences && fabrique.champRegistreEvs && fabrique.champRegistreCompositeur
        && fabrique.classeExceptionNulle && fabrique.methodeIdJoueur && fabrique.methodeApparenceJoueur
        && BindMethod(fabrique.methodePopulation, fabrique.populationOriginale)
        && BindMethod(fabrique.classeApparences, symbols::Entities_LookCacheMethod, 1, fabrique.apparenceCache)
        && BindMethod(apparence, symbols::Entities_LookCopyMethod, 0, fabrique.copieApparence)
        && BindMethod(infoEntite, symbols::Entities_InfoIdMethod, 0, fabrique.idEntite)
        && Resolve(jeu, "il2cpp_object_get_virtual_method", fabrique.methodeVirtuelle)
        && Resolve(jeu, "il2cpp_object_unbox", fabrique.deballe)
        && std::all_of(fabrique.references.begin(), fabrique.references.end(), champExiste)
        && std::all_of(fabrique.convertisseurs.begin(), fabrique.convertisseurs.end(), champExiste)
        && std::all_of(fabrique.bornes.begin(), fabrique.bornes.end(), champExiste)
        && std::all_of(fabrique.dependancesPopulation.begin(), fabrique.dependancesPopulation.end(), champExiste)
        && BindMethod(fabrique.classeEntites, symbols::Entities_FactoryInitMethod, 3, fabrique.initialiseEntites)
        && BindMethod(fabrique.classeSolvers, symbols::Entities_SolversInitMethod, 2, fabrique.initialiseSolveurs)
        && Resolve(jeu, "il2cpp_field_static_set_value", fabrique.ecritStatique);
}


bool LieReprisePopulation() {
    auto& fabrique = apiFabriqueEntites;
    void* population = FindClass("", symbols::Entities_PopulationClass);
    void* contexte = FindClass("", symbols::Entities_PopulationContextClass);
    void* infos = FindClass("", symbols::Entities_PopulationInfosClass);
    void* acteurs = FindClass("", symbols::Entities_PopulationActorsClass);
    void* apparences = FindClass("", symbols::Entities_LookServiceClass);
    if (!population || !contexte || !infos || !acteurs || !apparences) return false;
    fabrique.champContextePopulation = api.classGetFieldFromName(population, symbols::Entities_PopulationContextField);
    fabrique.methodeRegistreInfos = vueApi.method(contexte, symbols::Entities_PopulationInfosMethod, 0);
    fabrique.methodeRegistreActeurs = vueApi.method(contexte, symbols::Entities_PopulationActorsMethod, 0);
    fabrique.methodeInfoParId = vueApi.method(infos, symbols::Entities_PopulationInfoByIdMethod, 1);
    fabrique.methodeActeurParId = vueApi.method(acteurs, symbols::Entities_PopulationActorByIdMethod, 1);
    fabrique.methodeApparence = vueApi.method(apparences, symbols::Entities_LookResolveMethod, 1);
    return fabrique.champContextePopulation && fabrique.methodeRegistreInfos && fabrique.methodeRegistreActeurs
        && fabrique.methodeInfoParId && fabrique.methodeActeurParId && fabrique.methodeApparence;
}


int SessionProprietaireSecondaire(void* service, void* champBus) {
    if (!service || !champBus || !optionsSecondaires || GetCurrentThreadId() != mainThread) return 0;
    void* bus = nullptr;
    api.fieldGetValue(service, champBus, &bus);
    if (!bus) return 0;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (bus == InterlockedCompareExchangePointer(&optionsSecondaires[s - 1].bus, nullptr, nullptr)) {
            return s;
        }
    }
    return 0;
}


int SessionDeScene(SceneUnity scene) {
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (mondes[s].cree && rendusSessions[s].scene == scene) return s;
    }
    return 0;
}


#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
