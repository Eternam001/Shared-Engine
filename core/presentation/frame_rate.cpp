#include "view_state.h"
#include "frame_rate_policy.h"
#include "win32_view.h"
#include "audio/audio_fmod.h"
#include <cstdio>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

void RecordPresentedFrames(int slot, bool foreground, std::uint64_t count) {
    auto& view = views[slot];
    if (view.frameSample.Complete() && (!foreground || view.foregroundSample.Complete())) return;
    LARGE_INTEGER now{};
    if (!QueryPerformanceCounter(&now)) return;
    char message[128]{};
    if (const auto fps = view.frameSample.Observe(count, now.QuadPart, view.counterFrequency)) {
        _snprintf_s(message, sizeof(message), _TRUNCATE, "view=fps_sample session=%c fps=%u",
                    SessionLetter(slot), *fps);
        LogVerbose(message);
    }
    if (!foreground) return;
    if (const auto fps = view.foregroundSample.Observe(count, now.QuadPart, view.counterFrequency)) {
        _snprintf_s(message, sizeof(message), _TRUNCATE,
                    "view=foreground_fps session=%c fps=%u target=%d vsync=%d",
                    SessionLetter(slot), *fps, viewApi.targetFrameRate(nullptr), viewApi.currentVsync(nullptr));
        LogVerbose(message);
    }
}

namespace {
int targetBackgroundFps = 0;
} // namespace

bool IsUnfocusedFrameRateCapActive() {
    return targetBackgroundFps != 0;
}

void MaintainForegroundFrameRate(int focus, bool allowUnfocusedCap, bool hasVisibleView) {
    static FrameRatePolicy policy;
    static bool loggedUnityFpsLifted = false;
    const ULONGLONG nowMs = GetTickCount64();
    SyncAudioFocus(focus, nowMs);
    // Concurrent sessions can exceed DOTween's default capacity of 200 during loading.
    static bool dotweenSized = false;
    if (!dotweenSized && viewApi.setDotweenCapacity) {
        dotweenSized = true;
        viewApi.setDotweenCapacity(1000, 125, nullptr);
    }
    // Avoid resolving managed stacks for routine logs. Keep traces for errors, asserts and exceptions.
    static bool stackTraceLogConfigure = false;
    if (!stackTraceLogConfigure && viewApi.setStackTraceLogType) {
        stackTraceLogConfigure = true;
        constexpr int LOG_TYPE_WARNING = 2;
        constexpr int LOG_TYPE_LOG = 3;
        constexpr int STACK_TRACE_NONE = 0;
        viewApi.setStackTraceLogType(LOG_TYPE_LOG, STACK_TRACE_NONE, nullptr);
        viewApi.setStackTraceLogType(LOG_TYPE_WARNING, STACK_TRACE_NONE, nullptr);
        LogVerbose("runtime=log_stacktrace_disabled");
    }
    // Limit main-thread work during concurrent map loads (1 ms uploads, BelowNormal loading priority).
    static ULONGLONG lastLoadingBudgetMs = 0;
    if (lastLoadingBudgetMs == 0 || (nowMs - lastLoadingBudgetMs) >= 1000) {
        lastLoadingBudgetMs = nowMs;
        if (viewApi.setAsyncUploadTimeSlice) viewApi.setAsyncUploadTimeSlice(1, nullptr);
        if (viewApi.setBackgroundLoadingPriority) viewApi.setBackgroundLoadingPriority(1, nullptr);
    }
    // Quality changes can disable streaming again.
    static ULONGLONG lastMipmapCheckMs = 0;
    static bool loggedMipmapStreaming = false;
    if (viewApi.getMipmapStreamingActive && viewApi.setMipmapStreamingActive
        && viewApi.setMipmapStreamingBudget && viewApi.setMipmapStreamingMaxReduction
        && (lastMipmapCheckMs == 0 || (nowMs - lastMipmapCheckMs) >= 5000)) {
        lastMipmapCheckMs = nowMs;
        const auto decision = SelectHighQualityMipmapStreaming(viewApi.getMipmapStreamingActive(nullptr));
        if (decision.apply) {
            viewApi.setMipmapStreamingActive(decision.active, nullptr);
            viewApi.setMipmapStreamingMaxReduction(decision.maxLevelReduction, nullptr);
            viewApi.setMipmapStreamingBudget(decision.budgetMb, nullptr);
            if (!loggedMipmapStreaming) {
                loggedMipmapStreaming = true;
                LogVerbose("textures=mipmap_streaming_enabled budget_mb=512 max_reduction=1");
            }
        }
    }
    const int currentFps = viewApi.targetFrameRate(nullptr);
    if (targetBackgroundFps == 0) {
        policy.Observe(currentFps);
    }
    if (focus == 0) {
        if (targetBackgroundFps != 0) {
            const int destTarget = unityActiveFrameRateKnown ? unityActiveFrameRate : policy.Initial().value_or(-1);
            targetBackgroundFps = 0;
            if (destTarget != 0 && destTarget != currentFps) {
                viewApi.setTargetFrameRate(destTarget, nullptr);
            }
        } else if (FrameRatePolicy::CanLearn(currentFps)) {
            unityActiveFrameRate = currentFps;
            unityActiveFrameRateKnown = true;
        }
    } else if (IsSecondarySession(focus)) {
        auto& v = views[focus];
        const bool switched = focus != lastFrameRateFocus || targetBackgroundFps != 0;
        targetBackgroundFps = 0;
        const auto decision = policy.Select(currentFps, switched,
            v.activeFrameRateKnown ? std::optional<int>{v.activeFrameRate} : std::nullopt,
            unityActiveFrameRateKnown ? std::optional<int>{unityActiveFrameRate} : std::nullopt);
        v.activeFrameRate = decision.remembered;
        v.activeFrameRateKnown = true;
        if (decision.updateActive) {
            unityActiveFrameRate = decision.remembered;
            unityActiveFrameRateKnown = true;
        }
        if (decision.apply) {
            viewApi.setTargetFrameRate(decision.remembered, nullptr);
            if (!switched && !loggedUnityFpsLifted) {
                loggedUnityFpsLifted = true;
                LogVerbose("view=background_fps_cap_lifted");
            }
        }
    } else if (allowUnfocusedCap) {
        const auto activePreference = unityActiveFrameRateKnown
            ? std::optional<int>{unityActiveFrameRate} : policy.Initial();
        const auto bg = SelectUnfocusedFrameRate(
            currentFps, hasVisibleView, targetBackgroundFps, activePreference);
        if (bg.apply) {
            viewApi.setTargetFrameRate(bg.target, nullptr);
            targetBackgroundFps = bg.target;
        }
    }
    lastFrameRateFocus = focus;
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
