#include "sessions/session_cleanup_policy.h"
#include "test_check.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

using shared_engine::AuthScreenFlags;
using shared_engine::CollectDictKeysMatching;
using shared_engine::DetachedKeyRetentionTracker;
using shared_engine::DictKeyLayout;
using shared_engine::NetworkDrainDecision;
using shared_engine::NetworkThrottleDecision;
using shared_engine::NormalizeAuthScreenFlags;
using shared_engine::ReloginTokenGraceTimeoutMs;
using shared_engine::ReloginTokenNativeTimeoutSec;
using shared_engine::ReloginTokenWaitGuard;
using shared_engine::ShouldContinueNetworkPacketSlice;
using shared_engine::ShouldDrainDeferredNetworkSession;
using shared_engine::ShouldThrottleSecondaryNetworkBurst;
using shared_engine::StaggeredVoidUiQueue;
using shared_engine::PendingVoidUiCall;
using shared_engine::UnusedAssetRetentionTracker;

namespace {

struct FakeVisualElement {
    void* panel = nullptr;
};

struct FakeDictEntry {
    std::int32_t hashCode = -1;
    std::int32_t next = -1;
    void* key = nullptr;
    void* value = nullptr;
};

constexpr DictKeyLayout FakeLayout{
    sizeof(FakeDictEntry),
    offsetof(FakeDictEntry, hashCode),
    offsetof(FakeDictEntry, key),
};

void CollectDictKeysTargetsOnlyClosedPanelAndIsIdempotent() {
    int panelA = 1;
    int panelB = 2;
    int panelC = 3;

    FakeVisualElement elemA1{&panelA};
    FakeVisualElement elemB1{&panelB};
    FakeVisualElement elemB2{&panelB};
    FakeVisualElement elemC1{&panelC};
    FakeVisualElement elemDetached{nullptr};
    FakeVisualElement elemDeadB{&panelB};

    std::array<FakeDictEntry, 8> entries{{
        {0x101, -1, &elemA1, nullptr},
        {0x102, -1, &elemB1, nullptr},
        {-1, 0, &elemDeadB, nullptr},       // Tombstone retaining a panel B key.
        {0x103, -1, &elemDetached, nullptr}, // Detached element outside the panel scope.
        {0x104, -1, nullptr, nullptr},
        {0x105, -1, &elemC1, nullptr},
        {0x106, -1, &elemB2, nullptr},
        {0x107, -1, &elemB1, nullptr},       // Beyond the logical count.
    }};

    std::vector<void*> removed{&elemA1}; // Seed the output to detect stale keys.
    const auto matchesClosedPanel = [&](void* key) {
        return static_cast<const FakeVisualElement*>(key)->panel == &panelB;
    };

    CollectDictKeysMatching(entries.data(), 7, FakeLayout, removed, matchesClosedPanel);
    CHECK(removed.size() == 2);
    CHECK(removed[0] == &elemB1);
    CHECK(removed[1] == &elemB2);

    // Dictionary.Remove leaves a tombstone.
    for (auto& entry : entries) {
        for (void* key : removed) {
            if (entry.hashCode >= 0 && entry.key == key) {
                entry.hashCode = -1;
                entry.key = nullptr;
            }
        }
    }

    // A second pass must preserve other panels and detached entries.
    CollectDictKeysMatching(entries.data(), 7, FakeLayout, removed, matchesClosedPanel);
    CHECK(removed.empty());

    std::vector<void*> remainingA;
    CollectDictKeysMatching(entries.data(), 7, FakeLayout, remainingA, [&](void* key) {
        return static_cast<const FakeVisualElement*>(key)->panel == &panelA;
    });
    CHECK(remainingA.size() == 1);
    CHECK(remainingA[0] == &elemA1);

    std::vector<void*> remainingC;
    CollectDictKeysMatching(entries.data(), 7, FakeLayout, remainingC, [&](void* key) {
        return static_cast<const FakeVisualElement*>(key)->panel == &panelC;
    });
    CHECK(remainingC.size() == 1);
    CHECK(remainingC[0] == &elemC1);

    std::vector<void*> remainingDetached;
    CollectDictKeysMatching(entries.data(), 7, FakeLayout, remainingDetached, [](void* key) {
        return static_cast<const FakeVisualElement*>(key)->panel == nullptr;
    });
    CHECK(remainingDetached.size() == 1);
    CHECK(remainingDetached[0] == &elemDetached);
}

void CollectDictKeysHandlesInvalidInputsSafely() {
    int panelB = 2;
    FakeVisualElement elemB{&panelB};
    FakeDictEntry entry{0x42, -1, &elemB, nullptr};
    std::vector<void*> out{&elemB};

    const auto alwaysMatch = [](void*) { return true; };

    CollectDictKeysMatching(nullptr, 1, FakeLayout, out, alwaysMatch);
    CHECK(out.empty());

    out.push_back(&elemB);
    CollectDictKeysMatching(&entry, 0, FakeLayout, out, alwaysMatch);
    CHECK(out.empty());

    out.push_back(&elemB);
    CollectDictKeysMatching(&entry, 1, DictKeyLayout{0, 0, 8}, out, alwaysMatch);
    CHECK(out.empty());

    out.push_back(&elemB);
    CollectDictKeysMatching(&entry, 1, DictKeyLayout{sizeof(FakeDictEntry), sizeof(FakeDictEntry), 0}, out, alwaysMatch);
    CHECK(out.empty());

    out.push_back(&elemB);
    CollectDictKeysMatching(&entry, 1, DictKeyLayout{sizeof(FakeDictEntry), 0, sizeof(FakeDictEntry)}, out, alwaysMatch);
    CHECK(out.empty());
}

NetworkThrottleDecision BackgroundSessionOverBudget() {
    NetworkThrottleDecision inGameBackground{};
    inGameBackground.secondaryActive = true;
    inGameBackground.forcedDrainInProgress = false;
    inGameBackground.isSecondarySession = true;
    inGameBackground.mapDisplayed = true;
    inGameBackground.hasMapRenderer = true;
    inGameBackground.sessionRunning = true;
    inGameBackground.isForegroundSession = false;
    inGameBackground.budgetExceeded = true;

    return inGameBackground;
}

void NetworkThrottleNeverDefersPreGameSessions() {
    const auto inGameBackground = BackgroundSessionOverBudget();
    CHECK(ShouldThrottleSecondaryNetworkBurst(inGameBackground));

    // No displayed map during login or selection.
    auto loginScreen = inGameBackground;
    loginScreen.mapDisplayed = false;
    CHECK(!ShouldThrottleSecondaryNetworkBurst(loginScreen));

    // The map flag can precede renderer creation.
    auto noMapRenderer = inGameBackground;
    noMapRenderer.hasMapRenderer = false;
    CHECK(!ShouldThrottleSecondaryNetworkBurst(noMapRenderer));

    auto authHandshake = inGameBackground;
    authHandshake.mapDisplayed = false;
    authHandshake.hasMapRenderer = false;
    CHECK(!ShouldThrottleSecondaryNetworkBurst(authHandshake));
}

void NetworkThrottleHonorsForegroundPrimaryAndDrainGuards() {
    const auto base = BackgroundSessionOverBudget();

    auto foreground = base;
    foreground.isForegroundSession = true;
    CHECK(!ShouldThrottleSecondaryNetworkBurst(foreground));

    auto primary = base;
    primary.isSecondarySession = false;
    CHECK(!ShouldThrottleSecondaryNetworkBurst(primary));

    auto forcedDrain = base;
    forcedDrain.forcedDrainInProgress = true;
    CHECK(!ShouldThrottleSecondaryNetworkBurst(forcedDrain));

    auto underBudget = base;
    underBudget.budgetExceeded = false;
    CHECK(!ShouldThrottleSecondaryNetworkBurst(underBudget));

    auto stopping = base;
    stopping.sessionRunning = false;
    CHECK(!ShouldThrottleSecondaryNetworkBurst(stopping));

    auto noSecondaryWorld = base;
    noSecondaryWorld.secondaryActive = false;
    CHECK(!ShouldThrottleSecondaryNetworkBurst(noSecondaryWorld));
}

void DetachedKeyTrackerRequiresContinuousGraceAndResetsOnReattach() {
    DetachedKeyRetentionTracker tracker;
    int a = 1, b = 2, c = 3, d = 4;
    std::vector<void*> expired;

    // Duplicate and null keys must leave three distinct observations.
    std::vector<void*> batch1{&a, nullptr, &b, &a, &c};
    tracker.ObserveAndSelectExpired(batch1, 60'000, 300'000, 16, expired);
    CHECK(expired.empty());
    CHECK(tracker.TrackedCount() == 3);

    // Reattaching b clears its timer.
    std::vector<void*> batch2{&a, &c, &d};
    tracker.ObserveAndSelectExpired(batch2, 180'000, 300'000, 16, expired);
    CHECK(expired.empty());
    CHECK(tracker.TrackedCount() == 3);

    // A second detachment starts a fresh grace period for b.
    std::vector<void*> batch3{&a, &b, &c, &d};
    tracker.ObserveAndSelectExpired(batch3, 300'000, 300'000, 16, expired);
    CHECK(expired.empty());
    CHECK(tracker.TrackedCount() == 4);

    // Only a and c have remained detached for the full grace period.
    std::vector<void*> batch4{&a, &b, &c, &d};
    tracker.ObserveAndSelectExpired(batch4, 360'000, 300'000, 16, expired);
    CHECK(expired.size() == 2);
    CHECK(std::binary_search(expired.begin(), expired.end(), &a));
    CHECK(std::binary_search(expired.begin(), expired.end(), &c));
    CHECK(tracker.TrackedCount() == 2);

    // Only d has expired since the previous sweep.
    std::vector<void*> batch5{&b, &d};
    tracker.ObserveAndSelectExpired(batch5, 480'000, 300'000, 1, expired);
    CHECK(expired.size() == 1 && expired[0] == &d);
    CHECK(tracker.TrackedCount() == 1);

    // The new grace period for b has elapsed.
    std::vector<void*> batch6{&b};
    tracker.ObserveAndSelectExpired(batch6, 600'000, 300'000, 16, expired);
    CHECK(expired.size() == 1 && expired[0] == &b);
    CHECK(tracker.TrackedCount() == 0);

    std::vector<void*> batch7{&a, &b};
    tracker.ObserveAndSelectExpired(batch7, 700'000, 300'000, 16, expired);
    CHECK(tracker.TrackedCount() == 2);
    tracker.Reset();
    CHECK(tracker.TrackedCount() == 0);
}

void DetachedKeyTrackerCapsEvictionsPerSweep() {
    DetachedKeyRetentionTracker tracker;
    int k1 = 1, k2 = 2, k3 = 3;
    std::vector<void*> expired;

    std::vector<void*> init{&k1, &k2, &k3};
    tracker.ObserveAndSelectExpired(init, 10'000, 60'000, 2, expired);
    CHECK(expired.empty());
    CHECK(tracker.TrackedCount() == 3);

    // The eviction limit leaves one expired key for the next sweep.
    std::vector<void*> sweep1{&k1, &k2, &k3};
    tracker.ObserveAndSelectExpired(sweep1, 70'000, 60'000, 2, expired);
    CHECK(expired.size() == 2);
    CHECK(tracker.TrackedCount() == 1);

    void* remaining = (&k1 != expired[0] && &k1 != expired[1]) ? static_cast<void*>(&k1)
        : ((&k2 != expired[0] && &k2 != expired[1]) ? static_cast<void*>(&k2) : static_cast<void*>(&k3));
    std::vector<void*> sweep2{remaining};
    tracker.ObserveAndSelectExpired(sweep2, 130'000, 60'000, 2, expired);
    CHECK(expired.size() == 1 && expired[0] == remaining);
    CHECK(tracker.TrackedCount() == 0);
}

void UnusedAssetTrackerEnforcesWarmFloorAndEvictsOldestFirst() {
    UnusedAssetRetentionTracker tracker;
    int s1 = 1, s2 = 2, s3 = 3, s4 = 4;
    std::vector<void*> expired;

    std::vector<void*> b1{&s1, &s2, nullptr, &s1};
    tracker.ObserveAndSelectExpired(b1, 4, 2, 60'000, 300'000, 10, expired);
    CHECK(expired.empty());
    CHECK(tracker.TrackedCount() == 2);

    // The second pair became unused later.
    std::vector<void*> b2{&s1, &s2, &s3, &s4};
    tracker.ObserveAndSelectExpired(b2, 4, 2, 120'000, 300'000, 10, expired);
    CHECK(expired.empty());
    CHECK(tracker.TrackedCount() == 4);

    // The warm cache minimum protects expired entries.
    std::vector<void*> b3{&s1, &s2, &s3, &s4};
    tracker.ObserveAndSelectExpired(b3, 2, 2, 360'000, 300'000, 10, expired);
    CHECK(expired.empty());
    CHECK(tracker.TrackedCount() == 4);

    // Only one entry exceeds the minimum. Either of the two oldest entries qualifies.
    std::vector<void*> b4{&s1, &s2, &s3, &s4};
    tracker.ObserveAndSelectExpired(b4, 4, 3, 420'000, 300'000, 10, expired);
    CHECK(expired.size() == 1);
    CHECK(expired[0] == &s1 || expired[0] == &s2);
    CHECK(tracker.TrackedCount() == 3);

    // The eviction limit allows only the other member of the oldest pair.
    void* firstOld = expired[0];
    void* secondOld = (firstOld == &s1) ? static_cast<void*>(&s2) : static_cast<void*>(&s1);
    std::vector<void*> b5{secondOld, &s3, &s4};
    tracker.ObserveAndSelectExpired(b5, 5, 2, 480'000, 300'000, 1, expired);
    CHECK(expired.size() == 1 && expired[0] == secondOld);
    CHECK(tracker.TrackedCount() == 2);
}

void UnusedAssetTrackerResetsTimerWhenAssetBecomesUsedAgain() {
    UnusedAssetRetentionTracker tracker;
    int s1 = 1, s2 = 2;
    std::vector<void*> expired;

    std::vector<void*> b1{&s1, &s2};
    tracker.ObserveAndSelectExpired(b1, 10, 2, 10'000, 300'000, 10, expired);
    CHECK(expired.empty());

    // Reusing s1 resets its timer while s2 continues aging.
    std::vector<void*> b2{&s2};
    tracker.ObserveAndSelectExpired(b2, 10, 2, 200'000, 300'000, 10, expired);
    CHECK(expired.empty());
    CHECK(tracker.TrackedCount() == 1);

    // Only s2 has completed its grace period.
    std::vector<void*> b3{&s1, &s2};
    tracker.ObserveAndSelectExpired(b3, 10, 2, 310'000, 300'000, 10, expired);
    CHECK(expired.size() == 1 && expired[0] == &s2);
    CHECK(tracker.TrackedCount() == 1);

    // One second before the new deadline for s1.
    std::vector<void*> b4{&s1};
    tracker.ObserveAndSelectExpired(b4, 10, 2, 609'000, 300'000, 10, expired);
    CHECK(expired.empty());

    std::vector<void*> b5{&s1};
    tracker.ObserveAndSelectExpired(b5, 10, 2, 610'000, 300'000, 10, expired);
    CHECK(expired.size() == 1 && expired[0] == &s1);
    CHECK(tracker.TrackedCount() == 0);
}

void NetworkDrainLimitsBackgroundBurstsAndPreventsStarvation() {
    // Foreground sessions bypass the budget.
    CHECK(ShouldDrainDeferredNetworkSession({true, 0, true, 3, 8}));

    // A background bus stays paused for at least one frame.
    CHECK(!ShouldDrainDeferredNetworkSession({false, 0, false, 0, 8}));

    // Under budget, several background sessions can resume in one frame.
    CHECK(ShouldDrainDeferredNetworkSession({false, 1, false, 1, 8}));

    CHECK(!ShouldDrainDeferredNetworkSession({false, 3, true, 0, 8}));
    CHECK(!ShouldDrainDeferredNetworkSession({false, 7, true, 0, 8}));

    // Over budget, only one overdue background session can resume per frame.
    CHECK(ShouldDrainDeferredNetworkSession({false, 8, true, 0, 8}));
    CHECK(!ShouldDrainDeferredNetworkSession({false, 8, true, 1, 8}));
    CHECK(!ShouldDrainDeferredNetworkSession({false, 12, true, 1, 8}));
}

void AuthScreenFlagsPromotesBlankFallbackToLoginUi() {
    // A failed relogin needs the login form.
    const AuthScreenFlags blankFallback = NormalizeAuthScreenFlags(false, false, true);
    CHECK(!blankFallback.autoConnect);
    CHECK(blankFallback.showLoginUi);
    CHECK(blankFallback.promoted);

    // Startup auto-connect keeps the background visible without a form.
    const AuthScreenFlags startupAutoConnect = NormalizeAuthScreenFlags(false, false, false);
    CHECK(!startupAutoConnect.autoConnect);
    CHECK(!startupAutoConnect.showLoginUi);
    CHECK(!startupAutoConnect.promoted);

    const AuthScreenFlags explicitLogin = NormalizeAuthScreenFlags(false, true, true);
    CHECK(!explicitLogin.autoConnect && explicitLogin.showLoginUi && !explicitLogin.promoted);

    const AuthScreenFlags autoReconnect = NormalizeAuthScreenFlags(true, true, true);
    CHECK(autoReconnect.autoConnect && autoReconnect.showLoginUi && !autoReconnect.promoted);

    const AuthScreenFlags autoOnly = NormalizeAuthScreenFlags(true, false, true);
    CHECK(autoOnly.autoConnect && !autoOnly.showLoginUi && !autoOnly.promoted);
}

void ReloginTokenWaitGuardHandlesStackToHeapMoveAndBoundedGrace() {
    ReloginTokenWaitGuard guard;
    int stackStruct = 1;
    int heapRunnerA = 2;
    int heapRunnerB = 3;

    // The initial state machine lives on the stack.
    CHECK(!guard.IsActive());
    CHECK(guard.PrepareMoveNext(&stackStruct, -1, 0.0f, 1'000) == 0.0f);
    CHECK(guard.IsActive());

    // The first yield moves the state machine to a pooled runner. A GC pause
    // must leave the original deadline intact.
    CHECK(guard.PrepareMoveNext(&heapRunnerA, 0, 2.8f, 1'751) == 0.0f);
    CHECK(guard.PrepareMoveNext(&heapRunnerA, 0, 2.9f, 1'000 + ReloginTokenGraceTimeoutMs - 1) == 0.0f);

    // The native fallback runs once the grace period expires.
    CHECK(guard.PrepareMoveNext(&heapRunnerA, 0, 0.5f, 1'000 + ReloginTokenGraceTimeoutMs)
          == ReloginTokenNativeTimeoutSec);

    guard.FinishMoveNext(&heapRunnerA, -2);
    CHECK(!guard.IsActive());

    // A pooled runner can be observed first at state 0.
    CHECK(guard.PrepareMoveNext(&heapRunnerB, 0, 2.5f, 20'000) == 0.0f);
    CHECK(guard.IsActive());
    CHECK(guard.PrepareMoveNext(&heapRunnerB, 0, 2.9f, 27'999) == 0.0f);
    CHECK(guard.PrepareMoveNext(&heapRunnerB, 0, 0.1f, 28'000) == ReloginTokenNativeTimeoutSec);
    guard.Reset();
    CHECK(!guard.IsActive());
}

using shared_engine::MapRefreshCoalescer;
using shared_engine::MapRefreshEnqueueStatus;
using shared_engine::MinimapDisplayStaggerQueue;
using shared_engine::PendingMapRefresh;
using shared_engine::PendingMinimapDisplay;
using shared_engine::ShouldPreloadAsyncUiAssetRef;
using shared_engine::ShouldSkipPrivateDeviceChangeNotification;
using shared_engine::ShouldSkipRedundantVisualAdd;

void RedundantVisualAddSkipsOnlySameParentAndPanel() {
    int parentA = 1, parentB = 2, panel1 = 3, panel2 = 4;
    CHECK(!ShouldSkipRedundantVisualAdd(nullptr, nullptr, nullptr, nullptr));
    CHECK(!ShouldSkipRedundantVisualAdd(nullptr, &parentA, &panel1, &panel1));
    CHECK(!ShouldSkipRedundantVisualAdd(&parentB, &parentA, &panel1, &panel1));
    CHECK(!ShouldSkipRedundantVisualAdd(&parentA, &parentA, &panel1, &panel2));
    CHECK(ShouldSkipRedundantVisualAdd(&parentA, &parentA, &panel1, &panel1));
    CHECK(ShouldSkipRedundantVisualAdd(&parentA, &parentA, nullptr, nullptr));
}

void MapRefreshCoalescerDeduplicatesPerTargetAndDrainsOnce() {
    MapRefreshCoalescer<2> queue;
    int mapA = 1, mapB = 2, mapC = 3;
    int fn = 4, meth = 5;
    auto targetOf = [](void* h) { return h; };
    auto makeWeak = [](void* p) { return p; };

    CHECK(queue.Enqueue(&mapA, &fn, &meth, 1, targetOf, makeWeak) == MapRefreshEnqueueStatus::Enqueued);
    CHECK(queue.Enqueue(&mapA, &fn, &meth, 1, targetOf, makeWeak) == MapRefreshEnqueueStatus::Coalesced);
    CHECK(queue.Enqueue(&mapA, &fn, &meth, 2, targetOf, makeWeak) == MapRefreshEnqueueStatus::Coalesced);
    CHECK(queue.Enqueue(&mapB, &fn, &meth, 3, targetOf, makeWeak) == MapRefreshEnqueueStatus::Enqueued);
    CHECK(queue.Enqueue(&mapC, &fn, &meth, 4, targetOf, makeWeak) == MapRefreshEnqueueStatus::Full);
    CHECK(queue.PendingCount() == 2 && queue.CoalescedCount() == 2);

    std::vector<PendingMapRefresh> drained;
    const std::size_t count = queue.Drain([&](const PendingMapRefresh& item) {
        drained.push_back(item);
    });
    CHECK(count == 2 && queue.PendingCount() == 0);
    CHECK(drained.size() == 2);
    CHECK(drained[0].weakHandle == &mapA && drained[0].session == 2);
    CHECK(drained[1].weakHandle == &mapB && drained[1].session == 3);
}

void MapRefreshSurvivesFailedRetentionAndReentrantDrain() {
    MapRefreshCoalescer<1> queue;
    int view = 0, handle = 0, function = 0, method = 0;
    unsigned allocations = 0;
    auto targetOf = [&](void* weak) { CHECK(weak == &handle); return &view; };
    auto retain = [&](void* target) -> void* {
        CHECK(target == &view);
        return ++allocations == 1 ? nullptr : &handle;
    };
    const auto schedule = [&](int session) {
        return queue.Enqueue(&view, &function, &method, session, targetOf, retain);
    };

    CHECK(schedule(1) == MapRefreshEnqueueStatus::Full);
    CHECK(queue.PendingCount() == 0 && queue.CoalescedCount() == 0);
    CHECK(schedule(1) == MapRefreshEnqueueStatus::Enqueued);
    CHECK(schedule(-1) == MapRefreshEnqueueStatus::Coalesced && allocations == 2);
    unsigned deliveries = 0;
    CHECK(queue.Drain([&](const PendingMapRefresh& item) {
        ++deliveries;
        CHECK(item.weakHandle == &handle && item.session == 1);
        CHECK(item.original == &function && item.method == &method);
        CHECK(schedule(2) == MapRefreshEnqueueStatus::Enqueued);
        CHECK(item.session == 1);
    }) == 1);
    CHECK(deliveries == 1 && queue.PendingCount() == 1 && allocations == 3);
    CHECK(queue.Drain([&](const PendingMapRefresh& item) {
        ++deliveries;
        CHECK(item.session == 2);
    }) == 1);
    CHECK(deliveries == 2 && queue.PendingCount() == 0);
    CHECK(queue.Drain([](const PendingMapRefresh&) { CHECK(false); }) == 0);
}

void PrivateDeviceChangeSkipsOnlyMainThreadPrivateAdded() {
    constexpr int kAdded = 0;
    constexpr int kRemoved = 1;
    CHECK(ShouldSkipPrivateDeviceChangeNotification(true, true, kAdded));
    CHECK(!ShouldSkipPrivateDeviceChangeNotification(false, true, kAdded));
    CHECK(!ShouldSkipPrivateDeviceChangeNotification(true, false, kAdded));
    CHECK(!ShouldSkipPrivateDeviceChangeNotification(true, true, kRemoved));
}

void AsyncUiAssetRefPreloadRequiresValidKeyAndIdleHandle() {
    CHECK(ShouldPreloadAsyncUiAssetRef(true, false));
    CHECK(!ShouldPreloadAsyncUiAssetRef(false, false));
    CHECK(!ShouldPreloadAsyncUiAssetRef(true, true));
    CHECK(!ShouldPreloadAsyncUiAssetRef(false, true));
}

void MinimapDisplayStaggerQueuePacesBackgroundAndPrioritizesFocus() {
    MinimapDisplayStaggerQueue<4> queue;
    int mapA = 1, mapB = 2, mapC = 3, fn = 4, meth = 5;
    auto targetOf = [](void* h) { return h; };
    auto makeWeak = [](void* p) { return p; };

    // Foreground never defers, and records frame 100 as the latest dispatch.
    CHECK(!queue.ShouldDefer(true, 100, 2));
    queue.RecordImmediateDispatch(100);

    // Background within the 2-frame gap defers and deduplicates per view.
    CHECK(queue.ShouldDefer(false, 100, 2));
    CHECK(queue.ShouldDefer(false, 101, 2));
    CHECK(!queue.ShouldDefer(false, 102, 2));
    CHECK(queue.Enqueue(&mapA, true, &fn, &meth, 1, targetOf, makeWeak) == MapRefreshEnqueueStatus::Enqueued);
    CHECK(queue.Enqueue(&mapA, false, &fn, &meth, 1, targetOf, makeWeak) == MapRefreshEnqueueStatus::Coalesced);
    CHECK(queue.Enqueue(&mapB, true, &fn, &meth, 2, targetOf, makeWeak) == MapRefreshEnqueueStatus::Enqueued);
    CHECK(queue.Enqueue(&mapC, true, &fn, &meth, 3, targetOf, makeWeak) == MapRefreshEnqueueStatus::Enqueued);
    CHECK(queue.PendingCount() == 3 && queue.CoalescedCount() == 1);

    // Non-focused drain respects the 2-frame gap.
    std::vector<int> drainedSessions;
    CHECK(!queue.DrainFocusedOrNextIfReady(0, 101, 2, [&](const PendingMinimapDisplay& item) {
        drainedSessions.push_back(item.session);
    }));
    CHECK(drainedSessions.empty());

    // Focusing session 2 immediately promotes it even before frame 102.
    CHECK(queue.DrainFocusedOrNextIfReady(2, 101, 2, [&](const PendingMinimapDisplay& item) {
        drainedSessions.push_back(item.session);
        CHECK(item.weakHandle == &mapB && item.flag);
    }));
    CHECK(drainedSessions.size() == 1 && drainedSessions[0] == 2 && queue.PendingCount() == 2);

    // Remaining background entries drain FIFO every 2 frames.
    CHECK(!queue.DrainFocusedOrNextIfReady(0, 102, 2, [&](const PendingMinimapDisplay&) { CHECK(false); }));
    CHECK(queue.DrainFocusedOrNextIfReady(0, 103, 2, [&](const PendingMinimapDisplay& item) {
        drainedSessions.push_back(item.session);
        CHECK(item.weakHandle == &mapA && !item.flag);
    }));
    CHECK(queue.DrainFocusedOrNextIfReady(0, 105, 2, [&](const PendingMinimapDisplay& item) {
        drainedSessions.push_back(item.session);
        CHECK(item.weakHandle == &mapC);
    }));
    CHECK(drainedSessions.size() == 3 && drainedSessions[1] == 1 && drainedSessions[2] == 3);
    CHECK(queue.PendingCount() == 0);
}

void NetworkPacketSliceEnforcesBudgetAndAllowsOverdueFirstPacket() {
    // Foreground never stops mid-drain.
    CHECK(ShouldContinueNetworkPacketSlice(true, true, 0, false));
    CHECK(ShouldContinueNetworkPacketSlice(true, true, 5, false));

    // Background drains while under budget.
    CHECK(ShouldContinueNetworkPacketSlice(false, false, 0, false));
    CHECK(ShouldContinueNetworkPacketSlice(false, false, 3, false));

    // Once over budget, background stops unless this is the first packet of an overdue session.
    CHECK(!ShouldContinueNetworkPacketSlice(false, true, 0, false));
    CHECK(ShouldContinueNetworkPacketSlice(false, true, 0, true));
    CHECK(!ShouldContinueNetworkPacketSlice(false, true, 1, true));
}

void StaggeredVoidUiQueueCoalescesAndPromotesFocus() {
    StaggeredVoidUiQueue<4> queue;
    int uiA = 1, uiB = 2, uiC = 3, fn = 4, meth = 5, arg1 = 6, arg2 = 7, arg3 = 8;
    int strongLive = 0;
    int failStrongOn = 0;
    auto targetOf = [](void* h) { return h; };
    auto makeWeak = [](void* p) { return p; };
    auto makeStrong = [&](void* p) -> void* {
        if (failStrongOn && p == &arg3) return nullptr;
        ++strongLive;
        return p;
    };
    auto releaseHandle = [&](void* h) {
        if (h == &arg1 || h == &arg2 || h == &arg3) --strongLive;
    };

    CHECK(!queue.ShouldDefer(true, 10, 2));
    queue.RecordImmediateDispatch(10);
    CHECK(queue.ShouldDefer(false, 10, 2));
    CHECK(queue.ShouldDefer(false, 11, 2));
    CHECK(!queue.ShouldDefer(false, 12, 2));

    CHECK(queue.Enqueue(&uiA, &arg1, &fn, &meth, 1, targetOf, makeWeak, makeStrong, releaseHandle)
          == MapRefreshEnqueueStatus::Enqueued);
    CHECK(strongLive == 1);
    // Coalescing replaces the retained arg handle and method info, releasing the old handle.
    CHECK(queue.Enqueue(&uiA, &arg2, &fn, &meth, 1, targetOf, makeWeak, makeStrong, releaseHandle)
          == MapRefreshEnqueueStatus::Coalesced);
    CHECK(strongLive == 1);
    CHECK(queue.Enqueue(&uiB, nullptr, &fn, &meth, 2, targetOf, makeWeak, makeStrong, releaseHandle)
          == MapRefreshEnqueueStatus::Enqueued);
    CHECK(queue.Enqueue(&uiC, &arg2, &fn, &meth, 3, targetOf, makeWeak, makeStrong, releaseHandle)
          == MapRefreshEnqueueStatus::Enqueued);
    CHECK(queue.PendingCount() == 3 && queue.CoalescedCount() == 1 && strongLive == 2);

    // If strong-handle retention fails during coalescing, drop the stale queued entry
    // before returning Full so the caller's immediate fallback stays authoritative.
    failStrongOn = 1;
    CHECK(queue.Enqueue(&uiC, &arg3, &fn, &meth, 3, targetOf, makeWeak, makeStrong, releaseHandle)
          == MapRefreshEnqueueStatus::Full);
    failStrongOn = 0;
    CHECK(queue.PendingCount() == 2 && strongLive == 1);

    std::vector<int> drained;
    CHECK(!queue.DrainFocusedOrNextIfReady(0, 11, 2, [&](const PendingVoidUiCall& item) {
        drained.push_back(item.session);
    }));
    CHECK(drained.empty());

    // Focusing session 2 immediately promotes it.
    CHECK(queue.DrainFocusedOrNextIfReady(2, 11, 2, [&](const PendingVoidUiCall& item) {
        drained.push_back(item.session);
        CHECK(item.weakHandle == &uiB && item.argHandle == nullptr);
    }));
    CHECK(drained.size() == 1 && drained[0] == 2 && queue.PendingCount() == 1);

    // Remaining background entry carries the updated arg2 handle and drains after the gap.
    CHECK(!queue.DrainFocusedOrNextIfReady(0, 12, 2, [&](const PendingVoidUiCall&) { CHECK(false); }));
    CHECK(queue.DrainFocusedOrNextIfReady(0, 13, 2, [&](const PendingVoidUiCall& item) {
        drained.push_back(item.session);
        CHECK(item.weakHandle == &uiA && item.argHandle == &arg2);
        releaseHandle(item.argHandle);
    }));
    CHECK(drained.size() == 2 && drained[1] == 1);
    CHECK(queue.PendingCount() == 0 && strongLive == 0);
}

} // namespace

int main() {
    CollectDictKeysTargetsOnlyClosedPanelAndIsIdempotent();
    CollectDictKeysHandlesInvalidInputsSafely();
    NetworkThrottleNeverDefersPreGameSessions();
    NetworkThrottleHonorsForegroundPrimaryAndDrainGuards();
    NetworkDrainLimitsBackgroundBurstsAndPreventsStarvation();
    AuthScreenFlagsPromotesBlankFallbackToLoginUi();
    ReloginTokenWaitGuardHandlesStackToHeapMoveAndBoundedGrace();
    DetachedKeyTrackerRequiresContinuousGraceAndResetsOnReattach();
    DetachedKeyTrackerCapsEvictionsPerSweep();
    UnusedAssetTrackerEnforcesWarmFloorAndEvictsOldestFirst();
    UnusedAssetTrackerResetsTimerWhenAssetBecomesUsedAgain();
    RedundantVisualAddSkipsOnlySameParentAndPanel();
    MapRefreshCoalescerDeduplicatesPerTargetAndDrainsOnce();
    MapRefreshSurvivesFailedRetentionAndReentrantDrain();
    PrivateDeviceChangeSkipsOnlyMainThreadPrivateAdded();
    AsyncUiAssetRefPreloadRequiresValidKeyAndIdleHandle();
    MinimapDisplayStaggerQueuePacesBackgroundAndPrioritizesFocus();
    NetworkPacketSliceEnforcesBudgetAndAllowsOverdueFirstPacket();
    StaggeredVoidUiQueueCoalescesAndPromotesFocus();
}
