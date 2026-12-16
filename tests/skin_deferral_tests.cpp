#include "world/skin_deferral.h"
#include <cstdio>

namespace {

using namespace shared_engine;

int failures = 0;

void Check(bool cond, const char* expr, int line) {
    if (!cond) {
        std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
        ++failures;
    }
}

#define CHECK(x) Check((x), #x, __LINE__)

void TestDeferralDecisions() {
    // Primary session (0) and invalid slots never defer.
    CHECK(!ShouldDeferSkinApplication(0, true, 0u, 1));
    CHECK(!ShouldDeferSkinApplication(-1, true, 0u, 1));
    CHECK(!ShouldDeferSkinApplication(MAX_SESSIONS, true, 0u, 1));

    // Before first frame, never defer (startup skins must apply).
    CHECK(!ShouldDeferSkinApplication(1, false, 0u, 2));

    // Focused window never defers, even if visibleMask lags by one tick.
    CHECK(!ShouldDeferSkinApplication(2, true, 0u, 2));

    // Visible secondary window (side-by-side) never defers.
    const std::uint32_t visMask = (1u << 1) | (1u << 3);
    CHECK(!ShouldDeferSkinApplication(1, true, visMask, 3));
    CHECK(!ShouldDeferSkinApplication(3, true, visMask, 3));

    // Hidden / covered secondary windows defer.
    CHECK(ShouldDeferSkinApplication(2, true, visMask, 3));
    CHECK(ShouldDeferSkinApplication(4, true, visMask, 3));
    CHECK(ShouldDeferSkinApplication(8, true, visMask, 3));
}

void TestFlushBudgets() {
    CHECK(SkinFlushBudgetUs(2, 2) > SkinFlushBudgetUs(3, 2));
    CHECK(SkinFlushFrameBudgetUs() >= SkinFlushBudgetUs(2, 2));
    CHECK(SkinFlushForegroundBudgetUs(false) == SkinFlushFrameBudgetUs());
    CHECK(SkinFlushForegroundBudgetUs(true) < SkinFlushFrameBudgetUs());
    // Always allow at least one entity even if elapsed already exceeds budget.
    CHECK(CanContinueSkinFlush(0, 10000ULL, 4000ULL));
    CHECK(CanContinueSkinFlush(1, 3999ULL, 4000ULL));
    CHECK(!CanContinueSkinFlush(1, 4000ULL, 4000ULL));
}

void TestCoalescingState() {
    SkinCoalesceState st{};
    int a1 = 1;
    int a2 = 2;

    // Outside ApplySkinList, RecordSuppressed is a no-op.
    CHECK(st.RecordSuppressed(&a1) == nullptr);
    CHECK(st.pendingAnimator == nullptr);

    // Single ApplySkinList with multiple skins on the same animator coalesces to one flush.
    st.Enter();
    CHECK(st.RecordSuppressed(&a1) == nullptr);
    CHECK(st.RecordSuppressed(&a1) == nullptr);
    CHECK(st.RecordSuppressed(&a1) == nullptr);
    CHECK(st.Exit() == &a1);
    CHECK(st.pendingAnimator == nullptr);
    CHECK(st.depth == 0);

    // Switching animator mid-scope returns previous animator for immediate flush.
    st.Enter();
    CHECK(st.RecordSuppressed(&a1) == nullptr);
    CHECK(st.RecordSuppressed(&a2) == &a1);
    CHECK(st.Exit() == &a2);

    // Nested ApplySkinList only flushes when outermost scope exits.
    st.Enter();
    CHECK(st.RecordSuppressed(&a1) == nullptr);
    st.Enter();
    CHECK(st.RecordSuppressed(&a1) == nullptr);
    CHECK(st.Exit() == nullptr);
    CHECK(st.depth == 1);
    CHECK(st.Exit() == &a1);
    CHECK(st.depth == 0);

    // Extra Exit is safe.
    CHECK(st.Exit() == nullptr);
}

} // namespace

int main() {
    TestDeferralDecisions();
    TestFlushBudgets();
    TestCoalescingState();
    return failures == 0 ? 0 : 1;
}
