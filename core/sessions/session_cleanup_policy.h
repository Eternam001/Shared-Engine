#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace shared_engine {

struct DictKeyLayout {
    std::size_t stride = 0;
    std::size_t hashOffset = 0;
    std::size_t keyOffset = 0;
};

// Only live keys belong to a cleanup scope. Dictionary tombstones can retain stale keys.
template<class Match>
void CollectDictKeysMatching(
    const void* entriesBuffer,
    std::uint32_t entryCount,
    const DictKeyLayout& layout,
    std::vector<void*>& out,
    Match match) {
    out.clear();
    if (!entriesBuffer || entryCount == 0 || layout.stride == 0
        || layout.hashOffset + sizeof(std::int32_t) > layout.stride
        || layout.keyOffset + sizeof(void*) > layout.stride) {
        return;
    }
    const auto* base = static_cast<const char*>(entriesBuffer);
    for (std::uint32_t i = 0; i < entryCount; ++i) {
        const char* elem = base + static_cast<std::size_t>(i) * layout.stride;
        std::int32_t hashCode = -1;
        std::memcpy(&hashCode, elem + layout.hashOffset, sizeof(hashCode));
        if (hashCode < 0) continue;
        void* key = nullptr;
        std::memcpy(&key, elem + layout.keyOffset, sizeof(key));
        if (!key) continue;
        if (match(key)) {
            out.push_back(key);
        }
    }
}

struct DetachedKeyRecord {
    void* key = nullptr;
    std::uint64_t firstSeenMs = 0;
};

// Track detached keys without rooting managed objects. A sweep that no longer
// sees a key as detached resets its grace period.
class DetachedKeyRetentionTracker {
public:
    void ObserveAndSelectExpired(
        std::vector<void*>& detachedKeys,
        std::uint64_t nowMs,
        std::uint64_t graceMs,
        std::size_t maxEvict,
        std::vector<void*>& outExpired) {
        outExpired.clear();
        detachedKeys.erase(
            std::remove(detachedKeys.begin(), detachedKeys.end(), nullptr),
            detachedKeys.end());
        std::sort(detachedKeys.begin(), detachedKeys.end());
        detachedKeys.erase(
            std::unique(detachedKeys.begin(), detachedKeys.end()),
            detachedKeys.end());

        std::vector<DetachedKeyRecord> next;
        next.reserve(detachedKeys.size());
        std::size_t prevIdx = 0;
        for (void* key : detachedKeys) {
            while (prevIdx < records_.size() && records_[prevIdx].key < key) {
                ++prevIdx;
            }
            std::uint64_t firstSeen = nowMs;
            if (prevIdx < records_.size() && records_[prevIdx].key == key) {
                firstSeen = records_[prevIdx].firstSeenMs;
                ++prevIdx;
            }
            const bool expired = nowMs >= firstSeen && (nowMs - firstSeen) >= graceMs;
            if (expired && outExpired.size() < maxEvict) {
                outExpired.push_back(key);
            } else {
                next.push_back({key, firstSeen});
            }
        }
        records_.swap(next);
    }

    void Reset() {
        std::vector<DetachedKeyRecord>().swap(records_);
    }

    std::size_t TrackedCount() const noexcept {
        return records_.size();
    }

private:
    std::vector<DetachedKeyRecord> records_;
};

// Evict the oldest unused assets first, subject to the grace period and warm cache minimum.
class UnusedAssetRetentionTracker {
public:
    void ObserveAndSelectExpired(
        std::vector<void*>& unusedAssets,
        std::size_t totalCached,
        std::size_t keepWarmCount,
        std::uint64_t nowMs,
        std::uint64_t graceMs,
        std::size_t maxEvict,
        std::vector<void*>& outExpired) {
        outExpired.clear();
        unusedAssets.erase(
            std::remove(unusedAssets.begin(), unusedAssets.end(), nullptr),
            unusedAssets.end());
        std::sort(unusedAssets.begin(), unusedAssets.end());
        unusedAssets.erase(
            std::unique(unusedAssets.begin(), unusedAssets.end()),
            unusedAssets.end());

        std::vector<DetachedKeyRecord> next;
        next.reserve(unusedAssets.size());
        std::vector<std::size_t> eligibleIndices;
        std::size_t prevIdx = 0;
        for (void* asset : unusedAssets) {
            while (prevIdx < records_.size() && records_[prevIdx].key < asset) {
                ++prevIdx;
            }
            std::uint64_t firstSeen = nowMs;
            if (prevIdx < records_.size() && records_[prevIdx].key == asset) {
                firstSeen = records_[prevIdx].firstSeenMs;
                ++prevIdx;
            }
            const std::size_t idx = next.size();
            next.push_back({asset, firstSeen});
            if (nowMs >= firstSeen && (nowMs - firstSeen) >= graceMs) {
                eligibleIndices.push_back(idx);
            }
        }

        const std::size_t surplus = totalCached > keepWarmCount ? totalCached - keepWarmCount : 0;
        const std::size_t budget = (std::min)(surplus, maxEvict);
        if (budget > 0 && !eligibleIndices.empty()) {
            std::sort(eligibleIndices.begin(), eligibleIndices.end(),
                [&](std::size_t a, std::size_t b) {
                    if (next[a].firstSeenMs != next[b].firstSeenMs) {
                        return next[a].firstSeenMs < next[b].firstSeenMs;
                    }
                    return next[a].key < next[b].key;
                });
            const std::size_t toEvict = (std::min)(budget, eligibleIndices.size());
            outExpired.reserve(toEvict);
            for (std::size_t i = 0; i < toEvict; ++i) {
                outExpired.push_back(next[eligibleIndices[i]].key);
            }
            std::sort(outExpired.begin(), outExpired.end());
            next.erase(
                std::remove_if(next.begin(), next.end(), [&](const DetachedKeyRecord& rec) {
                    return std::binary_search(outExpired.begin(), outExpired.end(), rec.key);
                }),
                next.end());
        }

        records_.swap(next);
    }

    void Reset() {
        std::vector<DetachedKeyRecord>().swap(records_);
    }

    std::size_t TrackedCount() const noexcept {
        return records_.size();
    }

private:
    std::vector<DetachedKeyRecord> records_;
};

struct NetworkThrottleDecision {
    bool secondaryActive = false;
    bool forcedDrainInProgress = false;
    bool isSecondarySession = false;
    bool mapDisplayed = false;
    bool hasMapRenderer = false;
    bool sessionRunning = false;
    bool isForegroundSession = false;
    bool budgetExceeded = false;
};

// The auth server closes the socket after SelectedServerData. Deferring delivery
// before the map is ready can let OnDisconnected run first.
constexpr bool ShouldThrottleSecondaryNetworkBurst(const NetworkThrottleDecision& d) noexcept {
    return d.secondaryActive
        && !d.forcedDrainInProgress
        && d.isSecondarySession
        && d.mapDisplayed
        && d.hasMapRenderer
        && d.sessionRunning
        && !d.isForegroundSession
        && d.budgetExceeded;
}

struct NetworkDrainDecision {
    bool isForeground = false;
    int deferAgeFrames = 0;
    bool budgetExceeded = false;
    int backgroundResumedThisFrame = 0;
    int maxDeferFrames = 8;
};

// Foreground sessions resume immediately. Once over budget, allow one overdue
// background session per frame to prevent starvation without draining a burst.
constexpr bool ShouldDrainDeferredNetworkSession(const NetworkDrainDecision& d) noexcept {
    if (d.isForeground) return true;
    if (d.deferAgeFrames <= 0) return false;
    if (!d.budgetExceeded) return true;
    return d.backgroundResumedThisFrame == 0 && d.deferAgeFrames >= d.maxDeferFrames;
}

// Per-packet slicing guard for background network queues: drain packets one by one
// until the frame budget is exceeded, while allowing at least one packet for an
// overdue background session so no account starves during prolonged combat bursts.
constexpr bool ShouldContinueNetworkPacketSlice(
    bool isForeground,
    bool budgetExceeded,
    int packetsDispatchedThisSession,
    bool overdueAllowed) noexcept {
    if (isForeground) return true;
    if (!budgetExceeded) return true;
    return packetsDispatchedThisSession == 0 && overdueAllowed;
}

struct AuthScreenFlags {
    bool autoConnect = false;
    bool showLoginUi = false;
    bool promoted = false;
};

// Startup uses an empty background during auto-connect. A failed relogin uses
// the same flags but needs the login form so the user can recover.
constexpr AuthScreenFlags NormalizeAuthScreenFlags(
    bool autoConnect, bool showLoginUi, bool fromReloginWait) noexcept {
    if (fromReloginWait && !autoConnect && !showLoginUi) {
        return {false, true, true};
    }
    return {autoConnect, showLoginUi, false};
}

constexpr std::uint64_t ReloginTokenGraceTimeoutMs = 8000;
constexpr float ReloginTokenNativeTimeoutSec = 3.0f;

// A synchronous GC pause can inflate unscaledDeltaTime during a character switch.
// Measure elapsed time per session across UniTask's first yield, when the state
// machine moves from the stack to a pooled runner.
class ReloginTokenWaitGuard {
public:
    float PrepareMoveNext(
        const void* stateMachine,
        std::int32_t state,
        float currentElapsed,
        std::uint64_t nowMs,
        std::uint64_t graceTimeoutMs = ReloginTokenGraceTimeoutMs) noexcept {
        if (state == -1) {
            active_ = true;
            seenResumedAddress_ = false;
            activeStateMachine_ = nullptr;
            startMs_ = nowMs;
            return currentElapsed;
        }
        if (state != 0) {
            return currentElapsed;
        }
        if (!active_) {
            active_ = true;
            seenResumedAddress_ = true;
            activeStateMachine_ = stateMachine;
            startMs_ = nowMs;
            return 0.0f;
        }
        if (!seenResumedAddress_) {
            seenResumedAddress_ = true;
            activeStateMachine_ = stateMachine;
        } else if (stateMachine != activeStateMachine_) {
            activeStateMachine_ = stateMachine;
            startMs_ = nowMs;
            return 0.0f;
        }
        const std::uint64_t elapsedMs = nowMs >= startMs_ ? (nowMs - startMs_) : 0;
        return elapsedMs < graceTimeoutMs ? 0.0f : ReloginTokenNativeTimeoutSec;
    }

    void FinishMoveNext(const void* stateMachine, std::int32_t stateAfter) noexcept {
        if (!active_ || stateAfter != -2) return;
        if (!seenResumedAddress_ || stateMachine == activeStateMachine_) {
            Reset();
        }
    }

    void Reset() noexcept {
        active_ = false;
        seenResumedAddress_ = false;
        activeStateMachine_ = nullptr;
        startMs_ = 0;
    }

    bool IsActive() const noexcept {
        return active_;
    }

private:
    bool active_ = false;
    bool seenResumedAddress_ = false;
    const void* activeStateMachine_ = nullptr;
    std::uint64_t startMs_ = 0;
};

// UI Toolkit detaches and reinserts an existing child on Add. Repeating this
// for every map marker makes a refresh quadratic.
constexpr bool ShouldSkipRedundantVisualAdd(
    const void* childParent,
    const void* targetParent,
    const void* childPanel,
    const void* parentPanel) noexcept {
    return targetParent != nullptr && childParent == targetParent && childPanel == parentPanel;
}

// A burst of marker changes needs only one refresh per view per frame.
struct PendingMapRefresh {
    void* weakHandle = nullptr;
    const void* original = nullptr;
    const void* method = nullptr;
    int session = -1;
};

enum class MapRefreshEnqueueStatus { Enqueued, Coalesced, Full };

template <std::size_t Capacity>
class MapRefreshCoalescer {
public:
    template <class TargetLookup, class MakeWeak>
    MapRefreshEnqueueStatus Enqueue(
        void* target,
        const void* original,
        const void* method,
        int session,
        TargetLookup targetOf,
        MakeWeak makeWeak) noexcept {
        if (!target || !original) return MapRefreshEnqueueStatus::Full;
        for (std::size_t i = 0; i < count_; ++i) {
            if (targetOf(entries_[i].weakHandle) == target) {
                if (session >= 0) entries_[i].session = session;
                ++coalescedCount_;
                return MapRefreshEnqueueStatus::Coalesced;
            }
        }
        if (count_ >= Capacity) return MapRefreshEnqueueStatus::Full;
        void* handle = makeWeak(target);
        if (!handle) return MapRefreshEnqueueStatus::Full;
        entries_[count_++] = {handle, original, method, session};
        return MapRefreshEnqueueStatus::Enqueued;
    }

    template <class DrainFn>
    std::size_t Drain(DrainFn fn) {
        if (count_ == 0) return 0;
        std::array<PendingMapRefresh, Capacity> snapshot{};
        const std::size_t n = count_;
        for (std::size_t i = 0; i < n; ++i) snapshot[i] = entries_[i];
        count_ = 0;
        for (std::size_t i = 0; i < n; ++i) fn(snapshot[i]);
        return n;
    }

    std::size_t PendingCount() const noexcept { return count_; }
    std::uint64_t CoalescedCount() const noexcept { return coalescedCount_; }

private:
    std::array<PendingMapRefresh, Capacity> entries_{};
    std::size_t count_ = 0;
    std::uint64_t coalescedCount_ = 0;
};

// Virtual devices created for a secondary session are immediately paired exclusively
// to that session's InputUser. Broadcasting Added to every unrelated InputActionState
// causes quadratic binding re-resolution across accounts during startup.
constexpr bool ShouldSkipPrivateDeviceChangeNotification(
    bool onMainThread,
    bool addingPrivateDevice,
    int deviceChange) noexcept {
    constexpr int kInputDeviceChangeAdded = 0;
    return onMainThread && addingPrivateDevice && deviceChange == kInputDeviceChangeAdded;
}

// Only start an async AssetReference preload when the reference has a valid key
// and does not already hold a live operation handle.
constexpr bool ShouldPreloadAsyncUiAssetRef(
    bool runtimeKeyValid,
    bool operationHandleValid) noexcept {
    return runtimeKeyValid && !operationHandleValid;
}

// Stagger background minimap CartographyBannerView.Display calls across frames
// so multi-account map entries do not stack UI Toolkit VisualElement creation
// and RenderTree rebuilds on the same 2 frames. Foreground views always run immediately.
struct PendingMinimapDisplay {
    void* weakHandle = nullptr;
    const void* original = nullptr;
    const void* method = nullptr;
    int session = -1;
    bool flag = true;
    bool isBannerDisplay = false;
};

template <std::size_t Capacity>
class MinimapDisplayStaggerQueue {
public:
    bool ShouldDefer(bool isForegroundSession, std::uint64_t currentFrame, std::uint64_t minFrameGap) const noexcept {
        if (isForegroundSession) return false;
        if (count_ > 0) return true;
        return hasDispatched_ && currentFrame < lastDispatchedFrame_ + minFrameGap;
    }

    void RecordImmediateDispatch(std::uint64_t currentFrame) noexcept {
        hasDispatched_ = true;
        lastDispatchedFrame_ = currentFrame;
    }

    template <class TargetLookup, class MakeWeak>
    MapRefreshEnqueueStatus Enqueue(
        void* target,
        bool flag,
        const void* original,
        const void* method,
        int session,
        TargetLookup targetOf,
        MakeWeak makeWeak,
        bool isBannerDisplay = false) noexcept {
        if (!target || !original) return MapRefreshEnqueueStatus::Full;
        for (std::size_t i = 0; i < count_; ++i) {
            if (targetOf(entries_[i].weakHandle) == target && entries_[i].isBannerDisplay == isBannerDisplay) {
                entries_[i].flag = flag;
                if (session >= 0) entries_[i].session = session;
                ++coalescedCount_;
                return MapRefreshEnqueueStatus::Coalesced;
            }
        }
        if (count_ >= Capacity) return MapRefreshEnqueueStatus::Full;
        void* handle = makeWeak(target);
        if (!handle) return MapRefreshEnqueueStatus::Full;
        entries_[count_++] = {handle, original, method, session, flag, isBannerDisplay};
        return MapRefreshEnqueueStatus::Enqueued;
    }

    template <class DrainFn>
    bool DrainFocusedOrNextIfReady(
        int focusedSession,
        std::uint64_t currentFrame,
        std::uint64_t minFrameGap,
        DrainFn fn) {
        if (count_ == 0) return false;
        std::size_t pick = count_;
        if (focusedSession >= 0) {
            for (std::size_t i = 0; i < count_; ++i) {
                if (entries_[i].session == focusedSession) {
                    pick = i;
                    break;
                }
            }
        }
        if (pick == count_) {
            if (hasDispatched_ && currentFrame < lastDispatchedFrame_ + minFrameGap) {
                return false;
            }
            pick = 0;
        }
        const PendingMinimapDisplay item = entries_[pick];
        for (std::size_t i = pick + 1; i < count_; ++i) {
            entries_[i - 1] = entries_[i];
        }
        --count_;
        hasDispatched_ = true;
        lastDispatchedFrame_ = currentFrame;
        fn(item);
        return true;
    }

    std::size_t PendingCount() const noexcept { return count_; }
    std::uint64_t CoalescedCount() const noexcept { return coalescedCount_; }

private:
    std::array<PendingMinimapDisplay, Capacity> entries_{};
    std::size_t count_ = 0;
    std::uint64_t lastDispatchedFrame_ = 0;
    bool hasDispatched_ = false;
    std::uint64_t coalescedCount_ = 0;
};

// Coalesce and stagger UI rebuilds taking (this, optional managed arg) such as
// PartyDisplayUi.UpdateGrid across frames for background sessions while running
// foreground views immediately. The optional argument is retained via a strong
// GC handle so it stays valid across frame boundaries.
struct PendingVoidUiCall {
    void* weakHandle = nullptr;
    void* argHandle = nullptr;
    const void* original = nullptr;
    const void* method = nullptr;
    int session = -1;
};

template <std::size_t Capacity>
class StaggeredVoidUiQueue {
public:
    bool ShouldDefer(bool isForegroundSession, std::uint64_t currentFrame, std::uint64_t minFrameGap) const noexcept {
        if (isForegroundSession) return false;
        if (count_ > 0) return true;
        return hasDispatched_ && currentFrame < lastDispatchedFrame_ + minFrameGap;
    }

    void RecordImmediateDispatch(std::uint64_t currentFrame) noexcept {
        hasDispatched_ = true;
        lastDispatchedFrame_ = currentFrame;
    }

    template <class TargetLookup, class MakeWeak, class MakeStrong, class ReleaseHandle>
    MapRefreshEnqueueStatus Enqueue(
        void* target,
        void* arg,
        const void* original,
        const void* method,
        int session,
        TargetLookup targetOf,
        MakeWeak makeWeak,
        MakeStrong makeStrong,
        ReleaseHandle releaseHandle) noexcept {
        if (!target || !original) return MapRefreshEnqueueStatus::Full;
        for (std::size_t i = 0; i < count_; ++i) {
            if (targetOf(entries_[i].weakHandle) == target) {
                void* newArgHandle = nullptr;
                if (arg) {
                    newArgHandle = makeStrong(arg);
                    if (!newArgHandle) {
                        // Drop the older queued entry before returning Full so the
                        // caller's immediate fallback is not overwritten by stale data.
                        if (entries_[i].argHandle) releaseHandle(entries_[i].argHandle);
                        if (entries_[i].weakHandle) releaseHandle(entries_[i].weakHandle);
                        for (std::size_t j = i + 1; j < count_; ++j) {
                            entries_[j - 1] = entries_[j];
                        }
                        --count_;
                        return MapRefreshEnqueueStatus::Full;
                    }
                }
                if (entries_[i].argHandle) releaseHandle(entries_[i].argHandle);
                entries_[i].argHandle = newArgHandle;
                entries_[i].original = original;
                entries_[i].method = method;
                if (session >= 0) entries_[i].session = session;
                ++coalescedCount_;
                return MapRefreshEnqueueStatus::Coalesced;
            }
        }
        if (count_ >= Capacity) return MapRefreshEnqueueStatus::Full;
        void* argHandle = nullptr;
        if (arg) {
            argHandle = makeStrong(arg);
            if (!argHandle) return MapRefreshEnqueueStatus::Full;
        }
        void* handle = makeWeak(target);
        if (!handle) {
            if (argHandle) releaseHandle(argHandle);
            return MapRefreshEnqueueStatus::Full;
        }
        entries_[count_++] = {handle, argHandle, original, method, session};
        return MapRefreshEnqueueStatus::Enqueued;
    }

    template <class DrainFn>
    bool DrainFocusedOrNextIfReady(
        int focusedSession,
        std::uint64_t currentFrame,
        std::uint64_t minFrameGap,
        DrainFn fn) {
        if (count_ == 0) return false;
        std::size_t pick = count_;
        if (focusedSession >= 0) {
            for (std::size_t i = 0; i < count_; ++i) {
                if (entries_[i].session == focusedSession) {
                    pick = i;
                    break;
                }
            }
        }
        if (pick == count_) {
            if (hasDispatched_ && currentFrame < lastDispatchedFrame_ + minFrameGap) {
                return false;
            }
            pick = 0;
        }
        const PendingVoidUiCall item = entries_[pick];
        for (std::size_t i = pick + 1; i < count_; ++i) {
            entries_[i - 1] = entries_[i];
        }
        --count_;
        hasDispatched_ = true;
        lastDispatchedFrame_ = currentFrame;
        fn(item);
        return true;
    }

    std::size_t PendingCount() const noexcept { return count_; }
    std::uint64_t CoalescedCount() const noexcept { return coalescedCount_; }

private:
    std::array<PendingVoidUiCall, Capacity> entries_{};
    std::size_t count_ = 0;
    std::uint64_t lastDispatchedFrame_ = 0;
    bool hasDispatched_ = false;
    std::uint64_t coalescedCount_ = 0;
};

} // namespace shared_engine
