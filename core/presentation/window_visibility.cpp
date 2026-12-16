#include "window_visibility.h"
#include "window_occlusion.h"
#include "view_state.h"
#include "win32_view.h"
#include "renderers/d3d12_presenter.h"
#include <algorithm>
#include <dwmapi.h>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

static int SessionForForeground(HWND foregroundRect) {
    if (!foregroundRect) return UNKNOWN_SESSION;
    if (unityPrimaryWindow && foregroundRect == unityPrimaryWindow) return 0;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (views[s].window && views[s].hasFrame && foregroundRect == views[s].window) return s;
    }
    return UNKNOWN_SESSION;
}


int ForegroundWindowSession() {
    return SessionForForeground(GetForegroundWindow());
}


bool BringSecondaryWindowToFront() {
    return ForegroundWindowSession() >= 1;
}


int ActiveWindowCount() {
    int total = IsNeutralUnityHost() ? 0 : 1;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (views[s].window) ++total;
    }
    return total;
}


namespace {

WindowOcclusion<HWND, MAX_SESSIONS> occlusion;

using FnDwmGetWindowAttribute = HRESULT (WINAPI*)(HWND, DWORD, PVOID, DWORD);

FnDwmGetWindowAttribute ResolveDwmGetWindowAttribute() {
    static bool attempted = false;
    static FnDwmGetWindowAttribute fn = nullptr;
    if (!attempted) {
        attempted = true;
        HMODULE mod = GetModuleHandleW(L"dwmapi.dll");
        if (!mod) mod = LoadLibraryExW(L"dwmapi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (mod) Resolve(mod, "DwmGetWindowAttribute", fn);
    }
    return fn;
}

bool ReadVisibleWindowBounds(HWND hwnd, RECT& outRect, FnDwmGetWindowAttribute dwmAttr) {
    constexpr DWORD ATTR_EXTENDED_FRAME_BOUNDS = 9;
    if (dwmAttr && SUCCEEDED(dwmAttr(hwnd, ATTR_EXTENDED_FRAME_BOUNDS, &outRect, sizeof(outRect)))
        && outRect.right > outRect.left && outRect.bottom > outRect.top) {
        return true;
    }
    return GetWindowRect(hwnd, &outRect) && outRect.right > outRect.left && outRect.bottom > outRect.top;
}

bool IsDwmCloaked(HWND wnd, FnDwmGetWindowAttribute dwmAttr) {
    DWORD cloaked = 0;
    return dwmAttr && SUCCEEDED(dwmAttr(wnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0;
}

bool AddOpaqueSurface(OcclusionCoverage& coverage, HWND wnd, const RECT& boundsRect) {
    RECT box{};
    const int type = GetWindowRgnBox(wnd, &box);
    // Win32 returns ERROR for ordinary windows without an explicit region.
    if (type == ERROR) {
        return coverage.AddOccluder({boundsRect.left, boundsRect.top, boundsRect.right, boundsRect.bottom});
    }
    if (type == NULLREGION) return false;

    // Regions start at the outer window corner, including invisible resize borders.
    // GetWindowRect must use the same physical pixels as DWM's visible bounds.
    RECT frameRect{};
    const auto previous = SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE);
    if (!previous) return false;
    const BOOL lu = GetWindowRect(wnd, &frameRect);
    SetThreadDpiAwarenessContext(previous);
    if (!lu) return false;
    auto added = [&](RECT rect) {
        RECT visible{};
        return OffsetRect(&rect, frameRect.left, frameRect.top) && IntersectRect(&visible, &boundsRect, &rect)
            && coverage.AddOccluder({visible.left, visible.top, visible.right, visible.bottom});
    };
    if (type == SIMPLEREGION) return added(box);

    // Never approximate a fragmented region by its bounding box: holes may expose the view.
    struct {
        RGNDATAHEADER header;
        RECT rects[OcclusionCoverage::MaxPieces];
    } data{};
    const HRGN region = CreateRectRgn(0, 0, 0, 0);
    if (!region) return false;
    const DWORD bytes = GetWindowRgn(wnd, region) == COMPLEXREGION
        ? GetRegionData(region, sizeof(data), reinterpret_cast<RGNDATA*>(&data)) : 0;
    DeleteObject(region);
    if (bytes < sizeof(data.header) || bytes > sizeof(data)
        || data.header.nCount > (bytes - sizeof(data.header)) / sizeof(RECT)) return false;
    for (DWORD i = 0; i < data.header.nCount; ++i) {
        if (added(data.rects[i])) return true;
    }
    return false;
}

bool IsWindowFullyCovered(HWND destTarget, HWND foregroundRect) {
    if (!destTarget || !IsWindowVisible(destTarget) || IsIconic(destTarget)) return true;
    if (foregroundRect == destTarget) return false;
    const auto dwmAttr = ResolveDwmGetWindowAttribute();
    if (IsDwmCloaked(destTarget, dwmAttr)) return true;
    RECT targetRect{};
    if (!ReadVisibleWindowBounds(destTarget, targetRect, dwmAttr)) return false;

    OcclusionCoverage coverage({targetRect.left, targetRect.top, targetRect.right, targetRect.bottom});
    const HWND host = IsNeutralUnityHost() ? UnityHostSurface() : nullptr;
    int iter = 0;
    for (HWND w = GetWindow(destTarget, GW_HWNDPREV); w && iter < 64; w = GetWindow(w, GW_HWNDPREV), ++iter) {
        if (w == host || !IsWindowVisible(w) || IsIconic(w) || IsDwmCloaked(w, dwmAttr)) continue;
        const LONG_PTR exStyle = GetWindowLongPtrW(w, GWL_EXSTYLE);
        if ((exStyle & (WS_EX_LAYERED | WS_EX_TRANSPARENT)) != 0) continue;
        RECT rcW{}, intersection{};
        if (!ReadVisibleWindowBounds(w, rcW, dwmAttr) || !IntersectRect(&intersection, &targetRect, &rcW)) continue;
        if (AddOpaqueSurface(coverage, w, intersection)) return true;
    }
    return false;
}

void UpdateWindowOcclusion(HWND foregroundRect) {
    decltype(occlusion)::Windows windows{};
    windows[0] = unityPrimaryWindow;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (views[s].hasFrame) windows[s] = views[s].window;
    }
    occlusion.Refresh(GetTickCount64(), foregroundRect, windows, IsWindowFullyCovered);
}

} // namespace


void InvalidateWindowOcclusion() {
    occlusion.Invalidate();
}

bool IsViewCovered(int slot) {
    return IsValidSession(slot) && occlusion.Covered(static_cast<std::size_t>(slot));
}


ViewFrame PrepareViewFrame(std::uint64_t frame) {
    ReleaseCompletedPresenters();
    static std::array<std::uint64_t, MAX_SECONDARY_SESSIONS> lastCoveredPreviewMs{};
    ViewFrame result;
    result.hasViews = std::any_of(views.begin() + FIRST_SECONDARY_SESSION, views.end(),
                                 [](const SecondaryView& view) { return view.textureHandle != nullptr; });
    if (!result.hasViews) {
        occlusion = {};
        lastCoveredPreviewMs = {};
        return result;
    }

    const HWND foregroundRect = GetForegroundWindow();
    result.focusedSession = SessionForForeground(foregroundRect);
    UpdateWindowOcclusion(foregroundRect);
    result.windowCount = IsNeutralUnityHost() ? 0 : 1;
    std::array<ViewPresentation, MAX_SECONDARY_SESSIONS> presentation{};
    for (int s = FIRST_SECONDARY_SESSION; s < MAX_SESSIONS; ++s) {
        const auto& view = views[s];
        if (!view.window) continue;
        ++result.windowCount;
        result.hasFirstFrame |= view.hasFrame;
        if (IsIconic(view.window)) continue;

        auto& mode = presentation[s - FIRST_SECONDARY_SESSION];
        if (!view.hasFrame) {
            mode = ViewPresentation::Loading;
        } else if (IsWindowVisible(view.window)) {
            if (s == result.focusedSession) mode = ViewPresentation::Foreground;
            else mode = IsViewCovered(s) ? ViewPresentation::Covered : ViewPresentation::VisibleBackground;
        }
    }
    const bool primaryVisible = unityPrimaryWindow && !IsViewCovered(0)
        && IsWindowVisible(unityPrimaryWindow) && !IsIconic(unityPrimaryWindow);
    result.presentation = SchedulePresentation(frame, presentation, primaryVisible);
    const std::uint64_t nowMs = GetTickCount64();
    for (std::size_t i = 0; i < MAX_SECONDARY_SESSIONS; ++i) {
        if (presentation[i] != ViewPresentation::Covered) {
            lastCoveredPreviewMs[i] = 0;
        } else if (result.presentation.render.test(i)
                   && !AllowThrottledRender(nowMs, lastCoveredPreviewMs[i], CoveredPreviewMinIntervalMs)) {
            result.presentation.render.reset(i);
        }
    }
    return result;
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
