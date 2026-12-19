#include "session_cleanup_policy.h"
#include "session_state.h"
#include "presentation/view_state.h"
#include "sessions/ui_state.h"
#include "world/world_state.h"
#include <array>
#include <cstring>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

namespace {

using FnNetworkEventOriginal = void (*)(void*, void*, void*, void*, void*, const void*);
FnNetworkEventOriginal fnNetworkEventOriginal = nullptr;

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
        // Keep secondary network bursts under 2 ms/frame so group movements and combat turns
        // spread across frames instead of stacking multi-session updates in a single frame.
        netBudgetThresholdTicks = (freq.QuadPart > 0)
            ? (static_cast<std::uint64_t>(freq.QuadPart) * 2ULL / 1000ULL)
            : 20000ULL;
    }
    if (frameCount >= 0 && frameCount != netGzkBudgetFrame) {
        netGzkBudgetFrame = frameCount;
        frameNetGzkTicks = 0;
    }
}

void RecordNetBudgetTicks(int frameCount, std::uint64_t startTicks, std::uint64_t endTicks) {
    if (frameCount >= 0 && frameCount == netGzkBudgetFrame && endTicks > startTicks) {
        frameNetGzkTicks += (endTicks - startTicks);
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

bool CanSliceNetworkQueue(void* bus) {
    return bus != nullptr
        && fnNetworkEventOriginal != nullptr
        && uiApiReady && pointerApiReady && bootstrapApiReady
        && uiApi.busPauseCountField != nullptr
        && uiApi.busQueueField != nullptr
        && uiApi.busQueueSizeField != nullptr
        && uiApi.busQueueDequeueMethod != nullptr;
}

std::int32_t ReadBusQueueSize(void* bus, void*& outQueue) {
    outQueue = nullptr;
    if (!bus || !uiApi.busQueueField || !uiApi.busQueueSizeField) return 0;
    api.fieldGetValue(bus, uiApi.busQueueField, &outQueue);
    if (!outQueue) return 0;
    std::int32_t size = 0;
    api.fieldGetValue(outQueue, uiApi.busQueueSizeField, &size);
    return size;
}

std::int32_t ReadBusPauseCount(void* bus) {
    std::int32_t pauseCount = 0;
    if (bus && uiApi.busPauseCountField) {
        api.fieldGetValue(bus, uiApi.busPauseCountField, &pauseCount);
    }
    return pauseCount;
}

void WriteBusPauseCount(void* bus, std::int32_t pauseCount) {
    if (bus && uiApi.busPauseCountField && bootstrapApiReady) {
        bootstrapApi.writeField(bus, uiApi.busPauseCountField, &pauseCount);
    }
}

void ClearDeferredQueueState(DeferredNetworkQueue& dif) {
    dif.pausedByUs = false;
    dif.startFrame = -1;
    if (dif.busHandle) {
        viewApi.release(dif.busHandle);
        dif.busHandle = nullptr;
    }
}

// Drain a paused background bus one FIFO packet at a time until the frame budget is reached.
// Keeping pauseCount == 1 while slicing preserves strict FIFO order for concurrent enqueues
// and lets Dofus's own Pause() calls take effect immediately (pauseCount > 1).
bool DrainOneBackgroundBusSlice(int s, void* bus, int currFrame, bool overdueAllowed) {
    auto& dif = deferredNetworkQueues[s];
    const std::int32_t initialPause = ReadBusPauseCount(bus);
    if (initialPause <= 0) {
        ClearDeferredQueueState(dif);
        return false;
    }
    if (initialPause > 1) {
        // Dofus itself also paused this bus; release only our own hold and let Dofus resume it later.
        WriteBusPauseCount(bus, initialPause - 1);
        ClearDeferredQueueState(dif);
        return false;
    }

    void* queue = nullptr;
    std::int32_t queueSize = ReadBusQueueSize(bus, queue);
    if (queueSize <= 0) {
        ClearDeferredQueueState(dif);
        const auto prevVal = EnterVisualContext(s, SwitchOrigin::NetworkStateMachine);
        __try {
            InvokeSafeBusResume(bus);
        } __finally {
            LeaveVisualContext(prevVal);
        }
        return false;
    }

    int dispatched = 0;
    const auto prevVal = EnterVisualContext(s, SwitchOrigin::NetworkStateMachine);
    __try {
        while (queueSize > 0
               && ShouldContinueNetworkPacketSlice(false, frameNetGzkTicks >= netBudgetThresholdTicks,
                                                   dispatched, overdueAllowed)) {
            if (ReadBusPauseCount(bus) != 1) break;
            void* exc = nullptr;
            void* item = pointerApi.invoke(uiApi.busQueueDequeueMethod, queue, nullptr, &exc);
            if (exc || !item) break;

            // gzm.gzl layout verified in GameAssembly (SendNetworkMessageToClient / PrepareProcessEnqueued):
            // +0x10 = Type, +0x18 = IMessage, +0x20 = gyi (5th arg), +0x28 = gyj (4th arg).
            void* type = nullptr;
            void* message = nullptr;
            void* gyi = nullptr;
            void* gyj = nullptr;
            std::memcpy(&type, static_cast<const char*>(item) + 0x10, sizeof(type));
            std::memcpy(&message, static_cast<const char*>(item) + 0x18, sizeof(message));
            std::memcpy(&gyi, static_cast<const char*>(item) + 0x20, sizeof(gyi));
            std::memcpy(&gyj, static_cast<const char*>(item) + 0x28, sizeof(gyj));

            const std::uint64_t pktStart = PerfClock();
            __try {
                fnNetworkEventOriginal(bus, type, message, gyj, gyi, nullptr);
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                static bool loggedException = false;
                if (!loggedException) {
                    loggedException = true;
                    Log("network=slice_packet_exception");
                }
            }
            const std::uint64_t pktEnd = PerfClock();
            AddPerfSection(PerfSection::NetGzk, pktStart);
            RecordNetBudgetTicks(currFrame, pktStart, pktEnd);
            if (IsPerfEnabled()) {
                const char* msgName = message ? api.classGetName(api.objectGetClass(message)) : "?";
                RecordSlowPerfOperation("net_evt", s, msgName, pktStart, 15);
            }

            ++dispatched;
            if (ReadBusPauseCount(bus) != 1) break;
            queueSize = ReadBusQueueSize(bus, queue);
        }
    } __finally {
        LeaveVisualContext(prevVal);
    }

    const std::int32_t finalPause = ReadBusPauseCount(bus);
    queueSize = ReadBusQueueSize(bus, queue);
    if (finalPause == 1 && queueSize <= 0) {
        ClearDeferredQueueState(dif);
        const auto prevValResume = EnterVisualContext(s, SwitchOrigin::NetworkStateMachine);
        __try {
            InvokeSafeBusResume(bus);
        } __finally {
            LeaveVisualContext(prevValResume);
        }
    } else if (finalPause > 1) {
        WriteBusPauseCount(bus, finalPause - 1);
        ClearDeferredQueueState(dif);
    } else if (finalPause <= 0) {
        ClearDeferredQueueState(dif);
    } else if (dispatched > 0) {
        dif.startFrame = currFrame;
        static bool loggedSliced = false;
        if (!loggedSliced) {
            loggedSliced = true;
            LogVerbose("network=packet_slicing_active");
        }
    }
    return dispatched > 0;
}

} // namespace


void HandleNetworkEvent(void* bus, void* type, void* message, void* gyg, void* gyh, const void* original) {
    if (!fnNetworkEventOriginal && original) {
        fnNetworkEventOriginal = reinterpret_cast<FnNetworkEventOriginal>(original);
    }
    int session = SessionFromVisualBus(bus);
    if (session != UNKNOWN_SESSION && api.objectGetClass(bus) != uiApi.busClass) {
        session = UNKNOWN_SESSION;
    }
    static thread_local int netGzkDepth = 0;
    const bool netSlot = GetCurrentThreadId() == mainThread && netGzkDepth == 0;
    const int currFrame = (netSlot && worldApiReady && worldApi.frameCount) ? worldApi.frameCount() : -1;
    if (netSlot) UpdateGzkNetBudget(currFrame);
    const std::uint64_t tNet = netSlot ? PerfClock() : 0;
    if (GetCurrentThreadId() == mainThread) ++netGzkDepth;
    const auto prevVal = EnterVisualContext(session, SwitchOrigin::NetworkEvent);
    __try {
        static bool loggedSecondary = false;
        if (IsSecondarySession(session) && !loggedSecondary) {
            loggedSecondary = true;
            LogVerbose("network=event_isolated");
        }
        reinterpret_cast<FnNetworkEventOriginal>(original)(bus, type, message, gyg, gyh, nullptr);
    } __finally {
        LeaveVisualContext(prevVal);
        if (GetCurrentThreadId() == mainThread && netGzkDepth > 0) --netGzkDepth;
        if (netSlot) {
            const std::uint64_t endPos = PerfClock();
            AddPerfSection(PerfSection::NetGzk, tNet);
            RecordNetBudgetTicks(currFrame, tNet, endPos);
        }
        if (tNet && IsPerfEnabled()) {
            const char* msgName = message ? api.classGetName(api.objectGetClass(message)) : "?";
            RecordSlowPerfOperation("net_evt", session, msgName, tNet, 15);
        }
    }
}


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
        if (!force && CanSliceNetworkQueue(bus)) {
            const bool overdueAllowed = bgResumes == 0 && age >= drainDecision.maxDeferFrames;
            const bool didWork = DrainOneBackgroundBusSlice(s, bus, currFrame, overdueAllowed);
            if (didWork) ++bgResumes;
            return didWork;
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
        const bool eligibleBackground = IsSecondaryWorldActive()
            && !forcedNetDrainActive
            && isSecondaryFlag
            && worlds[session].show
            && sessionRenders[session].mapOwner
            && viewApi.target(sessionRenders[session].mapOwner) != nullptr
            && bootstraps[session].stateObj == BootstrapState::Running
            && session != ForegroundWindowSession();

        // Intercept synchronous multi-packet queue drains on background sessions (e.g. after Dofus
        // ends its own Pause/Resume during combat or map transitions) and slice them across frames.
        if (call == SessionCall::ProcessGzkNetworkQueue
            && eligibleBackground
            && CanSliceNetworkQueue(bus)
            && uiApi.busIsProcessingField) {
            void* queue = nullptr;
            const std::int32_t queueSize = ReadBusQueueSize(bus, queue);
            const std::int32_t pauseCount = ReadBusPauseCount(bus);
            if (pauseCount <= 0 && queueSize > 1) {
                auto& dif = deferredNetworkQueues[session];
                if (dif.pausedByUs && dif.busHandle && viewApi.target(dif.busHandle) != bus) {
                    ReleaseDeferredNetworkQueue(session);
                }
                if (!dif.busHandle || viewApi.target(dif.busHandle) != bus) {
                    void* newHandle = viewApi.keepWeak(bus, false);
                    if (newHandle) {
                        if (dif.busHandle) viewApi.release(dif.busHandle);
                        dif.busHandle = newHandle;
                    }
                }
                if (dif.busHandle && viewApi.target(dif.busHandle) == bus) {
                    // Always re-acquire our pause hold when pauseCount <= 0 (even if pausedByUs
                    // was stale from an external reset) so we never skip the original drain.
                    std::uint8_t zeroFlag = 0;
                    bootstrapApi.writeField(bus, uiApi.busIsProcessingField, &zeroFlag);
                    WriteBusPauseCount(bus, 1);
                    dif.pausedByUs = true;
                    dif.startFrame = currFrame;
                    if (frameNetGzkTicks < netBudgetThresholdTicks) {
                        ++netMachineDepth;
                        __try {
                            DrainOneBackgroundBusSlice(session, bus, currFrame, false);
                        } __finally {
                            if (netMachineDepth > 0) --netMachineDepth;
                        }
                    }
                    return;
                }
            }
        }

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
            RecordNetBudgetTicks(currFrame, tNet, endPos);
        }
    }
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
