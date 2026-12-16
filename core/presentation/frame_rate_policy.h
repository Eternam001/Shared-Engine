#pragma once

#include <optional>

namespace shared_engine {

inline constexpr int UnfocusedVisibleFpsCap = 30;
inline constexpr int UnfocusedHiddenFpsCap = 20;

struct FrameRateDecision {
    int remembered;
    bool updateActive;
    bool apply;
};

class FrameRatePolicy {
public:
    // The runtime temporarily reports 8 or 30 FPS in the background, and our
    // unfocused engine cap writes 20 or 30 FPS. Zero is transient too. A user
    // preference already stored for a view takes precedence.
    static constexpr bool CanLearn(int current) noexcept {
        return current != 8 && current != UnfocusedHiddenFpsCap
            && current != UnfocusedVisibleFpsCap && current != 0;
    }

    void Observe(int current) noexcept {
        if (!initial_ && CanLearn(current)) initial_ = current;
    }

    std::optional<int> Initial() const noexcept { return initial_; }

    FrameRateDecision Select(int current, bool switched, std::optional<int> saved,
                             std::optional<int> active) const noexcept {
        const int fallback = initial_.value_or(active.value_or(-1));
        const int preferred = saved.value_or(fallback);
        if (switched) return {preferred, true, preferred != 0 && preferred != current};
        // Only learn a new limit while the same view remains focused.
        if (CanLearn(current)) return {current, current != preferred, false};
        return {preferred, false, current != 0 && preferred != 0 && current != preferred};
    }

private:
    std::optional<int> initial_;
};

// Decide whether an FPS option sync should record the current Unity targetFrameRate
// as the session's active preference. Bulk option saves (SaveAllOptionsManager) can
// run while unfocused and must never latch our temporary 20/30 FPS background cap.
constexpr bool ShouldRecordFpsOption(int candidate, bool directChange,
                                     bool unfocusedCapActive, bool sourceFocused) noexcept {
    if (unfocusedCapActive || candidate == 0 || candidate == 8) return false;
    if (directChange) return true;
    return sourceFocused && FrameRatePolicy::CanLearn(candidate);
}

struct UnfocusedFrameRateDecision {
    int target;
    bool apply;
};

// Cap unfocused engines (especially secondary hosts in multi-engine setups and
// alt-tabbed sessions) without raising above the user's active cap or Unity's
// own lower background cap (e.g. 8 FPS).
constexpr UnfocusedFrameRateDecision SelectUnfocusedFrameRate(
    int current, bool hasVisibleView, int engineAppliedCap,
    std::optional<int> activePreference) noexcept {
    if (current == 0) return {0, false};
    int cap = hasVisibleView ? UnfocusedVisibleFpsCap : UnfocusedHiddenFpsCap;
    if (activePreference && *activePreference > 0 && *activePreference < cap) {
        cap = *activePreference;
    }
    if (current < 0 || current > cap) return {cap, true};
    if (engineAppliedCap > 0 && current == engineAppliedCap && current < cap) return {cap, true};
    return {current, false};
}

struct MipmapStreamingDecision {
    bool apply;
    bool active;
    float budgetMb;
    int maxLevelReduction;
};

inline constexpr float HighQualityMipmapBudgetMb = 512.0f;
inline constexpr int HighQualityMipmapMaxReduction = 1;

// High quality disables streaming and pins textures at mip 0. Preserve the existing
// Low and Medium budgets when streaming is already active.
constexpr MipmapStreamingDecision SelectHighQualityMipmapStreaming(bool currentlyActive) noexcept {
    if (currentlyActive) return {false, true, 0.0f, 0};
    return {true, true, HighQualityMipmapBudgetMb, HighQualityMipmapMaxReduction};
}

} // namespace shared_engine
