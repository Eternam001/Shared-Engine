#include "world/skin_deferral.h"
#include "presentation/view_api.h"
#include "presentation/view_state.h"
#include "sessions/layer_state.h"
#include "sessions/session_state.h"
#include "world/world_state.h"
#include "test_check.h"
#include <cstddef>
#include <set>

namespace shared_engine {

void CheckSkinDeferral() {
    struct FakeAnimated {
        void* unused;
        void* animator;
        void* look;
    };
    static int nativeMarker{}, animatorA{}, animatorB{}, animatorC{}, lookObj{};
    static FakeAnimated objA{nullptr, &animatorA, &lookObj};
    static FakeAnimated objB{nullptr, &animatorB, &lookObj};
    static FakeAnimated objC{nullptr, &animatorC, &lookObj};
    static std::set<void*> liveHandles{};
    static int calls{}, releases{}, invalidReleases{};
    static int mode = 0; // 0 = normal, 1 = close during callback, 2 = close + reopen + enqueue during callback

    struct Callback {
        static void Apply(void*, const void*) {
            ++calls;
            if (mode == 1) {
                mode = 0;
                LibereSkinsDifferes(1);
            } else if (mode == 2) {
                mode = 0;
                LibereSkinsDifferes(1);
                // Reopen and enqueue a fresh item in the new generation while the old flush is unwinding.
                masqueVisiblesCourant = 0;
                sessionPremierPlanCourant = 2;
                AppelAppliqueSkinsAnime(&objC, reinterpret_cast<const void*>(&Callback::Apply), nullptr);
            }
        }
    };

    liveHandles.clear();
    calls = releases = invalidReleases = 0;
    mode = 0;
    sessionVisuelle = 1;
    vueApiReady = apiMondePrete = true;
    apiMonde.champPointeurNatif = &nativeMarker;
    api.fieldGetValue = [](void* obj, void*, void* out) { *static_cast<void**>(out) = obj; };
    apiMonde.objetComposant = [](void* obj, const void*) { return obj; };
    apiMonde.coucheObjet = [](void*, const void*) { return CoucheSession(1); };
    vueApi.keepWeak = [](void* obj, bool) -> void* {
        CHECK(liveHandles.insert(obj).second);
        return obj;
    };
    vueApi.target = [](void* h) -> void* {
        return liveHandles.count(h) ? h : nullptr;
    };
    vueApi.release = [](void* h) {
        if (liveHandles.erase(h) != 1) ++invalidReleases;
        ++releases;
    };
    apiSkins = {};
    apiSkins.classeAnimator2D = &animatorA;
    apiSkins.animatedResolved = true;
    apiSkins.deferralReady = true;
    apiSkins.offAnimatedAnimator = offsetof(FakeAnimated, animator);
    apiSkins.offAnimatedLook = offsetof(FakeAnimated, look);
    vues[1].hasFrame = true;

    const auto enqueue = [](FakeAnimated& obj) {
        AppelAppliqueSkinsAnime(&obj, reinterpret_cast<const void*>(&Callback::Apply), nullptr);
    };

    // 1. Deduplicate hidden updates: two calls on the same hidden object produce one flush and one release.
    ActualiseSkinsDifferes(0, 2);
    enqueue(objA);
    enqueue(objA);
    CHECK(calls == 0 && liveHandles.size() == 1 && releases == 0);
    ActualiseSkinsDifferes(2, 1);
    CHECK(calls == 1 && releases == 1 && invalidReleases == 0 && liveHandles.empty());

    // 2. Reentrant LibereSkinsDifferes(1) with multiple queued items: zero double-release and remaining items freed once.
    ActualiseSkinsDifferes(0, 2);
    enqueue(objA);
    enqueue(objB);
    CHECK(liveHandles.size() == 2);
    mode = 1;
    ActualiseSkinsDifferes(2, 1);
    CHECK(calls == 2 && releases == 3 && invalidReleases == 0 && liveHandles.empty());

    // 3. Reentrant close + reopen + re-enqueue during callback: old flush aborts without consuming the new generation.
    ActualiseSkinsDifferes(0, 2);
    enqueue(objA);
    enqueue(objB);
    CHECK(liveHandles.size() == 2);
    mode = 2;
    ActualiseSkinsDifferes(2, 1);
    CHECK(calls == 3 && releases == 5 && invalidReleases == 0);
    CHECK(liveHandles.size() == 1 && liveHandles.count(&objC) == 1);

    // Flushing the new generation delivers objC cleanly.
    ActualiseSkinsDifferes(2, 1);
    CHECK(calls == 4 && releases == 6 && invalidReleases == 0 && liveHandles.empty());
    LibereSkinsDifferes(1);

    // 4. O(1) deduplication and GC address reuse: distinct enqueues do not scan the queue.
    static std::size_t targetLookups{};
    static std::size_t nextHandleId = 1;
    static std::unordered_map<void*, void*> handleToObj{};
    static std::uint64_t spinPerLookupUs = 0;
    targetLookups = 0;
    nextHandleId = 1;
    handleToObj.clear();
    spinPerLookupUs = 0;
    vueApi.keepWeak = [](void* obj, bool) -> void* {
        void* h = reinterpret_cast<void*>(static_cast<std::uintptr_t>(nextHandleId++ * 16));
        CHECK(handleToObj.emplace(h, obj).second);
        return h;
    };
    vueApi.target = [](void* h) -> void* {
        ++targetLookups;
        if (spinPerLookupUs > 0) {
            const std::uint64_t start = HorlogeTicks();
            while (EcouleUs(start) < spinPerLookupUs) {}
        }
        auto it = handleToObj.find(h);
        return (it != handleToObj.end()) ? it->second : nullptr;
    };
    vueApi.release = [](void* h) {
        if (handleToObj.erase(h) != 1) ++invalidReleases;
        ++releases;
    };

    std::array<FakeAnimated, 64> batch{};
    for (auto& item : batch) {
        item = {nullptr, &animatorA, &lookObj};
    }
    ActualiseSkinsDifferes(0, 2);
    for (auto& item : batch) {
        enqueue(item);
    }
    CHECK(targetLookups == 0 && skinsEnAttente[1].size() == batch.size());
    enqueue(batch[0]);
    CHECK(targetLookups == 1 && skinsEnAttente[1].size() == batch.size());
    // Simulate GC expiring batch[0]'s first weak handle and reusing the same address.
    const void* expiredHandle = skinsEnAttente[1].front().handle;
    handleToObj[const_cast<void*>(expiredHandle)] = nullptr;
    enqueue(batch[0]);
    CHECK(targetLookups == 2 && skinsEnAttente[1].size() == batch.size() + 1);
    LibereSkinsDifferes(1);
    CHECK(invalidReleases == 0 && handleToObj.empty());

    // 5. Expired weak handles count toward the frame budget so draining stops near 4 ms.
    ActualiseSkinsDifferes(0, 2);
    for (int i = 0; i < 12; ++i) {
        enqueue(batch[static_cast<std::size_t>(i)]);
    }
    for (auto& kv : handleToObj) {
        kv.second = nullptr;
    }
    spinPerLookupUs = 700;
    const std::uint64_t startExpired = HorlogeTicks();
    ActualiseSkinsDifferes(2, 1);
    const std::uint64_t elapsedExpiredUs = EcouleUs(startExpired);
    spinPerLookupUs = 0;
    CHECK(!skinsEnAttente[1].empty() && skinsEnAttente[1].size() < 12);
    CHECK(elapsedExpiredUs < 6500ULL);
    LibereSkinsDifferes(1);
    CHECK(invalidReleases == 0 && handleToObj.empty());

    // 6. Sustained foreground load must not starve a visible background session.
    static int fgCalls{}, bgCalls{};
    static std::array<FakeAnimated, 8> fgItems{};
    static FakeAnimated bgItem{nullptr, &animatorB, &lookObj};
    fgCalls = bgCalls = 0;
    for (auto& item : fgItems) item = {nullptr, &animatorA, &lookObj};
    vues[1].hasFrame = true;
    vues[2].hasFrame = true;
    apiMonde.coucheObjet = [](void* go, const void*) {
        return (go == &animatorB) ? CoucheSession(2) : CoucheSession(1);
    };
    struct FairnessCb {
        static void Apply(void* obj, const void*) {
            const std::uint64_t start = HorlogeTicks();
            while (EcouleUs(start) < 1200ULL) {}
            if (obj == &bgItem) ++bgCalls;
            else ++fgCalls;
        }
    };
    fnAnimatedBipz = nullptr;
    ActualiseSkinsDifferes(0, 3);
    for (auto& item : fgItems) {
        AppelAppliqueSkinsAnime(&item, reinterpret_cast<const void*>(&FairnessCb::Apply), nullptr);
    }
    AppelAppliqueSkinsAnime(&bgItem, reinterpret_cast<const void*>(&FairnessCb::Apply), nullptr);
    CHECK(skinsEnAttente[1].size() == fgItems.size() && skinsEnAttente[2].size() == 1);
    // Both slot 1 (foreground) and slot 2 (background) are visible; slot 2 must progress immediately.
    const std::uint32_t bothVisible = (1u << 1) | (1u << 2);
    ActualiseSkinsDifferes(bothVisible, 1);
    CHECK(fgCalls > 0 && bgCalls == 1);
    LibereSkinsDifferes(1);
    LibereSkinsDifferes(2);
    CHECK(invalidReleases == 0 && handleToObj.empty());
}

} // namespace shared_engine
