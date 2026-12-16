#include "sessions/session_state.h"
#include "sessions/ui_state.h"
#include "presentation/view_state.h"
#include "test_check.h"

namespace shared_engine {
void Log(const char*) {}
}

namespace {
using namespace shared_engine;
int originalList{}, listClass{}, layerClass{}, orderField{}, nameField{}, method{};
std::array<int, LAYER_COUNT> originals{};
std::array<int, 3 * (LAYER_COUNT + 1)> objects{};
std::size_t nextObject = 0;
bool failConstructor = true;
unsigned releases = 0;
unsigned writes = 0;

void InstallFakeApi() {
    uiApi.visualLayerClass = &layerClass;
    uiApi.layerOrderField = &orderField;
    uiApi.layerNameField = &nameField;
    api.objectGetClass = [](void* item) -> void* { return item == &originalList ? &listClass : &layerClass; };
    api.fieldGetValue = [](void* item, void* field, void* out) {
        if (field == &orderField) *static_cast<int*>(out) = *static_cast<int*>(item);
        else if (field == &nameField) *static_cast<void**>(out) = item;
        else CHECK(false);
    };
    viewApi.method = [](void*, const char*, int) -> const void* { return &method; };
    viewApi.target = [](void* ref) { return ref; };
    viewApi.keep = [](void* item, bool) { return item; };
    viewApi.release = [](void* ref) { CHECK(ref != nullptr); ++releases; };
    pointerApi.readStatic = [](void* field, void* out) {
        *static_cast<void**>(out) = *static_cast<void**>(field);
    };
    pointerApi.allocObject = [](const void*) -> void* {
        CHECK(nextObject < objects.size());
        return &objects[nextObject++];
    };
    pointerApi.invoke = [](const void*, void*, void**, void** error) -> void* {
        *error = failConstructor ? &method : nullptr;
        return nullptr;
    };
}
}

int main() {
    using namespace shared_engine;
    InstallFakeApi();
    std::array<SecondaryOptions, MAX_SECONDARY_SESSIONS> options{};
    secondaryOptions = options.data();
    std::array<void*, LAYER_COUNT> visible{};
    void* current = &originalList;
    uiApi.listField = &current;
    uiApi.writeStatic = [](void* field, void* value) {
        *static_cast<void**>(field) = value;
        ++writes;
    };
    for (std::size_t i = 0; i < LAYER_COUNT; ++i) {
        uiApi.layerFields[i] = &visible[i];
        originals[i] = static_cast<int>(i);
        visible[i] = &originals[i];
    }
    const auto initial = visible;
    CHECK(!PrepareSecondaryLayers(-1));
    CHECK(!PrepareSecondaryLayers(1));
    CHECK(releases == 1 && options[0].layout == nullptr);
    SwitchVisualLayers(1);
    CHECK(ActiveLayerSlot() == 0 && visible == initial);
    failConstructor = false;
    CHECK(PrepareSecondaryLayers(1));
    const auto* first = static_cast<const UiLayout*>(options[0].layout);
    CHECK(first && first->originalLayers == initial);
    for (int invalid : {UNKNOWN_SESSION, MAX_SESSIONS, 3}) SwitchVisualLayers(invalid);
    CHECK(writes == 0);
    SwitchVisualLayers(1);
    SwitchVisualLayers(1);
    CHECK(writes == LAYER_COUNT + 1);
    CHECK(current == first->listPtr && visible == first->visualLayers);
    CHECK(PrepareSecondaryLayers(2));
    const auto* second = static_cast<const UiLayout*>(options[1].layout);
    CHECK(second && second->originalLayers == initial && second->visualLayers != first->visualLayers);
    SwitchVisualLayers(2);
    CHECK(current == second->listPtr && visible == second->visualLayers);
    SwitchVisualLayers(0);
    CHECK(current == &originalList && visible == initial);
    CHECK(ActiveLayerSlot() == 0 && writes == 3 * (LAYER_COUNT + 1));
    CHECK(releases == 1);

    // Releasing the active slot restores the host layers. Releasing the last slot must preserve them.
    SwitchVisualLayers(1);
    CHECK(ActiveLayerSlot() == 1 && current == first->listPtr);
    ReleaseSecondaryLayers(1);
    CHECK(ActiveLayerSlot() == 0 && current == &originalList && visible == initial);
    CHECK(options[0].layout == nullptr && releases == 2);
    ReleaseSecondaryLayers(1);
    CHECK(releases == 2);
    SwitchVisualLayers(2);
    CHECK(ActiveLayerSlot() == 2 && current == second->listPtr);
    ReleaseSecondaryLayers(2);
    CHECK(ActiveLayerSlot() == 0 && current == &originalList && visible == initial);
    CHECK(options[1].layout == nullptr && releases == 3);
}
