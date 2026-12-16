#pragma once

#include <cstdint>

namespace shared_engine {

// The presenter lock protects submission and retirement. While presentEnCours
// is set, the presenting thread alone owns completion. A failed Present or
// Signal still needs a completed fence or device removal before retirement.
class D3D12Completion {
public:
    void BeginSubmission() noexcept { needsSignal_ = true; }
    bool NeedsSignal() const noexcept { return needsSignal_; }
    std::int32_t SignalResult() const noexcept { return signalResult_; }
    std::uint64_t LastSignal() const noexcept { return lastSignal_; }

    template<class Queue, class Fence>
    bool Signal(Queue& queue, Fence& fence) noexcept {
        signalResult_ = queue.Signal(&fence, lastSignal_ + 1);
        if (signalResult_ < 0) return false;
        ++lastSignal_;
        needsSignal_ = false;
        return true;
    }

    template<class Queue, class Fence>
    bool CanRelease(Queue& queue, Fence& fence) noexcept {
        const auto completed = fence.GetCompletedValue();
        if (completed == UINT64_MAX) return true;
        if (needsSignal_ && !Signal(queue, fence)) return false;
        return completed >= lastSignal_;
    }

private:
    std::uint64_t lastSignal_ = 0;
    std::int32_t signalResult_ = 0;
    bool needsSignal_ = false;
};

} // namespace shared_engine
