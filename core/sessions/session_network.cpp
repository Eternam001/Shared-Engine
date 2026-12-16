#include "session_cleanup_policy.h"
#include "session_state.h"
#include "presentation/view_state.h"
#include "sessions/ui_state.h"
#include "world/world_state.h"
#include <array>
#include <cstring>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

void HandleNetworkEvent(void* bus, void* type, void* message, void* gyg, void* gyh, const void* original) {
    int session = SessionFromVisualBus(bus);
    if (session != UNKNOWN_SESSION && api.objectGetClass(bus) != uiApi.busClass) {
        session = UNKNOWN_SESSION;
    }
    static thread_local int netGzkDepth = 0;
    const bool netSlot = GetCurrentThreadId() == mainThread && netGzkDepth == 0;
    const std::uint64_t tNet = netSlot ? PerfClock() : 0;
    if (GetCurrentThreadId() == mainThread) ++netGzkDepth;
    const auto prevVal = EnterVisualContext(session, SwitchOrigin::NetworkEvent);
    __try {
        static bool loggedSecondary = false;
        if (IsSecondarySession(session) && !loggedSecondary) {
            loggedSecondary = true;
            LogVerbose("network=event_isolated");
        }
        reinterpret_cast<void (*)(void*, void*, void*, void*, void*, const void*)>(original)(
            bus, type, message, gyg, gyh, nullptr);
    } __finally {
        LeaveVisualContext(prevVal);
        if (GetCurrentThreadId() == mainThread && netGzkDepth > 0) --netGzkDepth;
        if (netSlot) AddPerfSection(PerfSection::NetGzk, tNet);
        if (tNet && IsPerfEnabled()) {
            const char* msgName = message ? api.classGetName(api.objectGetClass(message)) : "?";
            RecordSlowPerfOperation("net_evt", session, msgName, tNet, 15);
        }
    }
}


namespace {

struct DeferredNetworkQueue {
    void* busHandle;
    bool pausedByUs;
    int startFrame;
};

std::array<DeferredNetworkQueue, MAX_SESSIONS> deferredNetworkQueues{};
int netGzkBudgetFrame = -1;
std::uint64_t frameNetGzkTicks = 0;
std::uint64_t netBudgetThresholdTicks = 0;
int netDrainCursor = 1;
bool forcedNetDrainActive = false;

void UpdateGzkNetBudget(int frameCount) {
    if (netBudgetThresholdTicks == 0) {
        LARGE_INTEGER freq{};
        QueryPerformanceFrequency(&freq);
        // Keep secondary network bursts under 2 ms/frame so group movements spread across frames
        // instead of stacking multi-session skin/entity updates in a single frame.
        netBudgetThresholdTicks = (freq.QuadPart > 0)
            ? (static_cast<std::uint64_t>(freq.QuadPart) * 2ULL / 1000ULL)
            : 20000ULL;
    }
    if (frameCount >= 0 && frameCount != netGzkBudgetFrame) {
        netGzkBudgetFrame = frameCount;
        frameNetGzkTicks = 0;
    }
}

void InvokeSafeBusResume(void* bus) {
    const bool prevForced = forcedNetDrainActive;
    forcedNetDrainActive = true;
    __try {
        uiApi.resumingNetworkBus(bus, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    forcedNetDrainActive = prevForced;
}

} // namespace


void ReleaseDeferredNetworkQueue(int s) {
    if (!IsSecondarySession(s)) return;
    auto& dif = deferredNetworkQueues[s];
    if (dif.pausedByUs) {
        dif.pausedByUs = false;
        void* bus = dif.busHandle ? viewApi.target(dif.busHandle) : nullptr;
        if (bus && uiApiReady && uiApi.busPauseCountField && bootstrapApiReady
            && api.objectGetClass(bus) == uiApi.busClass) {
            std::int32_t pauseCount = 0;
            api.fieldGetValue(bus, uiApi.busPauseCountField, &pauseCount);
            if (pauseCount > 0 && pauseCount < 64) {
                --pauseCount;
                bootstrapApi.writeField(bus, uiApi.busPauseCountField, &pauseCount);
            }
        }
    }
    if (dif.busHandle) {
        viewApi.release(dif.busHandle);
        dif.busHandle = nullptr;
    }
    dif.startFrame = -1;
}


void DrainDeferredNetworkQueues() {
    if (!uiApiReady || !uiApi.resumingNetworkBus || !worldApiReady
        || GetCurrentThreadId() != mainThread) {
        return;
    }
    const int currFrame = worldApi.frameCount ? worldApi.frameCount() : -1;
    UpdateGzkNetBudget(currFrame);
    const int focus = ForegroundWindowSession();
    int bgResumes = 0;

    auto drainOne = [&](int s, bool force) -> bool {
        auto& dif = deferredNetworkQueues[s];
        if (!dif.pausedByUs) return false;
        void* bus = dif.busHandle ? viewApi.target(dif.busHandle) : nullptr;
        if (!bus || bootstraps[s].stateObj == BootstrapState::Stopped
            || bootstraps[s].stateObj == BootstrapState::Stopping
            || api.objectGetClass(bus) != uiApi.busClass) {
            ReleaseDeferredNetworkQueue(s);
            return false;
        }
        const int age = (currFrame >= 0 && dif.startFrame >= 0) ? (currFrame - dif.startFrame) : 8;
        const NetworkDrainDecision drainDecision{
            force,
            age,
            frameNetGzkTicks >= netBudgetThresholdTicks,
            bgResumes,
        };
        if (!ShouldDrainDeferredNetworkSession(drainDecision)) {
            return false;
        }
        dif.pausedByUs = false;
        dif.startFrame = -1;
        const std::uint64_t ticksBefore = frameNetGzkTicks;
        const std::uint64_t resumeStart = PerfClock();
        const auto prevVal = EnterVisualContext(s, SwitchOrigin::NetworkStateMachine);
        __try {
            InvokeSafeBusResume(bus);
        } __finally {
            LeaveVisualContext(prevVal);
            const std::uint64_t endPos = PerfClock();
            if (currFrame >= 0 && currFrame == netGzkBudgetFrame && endPos > resumeStart) {
                const std::uint64_t elapsed = ticksBefore + (endPos - resumeStart);
                if (elapsed > frameNetGzkTicks) frameNetGzkTicks = elapsed;
            }
        }
        if (!force) ++bgResumes;
        return true;
    };

    // Drain the foreground view before applying the background budget.
    if (IsSecondarySession(focus) && deferredNetworkQueues[focus].pausedByUs) {
        drainOne(focus, true);
    }
    for (int step = 0; step < MAX_SECONDARY_SESSIONS; ++step) {
        const int s = 1 + ((netDrainCursor - 1 + step) % MAX_SECONDARY_SESSIONS);
        if (drainOne(s, false)) {
            netDrainCursor = 1 + (s % MAX_SECONDARY_SESSIONS);
        }
    }
}


void HandleGzkNetworkStateMachine(void* destTarget, SessionCall call, const void* original, const void* methodInfo) {
    if (GetCurrentThreadId() != mainThread || !uiApiReady || !destTarget) {
        reinterpret_cast<void (*)(void*, const void*)>(original)(destTarget, methodInfo);
        return;
    }
    void* bus = destTarget;
    if (call == SessionCall::NetworkStateMachineGzk10) {
        std::memcpy(&bus, static_cast<const char*>(destTarget) + 0x10, sizeof(bus));
    } else if (call == SessionCall::NetworkStateMachineGzk18) {
        std::memcpy(&bus, static_cast<const char*>(destTarget) + 0x18, sizeof(bus));
    }
    int session = SessionFromVisualBus(bus);
    if (session != UNKNOWN_SESSION && api.objectGetClass(bus) != uiApi.busClass) {
        session = UNKNOWN_SESSION;
    }
    static thread_local int netMachineDepth = 0;
    const bool netSlot = netMachineDepth == 0;
    const int currFrame = (netSlot && worldApiReady && worldApi.frameCount) ? worldApi.frameCount() : -1;
    if (netSlot) {
        UpdateGzkNetBudget(currFrame);
        // The native pause counter preserves FIFO order until a later frame drains the bus.
        // Only active background maps are eligible. Login messages are order-sensitive.
        const bool isSecondaryFlag = IsSecondarySession(session);
        const NetworkThrottleDecision decision{
            IsSecondaryWorldActive(),
            forcedNetDrainActive,
            isSecondaryFlag,
            isSecondaryFlag && worlds[session].show,
            isSecondaryFlag && sessionRenders[session].mapOwner
                && viewApi.target(sessionRenders[session].mapOwner) != nullptr,
            isSecondaryFlag && bootstraps[session].stateObj == BootstrapState::Running,
            session == ForegroundWindowSession(),
            frameNetGzkTicks >= netBudgetThresholdTicks,
        };
        if (ShouldThrottleSecondaryNetworkBurst(decision)
            && uiApi.resumingNetworkBus && uiApi.busPauseCountField && bootstrapApiReady && bus
            && (call == SessionCall::NetworkStateMachineGzk18 || call == SessionCall::NetworkStateMachineGzk10)) {
            auto& dif = deferredNetworkQueues[session];
            if (!dif.pausedByUs) {
                std::int32_t pauseCount = 0;
                api.fieldGetValue(bus, uiApi.busPauseCountField, &pauseCount);
                if (pauseCount >= 0 && pauseCount < 64) {
                    ++pauseCount;
                    bootstrapApi.writeField(bus, uiApi.busPauseCountField, &pauseCount);
                    if (!dif.busHandle || viewApi.target(dif.busHandle) != bus) {
                        if (dif.busHandle) viewApi.release(dif.busHandle);
                        dif.busHandle = viewApi.keepWeak(bus, false);
                    }
                    dif.pausedByUs = true;
                    dif.startFrame = currFrame;
                    static bool loggedSpread = false;
                    if (!loggedSpread) {
                        loggedSpread = true;
                        LogVerbose("network=packet_pacing_active");
                    }
                }
            }
        }
    }
    const std::uint64_t tNet = netSlot ? PerfClock() : 0;
    ++netMachineDepth;
    const auto prevVal = EnterVisualContext(session, SwitchOrigin::NetworkStateMachine);
    __try {
        static bool loggedSecondary = false;
        if (IsSecondarySession(session) && !loggedSecondary) {
            loggedSecondary = true;
            LogVerbose("network=bus_task_isolated");
        }
        reinterpret_cast<void (*)(void*, const void*)>(original)(destTarget, methodInfo);
    } __finally {
        LeaveVisualContext(prevVal);
        if (netMachineDepth > 0) --netMachineDepth;
        if (netSlot) {
            const std::uint64_t endPos = PerfClock();
            AddPerfSection(PerfSection::NetGzk, tNet);
            if (currFrame >= 0 && currFrame == netGzkBudgetFrame && endPos > tNet) {
                frameNetGzkTicks += (endPos - tNet);
            }
        }
    }
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
