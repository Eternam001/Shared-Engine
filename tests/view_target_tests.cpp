#include "presentation/view_target.h"
#include "presentation/view_api.h"
#include "runtime/journal.h"
#include "test_check.h"
#include <string>
#include <vector>

namespace {
using namespace shared_engine;

struct Texture {
    int refs = 0;
    int destroys = 0;
    bool available = true;
};

struct Surface {
    void* target;
    bool color;
    bool depth;
    int depthWrites = 0;
};

std::vector<std::string> messages;

VueApi Graphics() {
    VueApi graphics{};
    graphics.isAlive = [](void* item, const void*) { return item != nullptr; };
    graphics.keep = [](void* item, bool) -> void* {
        auto& texture = *static_cast<Texture*>(item);
        if (!texture.available) return nullptr;
        ++texture.refs;
        return item;
    };
    graphics.release = [](void* item) { CHECK(--static_cast<Texture*>(item)->refs >= 0); };
    graphics.target = [](void* handle) { return handle; };
    graphics.detruitObjet = [](void* item, const void*) {
        auto& texture = *static_cast<Texture*>(item);
        CHECK(texture.refs == 1 && texture.destroys == 0);
        ++texture.destroys;
    };
    graphics.panelTexture = graphics.cameraTexture = [](void* item, const void*) {
        return static_cast<Surface*>(item)->target;
    };
    graphics.ciblePanneau = graphics.cibleCamera = [](void* item, void* target, const void*) {
        static_cast<Surface*>(item)->target = target;
    };
    graphics.effaceFond = [](void* item, const void*) { return static_cast<Surface*>(item)->color; };
    graphics.effaceProfondeur = [](void* item, const void*) { return static_cast<Surface*>(item)->depth; };
    graphics.regleEffacement = [](void* item, bool value, const void*) { static_cast<Surface*>(item)->color = value; };
    graphics.regleEffacementProfondeur = [](void* item, bool value, const void*) {
        auto& panel = *static_cast<Surface*>(item);
        panel.depth = value;
        ++panel.depthWrites;
    };
    graphics.width = [](void*, const void*) { return 800; };
    graphics.height = [](void*, const void*) { return 600; };
    return graphics;
}

void VerifyRestoration(bool color, bool depth, bool getter, bool changeCamera, bool changePanel) {
    auto graphics = Graphics();
    if (!getter) graphics.effaceProfondeur = nullptr;
    Texture originalCamera, originalPanel, replacement, other;
    Surface camera{&originalCamera, false, false}, panel{&originalPanel, color, depth};
    ViewTarget state{};
    for (int cycle = 0; cycle < 2; ++cycle) {
        Texture texture;
        CHECK(RetainPreviousTargets(graphics, state, camera.target, panel.target));
        void* handle = graphics.keep(&texture, false);
        state.owned = true;
        AttachViewTarget(graphics, state, &texture, &camera, &panel);
        CHECK(camera.target == &texture && panel.target == &texture);
        CHECK(!panel.color && panel.depth == (getter || depth));
        if (changeCamera) camera.target = &replacement;
        if (changePanel) panel = {&other, !color, !depth};
        ReleaseViewTarget(graphics, state, handle, &camera, &panel);
        ReleaseViewTarget(graphics, state, handle, &camera, &panel);
        CHECK(!handle && !state.owned && !state.attached);
        CHECK(texture.refs == 0 && texture.destroys == 1);
        CHECK(originalCamera.refs == 0 && originalCamera.destroys == 0);
        CHECK(originalPanel.refs == 0 && originalPanel.destroys == 0);
        CHECK(replacement.refs == 0 && other.refs == 0);
        CHECK(camera.target == (changeCamera ? &replacement : &originalCamera));
        camera.target = &originalCamera;
        if (changePanel) {
            CHECK(panel.target == &other);
            CHECK(panel.color != color && panel.depth != depth && panel.depthWrites == 0);
            panel = {&originalPanel, color, depth};
        } else {
            CHECK(panel.target == &originalPanel);
            CHECK(panel.color == color && panel.depth == depth);
            CHECK(panel.depthWrites == (getter && !depth ? 2 : 0));
            panel.depthWrites = 0;
        }
    }
}

void VerifyPartialConstruction() {
    const auto graphics = Graphics();
    ViewTarget state{};
    Texture first, second;
    second.available = false;
    CHECK(!RetainPreviousTargets(graphics, state, &first, &second));
    void* handle = nullptr;
    ReleaseViewTarget(graphics, state, handle, nullptr, nullptr);
    CHECK(first.refs == 0 && second.refs == 0);
    handle = graphics.keep(&first, false);
    ReleaseViewTarget(graphics, state, handle, nullptr, nullptr);
    CHECK(!handle && first.refs == 0 && first.destroys == 0);
    handle = graphics.keep(&first, false);
    state.owned = true;
    ReleaseViewTarget(graphics, state, handle, nullptr, nullptr);
    CHECK(!handle && first.refs == 0 && first.destroys == 1);
}

void VerifySharedAndEmptyTargets() {
    const auto graphics = Graphics();
    Texture shared;
    for (bool empty : {false, true}) {
        Texture texture;
        auto* original = empty ? nullptr : &shared;
        Surface camera{original, false, false}, panel{original, true, false};
        ViewTarget state{};
        CHECK(RetainPreviousTargets(graphics, state, original, original));
        CHECK(shared.refs == (empty ? 0 : 2));
        void* handle = graphics.keep(&texture, false);
        state.owned = true;
        AttachViewTarget(graphics, state, &texture, &camera, &panel);
        ReleaseViewTarget(graphics, state, handle, &camera, &panel);
        CHECK(camera.target == original && panel.target == original && panel.color && !panel.depth);
        CHECK(shared.refs == 0 && shared.destroys == 0 && texture.destroys == 1);
    }
}
} // namespace

namespace shared_engine {
void Log(const char* message) { messages.emplace_back(message); }
}

int main() {
    for (bool color : {false, true})
        for (bool depth : {false, true})
            for (bool getter : {false, true})
                for (bool camera : {false, true})
                    for (bool panel : {false, true})
                        VerifyRestoration(color, depth, getter, camera, panel);
    VerifyPartialConstruction();
    VerifySharedAndEmptyTargets();
    const auto graphics = Graphics();
    {
        Texture original, replacement;
        Surface camera{&replacement, false, false}, panel{&replacement, true, true};
        ViewTarget state{};
        state.borrowedBeforeResize = graphics.keep(&original, false);
        state.owned = true;
        void* handle = graphics.keep(&replacement, false);
        void* detached = nullptr;
        ReleaseViewTarget(graphics, state, handle, &camera, &panel, &detached);
        CHECK(!handle && detached == &replacement && !replacement.destroys && replacement.refs == 1);
        CHECK(!original.refs && !original.destroys && camera.target == &original && panel.target == &original);
        CHECK(panel.color && panel.depth && !panel.depthWrites);
        graphics.detruitObjet(detached, nullptr);
        graphics.release(detached);
        CHECK(!replacement.refs && replacement.destroys == 1);
    }
    Texture texture;
    CHECK(ValidateViewTexture(graphics, 1, &texture, 800, 600));
    CHECK(!ValidateViewTexture(graphics, 1, nullptr, 800, 600));
    CHECK(!ValidateViewTexture(graphics, 2, &texture, 800, 601));
    CHECK(messages.size() == 2);
    CHECK(messages[0] == "view=texture_lost session=B expected=800x600");
    CHECK(messages[1] == "view=texture_size_mismatch session=C expected=800x601 actual=800x600");
}
