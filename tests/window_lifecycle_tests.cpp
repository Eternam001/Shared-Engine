#include "presentation/view_state.h"
#include "presentation/renderers/gdi_presenter.h"
#include "presentation/window_reveal.h"
#include "presentation/win32_view.h"
#include "presentation/renderers/d3d12_presenter.h"
#include "standalone/host/host_idle_timer.h"
#include "test_check.h"
#include <psapi.h>

namespace shared_engine {
// Test windows must stay off-screen even when the desktop has multiple monitors.
bool IsNeutralUnityHost() { return false; }
HWND UnityHostSurface() { return nullptr; }
void ReleaseCompletedPresenters() {}
void Log(const char*) {}
} // namespace shared_engine

namespace {
struct Resources {
    DWORD handles;
    DWORD user;
    SIZE_T commit;
};

Resources Sample() {
    const auto process = GetCurrentProcess();
    DWORD handles{};
    CHECK(GetProcessHandleCount(process, &handles));
    PROCESS_MEMORY_COUNTERS_EX memory{};
    CHECK(K32GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&memory), sizeof(memory)));
    return {handles, GetGuiResources(process, GR_USEROBJECTS), memory.PrivateUsage};
}
} // namespace

int main() {
    using namespace shared_engine;
    const auto process = GetCurrentProcess();
    const auto baseline = GetGuiResources(process, GR_GDIOBJECTS);
    Resources warm{};
    constexpr int cycles = 128;
    for (int cycle = 0; cycle < cycles; ++cycle) {
        HostIdleTimer timer;
        std::bitset<MAX_SESSIONS> active;
        for (int slot = 1; slot < MAX_SESSIONS; ++slot) {
            auto& view = views[slot];
            view.window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"",
                WS_POPUP, -28000, -28000, 50, 50, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
            CHECK(view.window);
            view.textureHandle = &view;
            auto& bitmap = view.bitmap.bmiHeader;
            bitmap.biSize = sizeof(bitmap);
            bitmap.biWidth = 64;
            bitmap.biHeight = -48;
            bitmap.biPlanes = 1;
            bitmap.biBitCount = 32;
            CHECK(EnsureViewDibBuffers(slot));
            active.set(slot);
            CHECK(!RevealGroupedViews(active));
            CHECK(!IsWindowVisible(view.window));
            const auto loading = PrepareViewFrame(1);
            CHECK(loading.hasViews && loading.presentation.render.test(slot - 1));
            CHECK(!IsViewCovered(slot));
            view.hasFrame = true;
            if (slot == 1) continue;
            CHECK(RevealGroupedViews(active));
            CHECK(!RevealGroupedViews(active));
            const auto shown = PrepareViewFrame(2);
            CHECK(shown.hasFirstFrame && shown.windowCount == slot + 1);
            for (int index = 1; index <= slot; ++index) CHECK(IsWindowVisible(views[index].window));
        }
        for (int slot = 1; slot < MAX_SESSIONS; ++slot) {
            CHECK(!timer.ShutdownDue(1000 * slot, active.any()));
            CHECK(DestroyWindow(views[slot].window));
            ReleaseViewDibBuffers(slot);
            views[slot] = {};
            active.reset(slot);
            const auto remaining = PrepareViewFrame(3);
            CHECK(remaining.hasViews == active.any() && !IsViewCovered(slot));
            CHECK(!remaining.presentation.render.test(slot - 1));
            if (active.any()) CHECK(IsWindowVisible(views[slot + 1].window));
        }
        CHECK(!timer.ShutdownDue(9000, active.any()));
        CHECK(timer.ShutdownDue(9250, active.any()));
        CHECK(GetGuiResources(process, GR_GDIOBJECTS) == baseline);
        if (cycle == 11) warm = Sample();
    }
    const auto final = Sample();
    std::cout << "cycles=" << cycles << " windows=" << cycles * MAX_SECONDARY_SESSIONS
              << " handles=" << warm.handles << "/" << final.handles
              << " user=" << warm.user << "/" << final.user
              << " private_commit_bytes=" << warm.commit << "/" << final.commit << '\n';
    CHECK(final.handles <= warm.handles);
    CHECK(final.user <= warm.user);
    // Allow heap growth below one retained 64x48 pixel buffer per remaining cycle.
    CHECK(final.commit < warm.commit + (cycles - 12) * 64 * 48 * 4);
}
