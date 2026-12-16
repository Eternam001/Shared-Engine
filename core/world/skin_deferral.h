#pragma once

#include "session_slots.h"
#include <cstddef>
#include <cstdint>

namespace shared_engine {

// Hidden secondary sessions defer fire-and-forget Animated skin rebuilds until
// the view is uncovered or focused, avoiding redundant skinning across hidden windows.
constexpr bool ShouldDeferSkinApplication(
    int slot,
    bool hasFirstFrame,
    std::uint32_t visibleMask,
    int focusedSession) noexcept {
    if (!IsSecondarySession(slot) || !hasFirstFrame) return false;
    if (slot == focusedSession) return false;
    return (visibleMask & (1u << slot)) == 0;
}

constexpr std::uint64_t SkinFlushBudgetUs(int slot, int focusedSession) noexcept {
    return (slot == focusedSession) ? 4000ULL : 1500ULL;
}

constexpr std::uint64_t SkinFlushForegroundBudgetUs(bool hasVisibleBackgroundWork) noexcept {
    return hasVisibleBackgroundWork ? 2500ULL : 4000ULL;
}

constexpr std::uint64_t SkinFlushFrameBudgetUs() noexcept {
    return 4000ULL;
}

constexpr bool CanContinueSkinFlush(
    std::size_t flushedCount,
    std::uint64_t elapsedUs,
    std::uint64_t budgetUs) noexcept {
    if (flushedCount == 0) return true;
    return elapsedUs < budgetUs;
}

// Coalesces redundant Animator2DCustomisableRenderer.SetCustomisation rebuilds
// triggered on every iteration of Animated.ApplySkinList's synchronous loop.
struct SkinCoalesceState {
    unsigned depth = 0;
    void* pendingAnimator = nullptr;

    void Enter() noexcept { ++depth; }

    // Returns a previously pending animator that must be flushed before switching.
    void* RecordSuppressed(void* animator) noexcept {
        if (!animator || depth == 0) return nullptr;
        void* previous = nullptr;
        if (pendingAnimator && pendingAnimator != animator) {
            previous = pendingAnimator;
        }
        pendingAnimator = animator;
        return previous;
    }

    // Returns the pending animator to flush when leaving the outermost ApplySkinList call.
    void* Exit() noexcept {
        if (depth == 0) return nullptr;
        --depth;
        if (depth > 0) return nullptr;
        void* animator = pendingAnimator;
        pendingAnimator = nullptr;
        return animator;
    }
};

#ifdef DOFUS_SHARED_ENGINE
bool BindSkinDeferralApi(void* gameModule);
void HandleApplyAnimatedSkins(void* animated, const void* original, const void* methodInfo);
void HandleApplySkinListStateMachine(void* stateMachine, const void* original, const void* methodInfo);
void HandleAddAnimator2DSkin(void* animator, void* skinAsset, const void* original, const void* methodInfo);
void FlushDeferredSkins(std::uint32_t visibleSessionsMask, int foregroundSession);
void ReleaseDeferredSkins(int slot);
#endif

} // namespace shared_engine
