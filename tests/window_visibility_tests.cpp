#include "presentation/view_state.h"
#include "presentation/win32_view.h"
#include "presentation/window_reveal.h"
#include "presentation/renderers/d3d12_presenter.h"
#include "test_check.h"
#include <dwmapi.h>

namespace {
bool neutral = true;
HWND host = nullptr;
int completed = 0;
}

namespace shared_engine {
bool IsNeutralUnityHost() { return neutral; }
HWND UnityHostSurface() { return host; }
void ReleaseCompletedPresenters() { ++completed; }
void Log(const char*) {}
}

int main() {
    using namespace shared_engine;
    const auto empty = PrepareViewFrame(0);
    CHECK(!empty.hasViews && !empty.hasFirstFrame && empty.presentation.render.none());
    CHECK(completed == 1 && ActiveWindowCount() == 0);
    std::bitset<MAX_SESSIONS> active;
    constexpr int last = MAX_SESSIONS - 1;
    for (const int slot : {1, last}) {
        auto& view = views[slot];
        view.window = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"",
            WS_POPUP, -28000, -28000, 50, 50, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        CHECK(view.window && !IsWindowVisible(view.window));
        view.textureHandle = &view;
        active.set(slot);
    }
    const auto loading = PrepareViewFrame(1);
    CHECK(loading.hasViews && !loading.hasFirstFrame && loading.windowCount == 2);
    CHECK(loading.presentation.visibleCount == 0 && loading.presentation.render.count() == 2);
    CHECK(loading.presentation.render.test(0) && loading.presentation.render.test(last - 1));
    CHECK(!IsViewCovered(1) && !IsViewCovered(last));
    views[1].hasFrame = true;
    CHECK(!RevealGroupedViews(active));
    CHECK(!IsWindowVisible(views[1].window) && !IsWindowVisible(views[last].window));
    neutral = false;
    const auto partial = PrepareViewFrame(2);
    CHECK(partial.hasFirstFrame && partial.windowCount == 3 && ActiveWindowCount() == 3);
    CHECK(partial.presentation.render.count() == 1 && partial.presentation.render.test(last - 1));
    CHECK(IsViewCovered(1) && !IsViewCovered(last));
    views[last].hasFrame = true;
    CHECK(PrepareViewFrame(3).presentation.render.none());
    CHECK(IsViewCovered(1) && IsViewCovered(last));
    // Both windows remain hidden. Invalidate the cached result without depending
    // on desktop layout, monitor placement or another application's focus.
    InvalidateWindowOcclusion();
    const auto hidden = PrepareViewFrame(4);
    CHECK(hidden.presentation.visibleCount == 0 && hidden.presentation.render.none());
    CHECK(IsViewCovered(1) && IsViewCovered(last));
    CHECK(!IsViewCovered(-1) && !IsViewCovered(MAX_SESSIONS));
    for (const int slot : {1, last}) {
        CHECK(DestroyWindow(views[slot].window));
        views[slot] = {};
    }
    CHECK(!PrepareViewFrame(5).hasViews && completed == 6);
    CHECK(!IsViewCovered(1) && !IsViewCovered(last));
    CHECK(ActiveWindowCount() == 1);

    // Real Win32 Z-order test: two side-by-side windows covering a target view off-screen.
    neutral = true;
    auto makePopup = [](int x, int y, int w, int h) {
        HWND hwnd = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"STATIC", L"",
            WS_POPUP, x, y, w, h, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
        CHECK(hwnd);
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        return hwnd;
    };
    views[1].window = makePopup(-28000, -28000, 100, 100);
    views[1].textureHandle = &views[1];
    views[1].hasFrame = true;
    HWND leftHalf = makePopup(-28000, -28000, 50, 100);
    HWND rightGap = makePopup(-27949, -28000, 49, 100);
    InvalidateWindowOcclusion();
    CHECK(PrepareViewFrame(6).hasFirstFrame);
    CHECK(!IsViewCovered(1));
    CHECK(SetWindowPos(rightGap, HWND_TOP, -27950, -28000, 50, 100, SWP_NOACTIVATE));
    InvalidateWindowOcclusion();
    CHECK(PrepareViewFrame(7).hasFirstFrame);
    CHECK(IsViewCovered(1));
    std::uint64_t frame = 7;
    auto covered = [&] {
        InvalidateWindowOcclusion();
        const auto plan = PrepareViewFrame(++frame);
        CHECK(plan.hasFirstFrame);
        CHECK(plan.presentation.visibleCount == (IsViewCovered(1) ? 0u : 1u));
        return IsViewCovered(1);
    };

    // The right window has a hole. Only a third window filling that hole completes coverage.
    const HRGN outer = CreateRectRgn(0, 0, 50, 100);
    const HRGN hole = CreateRectRgn(5, 10, 45, 90);
    CHECK(outer && hole && CombineRgn(outer, outer, hole, RGN_DIFF) == COMPLEXREGION);
    CHECK(DeleteObject(hole));
    CHECK(SetWindowRgn(rightGap, outer, TRUE));
    CHECK(!covered());
    const auto gdi = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    for (int i = 0; i < 128; ++i) CHECK(!covered());
    CHECK(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) == gdi);
    const HWND patch = makePopup(-27945, -27990, 40, 80);
    CHECK(covered());
    CHECK(DestroyWindow(patch));
    // More than 64 disjoint strips must never be treated as a solid rectangle.
    const HRGN strips = CreateRectRgn(0, 0, 0, 0);
    CHECK(strips);
    for (int y = 0; y < 100; ++y) {
        const HRGN strip = CreateRectRgn(y % 2, y, 50, y + 1);
        CHECK(strip && CombineRgn(strips, strips, strip, RGN_OR) != ERROR);
        CHECK(DeleteObject(strip));
    }
    CHECK(SetWindowRgn(rightGap, strips, TRUE));
    CHECK(!covered());
    CHECK(SetWindowRgn(rightGap, CreateRectRgn(0, 0, 0, 0), TRUE));
    CHECK(!covered());
    CHECK(SetWindowRgn(rightGap, CreateRectRgn(1, 0, 50, 100), TRUE));
    CHECK(!covered());
    CHECK(SetWindowRgn(rightGap, nullptr, TRUE));
    CHECK(covered());

    // The neutral host must never count, even before DWM reports it as cloaked.
    host = rightGap;
    CHECK(!covered());
    host = nullptr;
    CHECK(covered());
    const auto style = GetWindowLongPtrW(rightGap, GWL_EXSTYLE);
    CHECK(SetWindowLongPtrW(rightGap, GWL_EXSTYLE, style | WS_EX_TRANSPARENT) == style);
    CHECK(!covered());
    CHECK(DestroyWindow(rightGap) && DestroyWindow(leftHalf));
    CHECK(!covered());

    BOOL cloak = TRUE;
    if (SUCCEEDED(DwmSetWindowAttribute(views[1].window, DWMWA_CLOAK, &cloak, sizeof(cloak)))) {
        CHECK(covered());
        cloak = FALSE;
        CHECK(SUCCEEDED(DwmSetWindowAttribute(views[1].window, DWMWA_CLOAK, &cloak, sizeof(cloak))));
        CHECK(!covered());
        std::cout << "DWM cloak/uncloak verified\n";
    } else {
        std::cout << "DWM cloaking unavailable on this desktop\n";
    }
    CHECK(DestroyWindow(views[1].window));
    views[1] = {};
    CHECK(!PrepareViewFrame(++frame).hasViews);
}
