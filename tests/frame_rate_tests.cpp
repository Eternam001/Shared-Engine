#include "presentation/frame_rate_policy.h"
#include "presentation/view_state.h"
#include "presentation/win32_view.h"
#include "audio/audio_fmod.h"
#include "test_check.h"
#include <string_view>

namespace {
int current = 0;
int writes = 0;
int notices = 0;
int mipmapNotices = 0;
int stackTraceNotices = 0;
int stackTraceCalls = 0;
int audioFocus = -1;
int capacityCalls = 0;
bool mipmapActive = false;
float mipmapBudget = 0.0f;
int mipmapMaxReduction = 0;
int mipmapWrites = 0;

void TickRate(int focus, int observed, int expected, bool shouldWrite,
              bool allowUnfocusedCap = false, bool hasVisibleView = false) {
    const auto previous = writes;
    current = observed;
    shared_engine::MaintainForegroundFrameRate(focus, allowUnfocusedCap, hasVisibleView);
    CHECK(current == expected && writes == previous + (shouldWrite ? 1 : 0));
    CHECK(audioFocus == focus && shared_engine::lastFrameRateFocus == focus);
}
}

namespace shared_engine {
void SyncAudioFocus(int focus, std::uint64_t) { audioFocus = focus; }
void Log(const char* line) {
    if (std::string_view(line) == "textures=mipmap_streaming_enabled budget_mb=512 max_reduction=1") {
        ++mipmapNotices;
        return;
    }
    if (std::string_view(line) == "runtime=log_stacktrace_disabled") {
        ++stackTraceNotices;
        return;
    }
    CHECK(std::string_view(line) == "view=background_fps_cap_lifted");
    ++notices;
}
}

int main() {
    using namespace shared_engine;
    verboseLogging.store(true);
    FrameRatePolicy cold;
    for (int transient : {0, 8, UnfocusedHiddenFpsCap, UnfocusedVisibleFpsCap}) cold.Observe(transient);
    CHECK(!FrameRatePolicy::CanLearn(UnfocusedHiddenFpsCap));
    CHECK(!FrameRatePolicy::CanLearn(UnfocusedVisibleFpsCap));
    CHECK(!ShouldRecordFpsOption(30, false, true, false));
    CHECK(!ShouldRecordFpsOption(30, false, false, true));
    CHECK(!ShouldRecordFpsOption(20, false, true, true));
    CHECK(!ShouldRecordFpsOption(60, false, true, false));
    CHECK(!ShouldRecordFpsOption(60, false, false, false));
    CHECK(ShouldRecordFpsOption(60, false, false, true));
    CHECK(ShouldRecordFpsOption(30, true, false, true));
    CHECK(!ShouldRecordFpsOption(30, true, true, false));
    CHECK(cold.Select(30, true, {}, {}).remembered == -1);
    CHECK(cold.Select(30, true, {}, 75).remembered == 75);
    CHECK(!cold.Select(30, false, 0, 75).apply);
    cold.Observe(144);
    cold.Observe(60);
    CHECK(cold.Select(30, true, {}, 75).remembered == 144);
    CHECK(cold.Select(60, true, 30, 75).remembered == 30);

    viewApi.targetFrameRate = [](const void*) { return current; };
    viewApi.setTargetFrameRate = [](int rate, const void*) {
        CHECK(rate != 0);
        current = rate;
        ++writes;
    };
    viewApi.setDotweenCapacity = [](int, int, const void*) { ++capacityCalls; };
    viewApi.setStackTraceLogType = [](int logType, int stackTraceType, const void*) {
        CHECK((logType == 2 || logType == 3) && stackTraceType == 0);
        ++stackTraceCalls;
    };
    TickRate(0, 0, 0, false);
    CHECK(!unityActiveFrameRateKnown);
    TickRate(0, 60, 60, false);
    TickRate(0, 0, 0, false);
    CHECK(unityActiveFrameRateKnown && unityActiveFrameRate == 60);
    TickRate(1, 8, 60, true);
    TickRate(1, 120, 120, false);
    CHECK(views[1].activeFrameRate == 120);
    TickRate(2, 120, 60, true);
    TickRate(2, 144, 144, false);
    TickRate(1, 144, 120, true);
    TickRate(1, 0, 0, false);
    TickRate(1, 30, 120, true);
    TickRate(1, 8, 120, true);
    TickRate(UNKNOWN_SESSION, 30, 30, false);
    TickRate(2, 8, 144, true);
    TickRate(2, -1, -1, false);
    TickRate(1, -1, 120, true);
    TickRate(2, 120, -1, true);
    for (int slot = 3; slot < MAX_SESSIONS; ++slot) TickRate(slot, 30, 60, true);
    CHECK(capacityCalls == 1 && stackTraceCalls == 2 && stackTraceNotices == 1 && notices == 1);

    // Preserve existing Low and Medium budgets.
    const auto keepLow = SelectHighQualityMipmapStreaming(true);
    CHECK(!keepLow.apply);
    const auto enableHigh = SelectHighQualityMipmapStreaming(false);
    CHECK(enableHigh.apply && enableHigh.active && enableHigh.budgetMb == 512.0f && enableHigh.maxLevelReduction == 1);

    viewApi.getMipmapStreamingActive = [](const void*) { return mipmapActive; };
    viewApi.setMipmapStreamingActive = [](bool active, const void*) { mipmapActive = active; ++mipmapWrites; };
    viewApi.setMipmapStreamingBudget = [](float budget, const void*) { mipmapBudget = budget; ++mipmapWrites; };
    viewApi.setMipmapStreamingMaxReduction = [](int red, const void*) { mipmapMaxReduction = red; ++mipmapWrites; };

    // High quality disables streaming. Reapply the budget and log the change once.
    mipmapActive = false;
    mipmapBudget = 0.0f;
    mipmapMaxReduction = 0;
    mipmapWrites = 0;
    TickRate(1, 120, 120, false);
    CHECK(mipmapActive && mipmapBudget == 512.0f && mipmapMaxReduction == 1 && mipmapWrites == 3 && mipmapNotices == 1);

    // Unfocused engine policy: cap unlimited/high rates without overriding lower native/user caps.
    {
        const auto d0 = SelectUnfocusedFrameRate(0, false, 0, -1);
        CHECK(!d0.apply && d0.target == 0);
        const auto hidden = SelectUnfocusedFrameRate(-1, false, 0, -1);
        CHECK(hidden.apply && hidden.target == UnfocusedHiddenFpsCap);
        const auto steadyHidden = SelectUnfocusedFrameRate(UnfocusedHiddenFpsCap, false, UnfocusedHiddenFpsCap, -1);
        CHECK(!steadyHidden.apply);
        const auto revealed = SelectUnfocusedFrameRate(UnfocusedHiddenFpsCap, true, UnfocusedHiddenFpsCap, -1);
        CHECK(revealed.apply && revealed.target == UnfocusedVisibleFpsCap);
        const auto coveredAgain = SelectUnfocusedFrameRate(UnfocusedVisibleFpsCap, false, UnfocusedVisibleFpsCap, -1);
        CHECK(coveredAgain.apply && coveredAgain.target == UnfocusedHiddenFpsCap);
        const auto nativeLower = SelectUnfocusedFrameRate(8, true, UnfocusedHiddenFpsCap, -1);
        CHECK(!nativeLower.apply && nativeLower.target == 8);
        const auto userLower = SelectUnfocusedFrameRate(15, true, 0, 15);
        CHECK(!userLower.apply && userLower.target == 15);
        const auto userLowerFromUnlimited = SelectUnfocusedFrameRate(-1, true, 0, 15);
        CHECK(userLowerFromUnlimited.apply && userLowerFromUnlimited.target == 15);
    }

    // End-to-end unfocused cap and instant foreground restore for secondary and primary views.
    TickRate(2, -1, -1, false, true, true);
    CHECK(!IsUnfocusedFrameRateCapActive());
    TickRate(UNKNOWN_SESSION, -1, UnfocusedHiddenFpsCap, true, true, false);
    CHECK(IsUnfocusedFrameRateCapActive());
    TickRate(UNKNOWN_SESSION, UnfocusedHiddenFpsCap, UnfocusedHiddenFpsCap, false, true, false);
    TickRate(UNKNOWN_SESSION, UnfocusedHiddenFpsCap, UnfocusedVisibleFpsCap, true, true, true);
    CHECK(IsUnfocusedFrameRateCapActive());
    TickRate(UNKNOWN_SESSION, UnfocusedVisibleFpsCap, UnfocusedHiddenFpsCap, true, true, false);
    TickRate(2, UnfocusedHiddenFpsCap, -1, true, true, true);
    CHECK(!IsUnfocusedFrameRateCapActive());
    TickRate(1, -1, 120, true, true, true);
    TickRate(UNKNOWN_SESSION, 120, UnfocusedVisibleFpsCap, true, true, true);
    CHECK(IsUnfocusedFrameRateCapActive());
    TickRate(0, UnfocusedVisibleFpsCap, 120, true, true, true);
    CHECK(!IsUnfocusedFrameRateCapActive());
}
