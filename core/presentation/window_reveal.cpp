#include "window_reveal.h"
#include "window_placement.h"
#include "view_state.h"

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

void RevealView(HWND wnd) {
    ShowWindow(wnd, SW_SHOWNA);
    if (IsNeutralUnityHost() && AdjustWindowForDisplay(wnd, nullptr)) {
        LogVerbose("view=window_repositioned_on_screen");
    }
}

bool RevealGroupedViews(const std::bitset<MAX_SESSIONS>& slots) {
    std::array<HWND, MAX_SECONDARY_SESSIONS> toReveal{};
    std::size_t itemCount = 0;
    for (int s = FIRST_SECONDARY_SESSION; s < MAX_SESSIONS; ++s) {
        if (!slots.test(s)) continue;
        const auto& viewObj = views[s];
        if (!viewObj.window || !viewObj.hasFrame) return false;
        if (!IsWindowVisible(viewObj.window)) toReveal[itemCount++] = viewObj.window;
    }
    if (!itemCount) return false;
    for (std::size_t i = 0; i < itemCount; ++i) RevealView(toReveal[i]);
    InvalidateWindowOcclusion();
    return true;
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
