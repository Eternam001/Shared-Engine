#include "presentation/renderers/d3d12_completion.h"
#include "test_check.h"

namespace {

struct Fence {
    std::uint64_t completed = 0;
    std::uint64_t GetCompletedValue() const { return completed; }
};

struct Queue {
    bool available = true;
    std::uint64_t target = 0;
    int Signal(Fence*, std::uint64_t value) {
        if (!available) return -73;
        target = value;
        return 0;
    }
};

} // namespace

int main() {
    shared_engine::D3D12Completion completion;
    Queue queue;
    Fence fence;
    CHECK(completion.CanRelease(queue, fence));
    for (unsigned frame = 1; frame <= 3; ++frame) {
        completion.BeginSubmission();
        CHECK(completion.Signal(queue, fence));
        CHECK(completion.LastSignal() == frame);
    }
    fence.completed = 2;
    for (int attempt = 0; attempt < 1000; ++attempt) CHECK(!completion.CanRelease(queue, fence));
    CHECK(queue.target == 3);
    fence.completed = 3;
    CHECK(completion.CanRelease(queue, fence));

    completion.BeginSubmission();
    queue.available = false;
    CHECK(!completion.Signal(queue, fence));
    CHECK(completion.NeedsSignal() && completion.SignalResult() == -73);
    CHECK(!completion.CanRelease(queue, fence));
    CHECK(completion.LastSignal() == 3);
    queue.available = true;
    CHECK(!completion.CanRelease(queue, fence));
    CHECK(queue.target == 4);
    CHECK(!completion.NeedsSignal() && completion.SignalResult() == 0);
    fence.completed = 4;
    CHECK(completion.CanRelease(queue, fence));

    // Work submitted just before an interrupted Present has no signal yet.
    completion.BeginSubmission();
    CHECK(!completion.CanRelease(queue, fence));
    CHECK(queue.target == 5);
    fence.completed = UINT64_MAX;
    CHECK(completion.CanRelease(queue, fence));
}
