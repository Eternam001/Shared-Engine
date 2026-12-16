#include "audio/audio_bindings.h"
#include "input/input_state.h"
#include "presentation/view_state.h"
#include "sessions/options_state.h"
#include "sessions/session_state.h"
#include "sessions/ui_state.h"
#include "sessions/view_bindings.h"
#include "world/map_state.h"
#include "world/world_state.h"
#include "test_check.h"
#include <limits>
#include <string_view>

namespace shared_engine {

void CheckMetadata();
void CheckAnimatorQueue();
void CheckAnimatorWorker();
void CheckDeferredRelease();
void CheckPresenter();
void CheckWarpFrame(bool resizeBeforeDraw);
void EmitHeapSamples();
void CheckSpriteCache();
void CheckFrameDelivery();
void CheckWindowCreation();
void CheckResizeRecovery();
void CheckWindowEvents();
void CheckDisplayChanges();
void CheckDpiInput();
void CheckResizeBurst();
void CheckWorldViewport();
void CheckStaticCollections();
void CheckFactoryLifetime();
void CheckPanelEviction();
void CheckSkinDeferral();

namespace {

constexpr int last = MAX_SESSIONS - 1;
std::array<OptionsSecondaires, MAX_SECONDAIRES> options{};

void CheckPublication() {
    apiInterfacePrete = true;
    apiSession.reglagesDocument = [](void* doc, const void*) { return *static_cast<void**>(doc); };
    int owner{}, panelA{}, panelB{};
    void* a = &panelA;
    void* b = &panelB;
    SessionSecondaire session{};
    session.compositeur = &owner;
    session.documentA = &a;
    session.documentB = &b;
    amorcages[last].compositeur = &owner;
    amorcages[last].etat = EtatAmorcage::Termine;
    CHECK(SessionDuCompositeur(&owner) == SESSION_INDETERMINEE);
    CHECK(!VueDeSessionSecondaire(last, &owner, a, b));

    sessionsPubliees[last].store(&session);
    CHECK(SessionDuCompositeur(&owner) == last);
    CHECK(VueDeSessionSecondaire(last, &owner, a, b));
    CHECK(!VueDeSessionSecondaire(last, &owner, b, a));
    CHECK(!VueDeSessionSecondaire(last, &session, a, b));
    sessionsPubliees[last].store(nullptr);
    CHECK(!VueDeSessionSecondaire(last, &owner, a, b));
    CHECK(SessionDuCompositeur(&owner) == SESSION_INDETERMINEE);
}

void CheckPanelFocus() {
    struct Settings { void* panel; void* texture; };
    static int host{}, panel{}, texture{}, calls{};
    Settings primary{&host, nullptr}, secondary{&panel, &texture};
    auto& view = vues[1];
    view.window = reinterpret_cast<HWND>(&view);
    view.panneauHandle = &secondary;
    view.panneauPrincipalHandle = &primary;
    view.textureHandle = &texture;
    vueApi.panelClass = &view;
    api.objectGetClass = [](void*) { return vueApi.panelClass; };
    vueApi.panelTexture = [](void* s, const void*) { return static_cast<Settings*>(s)->texture; };
    pointeurApi.panneau = [](void* s, const void*) { return static_cast<Settings*>(s)->panel; };
    pointeurApiPret = true;
    auto blur = +[](void* p, const void* method) {
        CHECK(p == &panel && method == &texture);
        ++calls;
    };
    CHECK(SessionDuPanneau(&panel) == 1);
    sessionVisuelle = 0;
    AppelFlouPanneau(&panel, reinterpret_cast<const void*>(blur), &texture);
    CHECK(calls == 0);
    sessionVisuelle = 1;
    AppelFlouPanneau(&panel, reinterpret_cast<const void*>(blur), &texture);
    CHECK(calls == 1);
    secondary.texture = &host;
    CHECK(!PanneauSecondaireCourant(1));
    secondary.texture = &texture;
    secondary.panel = &host;
    CHECK(!PanneauSecondaireCourant(1));
}

void CheckViewCleanup() {
    static int texture{}, previous{}, pointer{}, waited{};
    static bool textureDestroyed{}, previousDestroyed{};
    static std::array<int, 3> released{};
    auto& view = vues[1];
    view.textureHandle = &texture;
    view.renderTarget.owned = true;
    view.textureRemplaceeHandle = &previous;
    view.donneesPointeurHandle = &pointer;
    view.hasFrame = true;
    view.readbackDebut = MAX_READBACKS - 1;
    view.readbackCompte = 2;
    view.readbacks.back() = {&texture, 41};
    view.readbacks.front() = {&texture, 42};
    vueApi.attendLecture = [](Readback* request, const void*) {
        CHECK(request->pointer == &texture && request->version == 41 + waited);
        ++waited;
    };
    vueApi.detruitObjet = [](void* object, const void*) {
        CHECK(waited == 2 && (object == &texture || object == &previous));
        auto& destroyed = object == &texture ? textureDestroyed : previousDestroyed;
        CHECK(!destroyed);
        destroyed = true;
    };
    vueApi.release = [](void* handle) {
        CHECK(waited == 2);
        if (handle == &texture) { CHECK(textureDestroyed); ++released[0]; }
        else if (handle == &previous) { CHECK(previousDestroyed); ++released[1]; }
        else { CHECK(handle == &pointer); ++released[2]; }
    };
    ArreteVueSurException(1);
    CHECK(!view.hasFrame && !view.readbackCompte && !view.textureHandle && !view.donneesPointeurHandle);
    LibereVue(1);
    CHECK((released == decltype(released){1, 1, 1}));
    CHECK(waited == 2 && textureDestroyed && previousDestroyed);
}

void CheckOptions() {
    static int writes{};
    std::array<std::uint8_t, 3> flags{1, 0, 0};
    apiEtatOptionsPrete = apiInterfacePrete = true;
    apiEtatOptions.champsTemoins = {&flags[0], &flags[1], &flags[2]};
    pointeurApi.litStatique = [](void* field, void* out) {
        *static_cast<std::uint8_t*>(out) = *static_cast<std::uint8_t*>(field);
    };
    apiInterface.ecritStatique = [](void* field, void* value) {
        ++writes;
        *static_cast<std::uint8_t*>(field) = *static_cast<std::uint8_t*>(value);
    };
    options[0].chargees[1] = 7;
    options[last - 1].chargees[2] = 1;
    SynchroniseTemoinsOptions(0);
    flags[2] = 1;
    const auto host = flags;
    SynchroniseTemoinsOptions(1);
    CHECK((flags == decltype(flags){0, 1, 0}));
    CHECK(writes == 3);
    SynchroniseTemoinsOptions(1);
    SynchroniseTemoinsOptions(MAX_SESSIONS);
    CHECK(writes == 3);
    SynchroniseTemoinsOptions(last);
    CHECK((flags == decltype(flags){0, 0, 1}));
    SynchroniseTemoinsOptions(0);
    CHECK(flags == host && writes == 6);

    // Closing or reusing a secondary slot must clear its loaded-option flags and restore host flags
    // so a later session reusing the slot does not fire SubscribeToChangesAfterLoad early.
    options[last - 1].chargees[0] = 1;
    options[last - 1].chargees[1] = 1;
    options[last - 1].chargees[2] = 1;
    SynchroniseTemoinsOptions(last);
    CHECK((flags == decltype(flags){1, 1, 1}) && temoinsOptionsActifs == last);
    ReinitialiseOptionsSession(last);
    CHECK(options[last - 1].chargees[0] == 0 && options[last - 1].chargees[1] == 0 && options[last - 1].chargees[2] == 0);
    CHECK(temoinsOptionsActifs == 0 && flags == host);
}

void CheckMapState() {
    static int host{}, child{}, released{};
    static void* parent = &host;
    static std::uint8_t drag = 1;
    static std::array<void*, MAX_SESSIONS> refs{};
    static int allocations{};
    apiCartePrete = apiCompositionVuePrete = apiFabriqueEntitesPrete = true;
    pointeurApi.initialiseClasse = [](void*) {};
    apiCompositionVue.alloueTableau = [](void*, size_t count) -> void* {
        CHECK(count == refs.size());
        return ++allocations == 1 ? nullptr : refs.data();
    };
    vueApi.keep = [](void* array, bool) { return array; };
    apiCarte.champParentTuilesStatique = &parent;
    apiCarte.champDragCameraStatique = &drag;
    apiMonde.enteteTableau = [] { return 0u; };
    apiCompositionVue.ecritElement = [](void*, void** slot, void* val) { *slot = val; };
    pointeurApi.litStatique = [](void* field, void* out) {
        if (field == &parent) *static_cast<void**>(out) = parent;
        else { CHECK(field == &drag); *static_cast<std::uint8_t*>(out) = drag; }
    };
    apiInterface.ecritStatique = [](void* field, void* value) {
        if (field == &parent) parent = value;
        else { CHECK(field == &drag); drag = *static_cast<std::uint8_t*>(value); }
    };
    vueApi.release = [](void* h) { CHECK(h == parentsTuilesSessions); ++released; };
    CHECK(!PrepareEtatCarteStatique(last) && !parentsTuilesSessions);
    CHECK(PrepareEtatCarteStatique(last));
    CHECK(PrepareEtatCarteStatique(1) && allocations == 2);
    ChangeEtatCarteStatique(last);
    CHECK(!parent && !drag && refs[0] == &host);
    parent = &child;
    ChangeEtatCarteStatique(0);
    CHECK(parent == &host && drag);
    ChangeEtatCarteStatique(last);
    CHECK(parent == &child && !drag);
    LibereEtatCarteStatique();
    LibereEtatCarteStatique();
    CHECK(parent == &host && drag && !parentsTuilesSessions && released == 1);
}

void CheckOwnership() {
    int bus{}, entityField{}, busField{};
    void* service = &bus;
    SceneUnity scene = 12;
    void* entity = &scene;
    options[last - 1].bus = &bus;
    apiFabriqueEntitesPrete = true;
    apiFabriqueEntites.champObjetEntite = &entityField;
    apiFabriqueEntites.champBusPopulation = &busField;
    api.fieldGetValue = [](void* object, void*, void* out) { *static_cast<void**>(out) = *static_cast<void**>(object); };
    apiMonde.sceneObjet = [](void* obj, const void*) { return *static_cast<SceneUnity*>(obj); };
    mondes[last].cree = mondes[1].cree = true;
    rendusSessions[last].scene = scene;
    rendusSessions[1].scene = 23;
    CHECK(GardeEntiteDeLaSession(&entity, &service) == &entity);
    scene = 23;
    CHECK(!GardeEntiteDeLaSession(&entity, &service));
    scene = 12;
    mondes[last].cree = false;
    CHECK(!GardeEntiteDeLaSession(&entity, &service));
    service = nullptr;
    CHECK(GardeEntiteDeLaSession(&entity, &service) == &entity);
}

void CheckCamera() {
    static int writes{}, released{}, mask{};
    static bool accept{};
    static SceneUnity current = 4;
    api.objectGetClass = [](void*) { return vueApi.cameraClass; };
    vueApi.cameraClass = &mask;
    vueApi.release = [](void* h) { CHECK(h == &current); ++released; };
    apiMonde.sceneValide = [](SceneUnity* s, const void*) { return *s > 0; };
    apiMonde.sceneChargee = [](SceneUnity* s, const void*) { return *s == 8; };
    apiMonde.sceneCamera = [](void*, const void*) { return current; };
    apiMonde.affecteSceneCamera = [](void*, SceneUnity s, const void*) { ++writes; if (accept) current = s; };
    apiMonde.affecteMasqueCamera = [](void*, int value, const void*) { mask = value; };
    RenduSession view{};
    view.camera = &current;
    view.sceneCameraInitiale = current;
    view.masqueInitialConnu = true;
    view.masqueCameraInitial = 42;
    view.scene = 7;
    CHECK(!MaintientSceneCamera(view, view.camera) && !writes);
    view.scene = 8;
    CHECK(!MaintientSceneCamera(view, view.camera) && !view.sceneAffectee);
    accept = true;
    CHECK(MaintientSceneCamera(view, view.camera) && current == 8);
    CHECK(MaintientSceneCamera(view, view.camera) && writes == 2);
    RelacheCameraScene(view, 0);
    RelacheCameraScene(view, 0);
    CHECK(current == 4 && mask == 42 && released == 1 && !view.camera);
    view.camera = &current;
    CHECK(MaintientSceneCamera(view, view.camera));
    current = 17;
    RelacheCameraScene(view, 1);
    CHECK(current == 17 && released == 2);
}

void CheckShaderState() {
    struct Settings { int wind, waves; };
    struct Scene { Settings* settings; float time; };
    static int camera{}, apply{}, staging{}, manager{}, frequency{}, timeField{}, timeId{};
    static int wind{}, waves{}, count{}, postProcess{}, settingsField{}, calls{}, updates{};
    static float zoom = 12.5f, shaderTime{};
    static Settings incomplete{0, 1}, fallback{1, 1}, live{2, 1};
    static Scene first{&incomplete, 3.5f}, second{&live, 9.0f};
    rendusSessions[1].proprietaireCarte = &first;
    rendusSessions[last].proprietaireCarte = &second;
    apiCartePrete = pointeurApiPret = true;
    vueApi.cameraClass = &camera;
    api.objectGetClass = [](void* obj) -> void* { return obj == &camera ? &camera : &staging; };
    apiCarte.methodeAppliqueGlobalesUe = &apply;
    apiCarte.champTuRenduUe = &settingsField;
    apiCarte.champIdSyncTimeShader = &timeId;
    apiCarte.champStagingUe = apiCarte.classeStagingEoz = &staging;
    apiCarte.champStagingManagerEoz = &manager;
    apiCarte.champFreqManagerStaging = &frequency;
    apiCarte.champSyncOffsetFreq = &timeField;
    apiCarte.champDictVentTu = &wind;
    apiCarte.champDictVaguesTu = &waves;
    apiCarte.champDictTexCompte = &count;
    apiCarte.champPostProcessTu = &postProcess;
    apiCarte.litTailleOrtho = [](void*, const void*) { return zoom; };
    apiCarte.ecritTailleOrtho = [](void*, float value, const void*) { zoom = value; };
    apiCarte.shaderSetGlobalFloat = [](int id, float value, const void*) {
        CHECK(id == 11);
        shaderTime = value;
        ++updates;
    };
    pointeurApi.litStatique = [](void* field, void* out) { CHECK(field == &timeId); *static_cast<int*>(out) = 11; };
    api.fieldGetValue = [](void* obj, void* field, void* out) {
        if (field == &timeField) *static_cast<float*>(out) = static_cast<Scene*>(obj)->time;
        else if (field == &count) *static_cast<int*>(out) = *static_cast<int*>(obj);
        else if (field == &settingsField) *static_cast<void**>(out) = static_cast<Scene*>(obj)->settings;
        else if (field == &wind) *static_cast<void**>(out) = &static_cast<Settings*>(obj)->wind;
        else if (field == &waves) *static_cast<void**>(out) = &static_cast<Settings*>(obj)->waves;
        else {
            CHECK(field == &staging || field == &manager || field == &frequency || field == &postProcess);
            *static_cast<void**>(out) = obj;
        }
    };
    apiAmorcage.ecritReference = [](void* obj, void* field, void* value) {
        CHECK(obj == &first && field == &settingsField);
        first.settings = static_cast<Settings*>(value);
    };
    pointeurApi.appelle = [](const void* method, void* obj, void**, void** error) -> void* {
        CHECK(method == &apply && rejeuGlobalesShaderEnCours);
        CHECK(static_cast<Scene*>(obj)->settings == (obj == &first ? &fallback : &live));
        ++calls;
        zoom = 99;
        if (obj == &first) *error = &apply;
        return nullptr;
    };
    RejoueGlobalesShaderSession(&camera, 1);
    CHECK(!calls && shaderTime == 3.5f);
    snapshotTuGlobales[1] = &fallback;
    RejoueGlobalesShaderSession(&camera, 1);
    CHECK(calls == 1 && first.settings == &incomplete && zoom == 12.5f && !rejeuGlobalesShaderEnCours);
    RejoueGlobalesShaderSession(&camera, last);
    CHECK(calls == 2 && shaderTime == 9.0f && zoom == 12.5f);
    second.time = 10.0f;
    RejoueGlobalesShaderSession(&camera, last);
    CHECK(calls == 2 && shaderTime == 10.0f && updates == 4);
    second.time = std::numeric_limits<float>::quiet_NaN();
    RejoueGlobalesShaderSession(&camera, last);
    CHECK(updates == 4 && shaderTime == 10.0f);
}

void CheckInput() {
    CHECK(ToucheUnity(VK_RETURN, 0x1c << 16) == 2);
    CHECK(ToucheUnity(VK_RETURN, 0x11c << 16) == 77);
    CHECK(ToucheUnity('A', 0x10 << 16) == 31);
    CHECK(ToucheUnity('Q', 0x10 << 16) == 31);
    claviers[1].nombreTouches = claviers[last].nombreTouches = 2;
    claviers[1].evenement.etat.back() = 1;
    AnnuleClavier(1);
    CHECK(!claviers[1].nombreTouches && claviers[1].efface);
    CHECK(claviers[last].nombreTouches == 2);
    AnnuleClavier(last);
    CHECK(!claviers[last].nombreTouches && !claviers[last].efface);
}

void CheckPointer() {
    static int panel{}, other{}, data{}, event{}, pressed{}, cancelled{}, sent{}, disposed{};
    static void* current = &other;
    static bool fail = true;
    static Coordonnees3 delta{};
    sessionVisuelle = 1;
    auto& view = vues[1];
    view.identifiantPointeur = 3;
    view.boutonsUnity = 1;
    view.positionUnityConnue = true;
    pointeurApi.panneauDuPointeur = [](int id, int, const void*) { CHECK(id == 3); return current; };
    pointeurApi.versPanneau = [](void*, Coordonnees2 p, const void*) { return Coordonnees3{p.x, p.y, 0}; };
    pointeurApi.presseBouton = [](int id, int button, const void*) { CHECK(id == 3 && button == 0); ++pressed; };
    pointeurApi.relacheTous = [](int id, const void*) { CHECK(id == 3); ++cancelled; };
    pointeurApi.position = pointeurApi.positionLocale = [](void*, Coordonnees3, const void*) {};
    pointeurApi.deplacement = [](void*, Coordonnees3 d, const void*) { delta = d; };
    pointeurApi.bouton = pointeurApi.boutons = pointeurApi.clics = pointeurApi.modificateurs =
        [](void*, int, const void*) {};
    pointeurApi.appelle = [](const void*, void* instance, void** args, void** error) -> void* {
        if (instance) {
            CHECK(instance == &event && !args);
            ++disposed;
            return nullptr;
        }
        CHECK(args[0] == &data);
        if (fail) *error = &other;
        return &event;
    };
    pointeurApi.envoie = [](void* target, void* e, int mode, const void*) {
        CHECK(target == &panel && e == &event && mode == 2);
        ++sent;
    };
    pointeurApi.propagationArretee = [](void*, const void*) { return true; };
    auto send = [](const EvenementFenetre& e) { return DistribuePointeur(1, &panel, &data, e); };
    const EvenementFenetre press{Entree::Appui, {4, 5}, 0, 1, 1, 0};
    CHECK(!send(press));
    CHECK(!view.boutonsUnity && !view.positionUnityConnue);
    current = &panel;
    CHECK(!send({Entree::Appui, {std::numeric_limits<float>::infinity(), 5}, 0, 1, 1, 0}));
    CHECK(!pressed && !cancelled);
    CHECK(!send(press));
    CHECK(pressed == 1 && cancelled == 1 && !view.boutonsUnity && !sent);
    CHECK(send({Entree::Relache, {4, 5}, 0, 0, 1, 0}));
    CHECK(!sent && !disposed);

    fail = false;
    CHECK(send({Entree::Deplace, {8, 9}, -1, 0, 0, 0}));
    CHECK(delta.x == 0 && delta.y == 0 && mondes[1].pointeurSurInterface);
    CHECK(send({Entree::Deplace, {11, 7}, -1, 0, 0, 0}));
    CHECK(delta.x == 3 && delta.y == -2);
    CHECK(send({Entree::Annule, {11, 7}, -1, 0, 0, 0}));
    CHECK(!view.positionUnityConnue && cancelled == 2 && sent == 3 && disposed == 3);

    static int wheel{}, wheelDispose{}, order{};
    pointeurApi.libereMolette = &wheelDispose;
    pointeurApi.creeMolette = [](const Coordonnees3* amount, void* source, const void*) -> void* {
        CHECK(source == &event && amount->x == 1.5f && amount->y == -6 && amount->z == 0);
        CHECK(++order == 1);
        return &wheel;
    };
    pointeurApi.envoie = [](void* target, void* item, int mode, const void*) {
        CHECK(target == &panel && item == &wheel && mode == 2 && ++order == 2);
    };
    pointeurApi.appelle = [](const void* method, void* item, void** args, void**) -> void* {
        if (!item) {
            CHECK(args[0] == &data);
            return &event;
        }
        if (item == &wheel) CHECK(method == &wheelDispose && ++order == 3);
        else CHECK(item == &event && ++order == 4);
        return nullptr;
    };
    mondes[1].pointeurSurInterface = false;
    CHECK(send({Entree::Molette, {8, 9}, -1, 0, 0, 0, {60, 240}}));
    CHECK(order == 4 && mondes[1].pointeurSurInterface);
}

void CheckDispatch() {
    static int language{}, method{};
    static constexpr std::uintptr_t token = 0x1234567887654321ULL;
    auto read = +[](const void* m) { CHECK(m == &method); return token; };
    auto set = +[](void* arg, std::uintptr_t value, const void* m) {
        CHECK(arg == &language && m == &method && value == token);
        return value + 1;
    };
    CHECK(AppelOriginal(AppelSession::EcranChargement, nullptr, 0, reinterpret_cast<const void*>(read), &method) == token);
    CHECK(AppelOriginal(AppelSession::ChangerLangue, &language, token, reinterpret_cast<const void*>(set), &method) == token + 1);
}

void CheckMissingRuntime() {
    HMODULE process = GetModuleHandleW(nullptr);
    api.domainGet = []() -> void* { return nullptr; };
    apiClavier.classeLecteur = apiClavier.classeClavier = apiSouris.classe = process;
    CHECK(!LieApiClavier(process) && !apiClavier.classeClavier && !apiClavier.classeLecteur);
    CHECK(!LieApiSouris(process) && !apiSouris.classe);
    viewBindings.initialized = true;
    apiAudio.classeAudioManager = process;
    CHECK(!LieApiAudio(process) && !viewBindings.initialized && !apiAudio.classeAudioManager);
}

} // namespace
} // namespace shared_engine

int main(int argc, char** argv) {
    using namespace shared_engine;
    mainThread = GetCurrentThreadId();
    optionsSecondaires = options.data();
    vueApi.target = [](void* h) { return h; };
    vueApi.isAlive = [](void* o, const void*) { return o != nullptr; };
    CHECK(argc == 2);
    const std::string_view scenario = argv[1];
    if (scenario == "publication") CheckPublication();
    else if (scenario == "focus") CheckPanelFocus();
    else if (scenario == "cleanup") CheckViewCleanup();
    else if (scenario == "options") CheckOptions();
    else if (scenario == "map") CheckMapState();
    else if (scenario == "ownership") CheckOwnership();
    else if (scenario == "camera") CheckCamera();
    else if (scenario == "shaders") CheckShaderState();
    else if (scenario == "input") CheckInput();
    else if (scenario == "pointer") CheckPointer();
    else if (scenario == "dispatch") CheckDispatch();
    else if (scenario == "runtime") CheckMissingRuntime();
    else if (scenario == "metadata") CheckMetadata();
    else if (scenario == "animator") CheckAnimatorQueue();
    else if (scenario == "worker") CheckAnimatorWorker();
    else if (scenario == "release") CheckDeferredRelease();
    else if (scenario == "presenter") CheckPresenter();
    else if (scenario == "warp") CheckWarpFrame(false);
    else if (scenario == "warp_resize") CheckWarpFrame(true);
    else if (scenario == "heap") EmitHeapSamples();
    else if (scenario == "sprites") CheckSpriteCache();
    else if (scenario == "delivery") CheckFrameDelivery();
    else if (scenario == "creation") CheckWindowCreation();
    else if (scenario == "resize") CheckResizeRecovery();
    else if (scenario == "events") CheckWindowEvents();
    else if (scenario == "displays") CheckDisplayChanges();
    else if (scenario == "dpi") CheckDpiInput();
    else if (scenario == "resize_burst") CheckResizeBurst();
    else if (scenario == "viewport") CheckWorldViewport();
    else if (scenario == "collections") CheckStaticCollections();
    else if (scenario == "factories") CheckFactoryLifetime();
    else if (scenario == "eviction") CheckPanelEviction();
    else if (scenario == "skin") CheckSkinDeferral();
    else CHECK(false);
}
