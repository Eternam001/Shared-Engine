#include "presentation/view_state.h"
#include "d3d12_presenter.h"
#include "d3d12_completion.h"
#include "d3d12_diagnostics.h"
#include "runtime/perf_telemetry.h"
#include "presentation/presentation_extent.h"
#include <algorithm>
#include <cstdio>
#include <d3d12.h>
#include <d3d12sdklayers.h>
#include <dxgi1_5.h>
#include <utility>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

namespace {

constexpr UINT NB_BUFFERS_D3D12 = 3;
std::atomic<bool> deviceLost{false};
static_assert(MAX_SESSIONS <= 16);

struct D3D12Presenter {
    ID3D12Device* device;
    IDXGIAdapter3* adapter;
    ID3D12DebugCommandQueue* debugQueue;
    // Slot numbers survive window recreation. Event generations must not.
    unsigned generation = 1;
    bool retiringSource = false;
    ID3D12CommandQueue* cmdQueue;
    IDXGISwapChain3* swapChain;
    ID3D12DescriptorHeap* rtvHeap;
    ID3D12DescriptorHeap* srvHeap;
    ID3D12RootSignature* rootSignature;
    ID3D12PipelineState* pso;
    std::array<ID3D12Resource*, NB_BUFFERS_D3D12> backBuffers;
    std::array<ID3D12CommandAllocator*, NB_BUFFERS_D3D12> cmdAllocators;
    std::array<UINT64, NB_BUFFERS_D3D12> fenceValues;
    ID3D12GraphicsCommandList* commandList;
    ID3D12Fence* fence;
    D3D12Completion completion;
    HANDLE latencyWaitable;
    ULONGLONG latencyWaitStart;
    std::atomic<bool> releasePending{false};
    UINT rtvStep;
    UINT swapWidth;
    UINT swapHeight;
    UINT sourceWidth;
    UINT sourceHeight;
    UINT swapChainFlags;
    bool allowTearing;
    bool allowDoNotWait;
    ID3D12Resource* lastSource;
    std::atomic<bool> isActiveFlag{false};
    std::atomic<bool> failedFlag{false};
    std::atomic<ID3D12Resource*> sourceResource{nullptr};
    SharedPresentationExtent targetExtent;
    std::atomic<std::uint64_t> presentedImageCount{0};
    HANDLE threadPresent;
    HANDLE eventPresent;
    HANDLE removalEvent;
    HANDLE presentDoneEvent;
    std::atomic<bool> stopPresent{false};
    std::atomic<bool> presentEnCours{false};
    UINT activePresentIdx;
    std::uint64_t renderTicksEnCours;
    int session;
    HWND deferredWindow;
};

std::array<SRWLOCK, MAX_SESSIONS> d3d12PresenterLocks = [] {
    std::array<SRWLOCK, MAX_SESSIONS> locks{};
    for (auto& lock : locks) InitializeSRWLock(&lock);
    return locks;
}();
std::array<D3D12Presenter, MAX_SESSIONS> d3d12Presenters{};

// Only the Unity main thread owns managed handles, including deferred destruction.
struct RetiredTargets { void* current; void* replaced; };
std::array<RetiredTargets, MAX_SESSIONS> retiredTargets{};

void DrainRetiredTargets(int s) {
    if (d3d12Presenters[s].releasePending.load(std::memory_order_acquire)) return;
    auto targets = std::exchange(retiredTargets[s], RetiredTargets{});
    for (void* handle : {targets.current, targets.replaced}) {
        if (!handle) continue;
        void* texture = viewApi.target(handle);
        if (texture && viewApi.isAlive(texture, nullptr)) viewApi.destroyObject(texture, nullptr);
        viewApi.release(handle);
    }
}

void AdvanceGeneration(D3D12Presenter& d) {
    d.generation = d.generation == 0x07ffffffu ? 1u : d.generation + 1;
}

void SampleBudget(IDXGIAdapter3* adapter) {
    if (!adapter) return;
    static ULONGLONG next = 0; // Main thread, once per host.
    const auto now = GetTickCount64();
    if (now < next) return;
    next = now + 5000;
    DXGI_QUERY_VIDEO_MEMORY_INFO local{}, shared{};
    const HRESULT a = adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local);
    const HRESULT b = adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &shared);
    gpu_trace::Store(gpu_trace::memory,
        "gpu_memory ms=%llu local_hr=0x%08lx usage_mib=%llu budget_mib=%llu nonlocal_hr=0x%08lx shared_mib=%llu shared_budget_mib=%llu",
        now, static_cast<unsigned long>(a), local.CurrentUsage >> 20, local.Budget >> 20,
        static_cast<unsigned long>(b), shared.CurrentUsage >> 20, shared.Budget >> 20);
}

void RecordRemoval(ID3D12Device* device, HRESULT reason) {
    if (deviceLost.exchange(true)) return;
    gpu_trace::Store(gpu_trace::removal, "gpu_removed reason=0x%08lx", static_cast<unsigned long>(reason));
    if (!device) return;
    ID3D12DeviceRemovedExtendedData* dred = nullptr;
    if (FAILED(device->QueryInterface(IID_PPV_ARGS(&dred))) || !dred) return;
    D3D12_DRED_AUTO_BREADCRUMBS_OUTPUT crumbs{};
    D3D12_DRED_PAGE_FAULT_OUTPUT fault{};
    const HRESULT bc = dred->GetAutoBreadcrumbsOutput(&crumbs);
    const HRESULT pf = dred->GetPageFaultAllocationOutput(&fault);
    // Bounded even on a large Unity workload. Do not copy object names or addresses.
    UINT pending = 0, completed = 0, total = 0, op = UINT_MAX;
    auto* node = SUCCEEDED(bc) ? crumbs.pHeadAutoBreadcrumbNode : nullptr;
    for (unsigned i = 0; node && i < 256; ++i, node = node->pNext) {
        if (!node->pLastBreadcrumbValue || *node->pLastBreadcrumbValue >= node->BreadcrumbCount) continue;
        if (++pending != 1) continue;
        completed = *node->pLastBreadcrumbValue;
        total = node->BreadcrumbCount;
        if (node->pCommandHistory && completed < total) op = node->pCommandHistory[completed];
    }
    gpu_trace::Store(gpu_trace::removal,
        "gpu_removed reason=0x%08lx breadcrumbs_hr=0x%08lx pending=%u done=%u total=%u next_op=%u fault_hr=0x%08lx page_fault=%d recently_freed=%d",
        static_cast<unsigned long>(reason), static_cast<unsigned long>(bc), pending, completed, total, op,
        static_cast<unsigned long>(pf), fault.PageFaultVA != 0, fault.pHeadRecentFreedAllocationNode != nullptr);
    dred->Release();
}

void RecordFrame(const D3D12Presenter& d, const char* phase, UINT idx, UINT64 completed, HRESULT hr) {
    if (!IsSecondarySession(d.session)) return;
    gpu_trace::Store(gpu_trace::frames[d.session],
        "gpu_frame ms=%llu slot=%d phase=%s idx=%u size=%ux%u source=%ux%u fence=%llu completed=%llu unsignaled=%d hr=0x%08lx",
        GetTickCount64(), d.session, phase, idx, d.swapWidth, d.swapHeight, d.sourceWidth, d.sourceHeight,
        d.completion.LastSignal(), completed, d.completion.NeedsSignal(), static_cast<unsigned long>(hr));
}

// Fullscreen DXBC shaders (vs_5_0, ps_5_0) copy Unity's bottom-up texture to the swap chain.
constexpr std::uint8_t VS_DXBC[] = {
    0x44, 0x58, 0x42, 0x43, 0x62, 0x8f, 0x0d, 0x1f, 0x21, 0x9d, 0xbf, 0x73, 0x54, 0x19, 0x74, 0x40,
    0xb1, 0xab, 0x96, 0x72, 0x01, 0x00, 0x00, 0x00, 0xd8, 0x02, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00,
    0x34, 0x00, 0x00, 0x00, 0xa0, 0x00, 0x00, 0x00, 0xd4, 0x00, 0x00, 0x00, 0x2c, 0x01, 0x00, 0x00,
    0x3c, 0x02, 0x00, 0x00, 0x52, 0x44, 0x45, 0x46, 0x64, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x3c, 0x00, 0x00, 0x00, 0x00, 0x05, 0xfe, 0xff,
    0x00, 0x81, 0x00, 0x00, 0x3c, 0x00, 0x00, 0x00, 0x52, 0x44, 0x31, 0x31, 0x3c, 0x00, 0x00, 0x00,
    0x18, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x24, 0x00, 0x00, 0x00,
    0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x4d, 0x69, 0x63, 0x72, 0x6f, 0x73, 0x6f, 0x66,
    0x74, 0x20, 0x28, 0x52, 0x29, 0x20, 0x48, 0x4c, 0x53, 0x4c, 0x20, 0x53, 0x68, 0x61, 0x64, 0x65,
    0x72, 0x20, 0x43, 0x6f, 0x6d, 0x70, 0x69, 0x6c, 0x65, 0x72, 0x20, 0x31, 0x30, 0x2e, 0x31, 0x00,
    0x49, 0x53, 0x47, 0x4e, 0x2c, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00,
    0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x53, 0x56, 0x5f, 0x56, 0x65, 0x72, 0x74, 0x65,
    0x78, 0x49, 0x44, 0x00, 0x4f, 0x53, 0x47, 0x4e, 0x50, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x00, 0x00, 0x38, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x44, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x03, 0x0c, 0x00, 0x00, 0x53, 0x56, 0x5f, 0x50, 0x4f, 0x53, 0x49, 0x54, 0x49, 0x4f, 0x4e, 0x00,
    0x54, 0x45, 0x58, 0x43, 0x4f, 0x4f, 0x52, 0x44, 0x00, 0xab, 0xab, 0xab, 0x53, 0x48, 0x45, 0x58,
    0x08, 0x01, 0x00, 0x00, 0x50, 0x00, 0x01, 0x00, 0x42, 0x00, 0x00, 0x00, 0x6a, 0x08, 0x00, 0x01,
    0x60, 0x00, 0x00, 0x04, 0x12, 0x10, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00,
    0x67, 0x00, 0x00, 0x04, 0xf2, 0x20, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x65, 0x00, 0x00, 0x03, 0x32, 0x20, 0x10, 0x00, 0x01, 0x00, 0x00, 0x00, 0x68, 0x00, 0x00, 0x02,
    0x01, 0x00, 0x00, 0x00, 0x36, 0x00, 0x00, 0x08, 0xc2, 0x20, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x02, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x80, 0x3f, 0x20, 0x00, 0x00, 0x0a, 0x32, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x06, 0x10, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x02, 0x40, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x37, 0x00, 0x00, 0x0f,
    0x32, 0x20, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x02, 0x40, 0x00, 0x00, 0x00, 0x00, 0x40, 0x40, 0x00, 0x00, 0x40, 0xc0, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x02, 0x40, 0x00, 0x00, 0x00, 0x00, 0x80, 0xbf, 0x00, 0x00, 0x80, 0x3f,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x07, 0x12, 0x20, 0x10, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x0a, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x40, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x40, 0x37, 0x00, 0x00, 0x09, 0x22, 0x20, 0x10, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x1a, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x40, 0x00, 0x00, 0x00, 0x00, 0x80, 0xbf,
    0x01, 0x40, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3f, 0x3e, 0x00, 0x00, 0x01, 0x53, 0x54, 0x41, 0x54,
    0x94, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};


constexpr std::uint8_t PS_DXBC[] = {
    0x44, 0x58, 0x42, 0x43, 0x73, 0x4e, 0x34, 0xc6, 0x37, 0x78, 0x0d, 0x36, 0xbd, 0xa7, 0xff, 0xb6,
    0x3c, 0x7a, 0xa2, 0x2c, 0x01, 0x00, 0x00, 0x00, 0xbc, 0x02, 0x00, 0x00, 0x05, 0x00, 0x00, 0x00,
    0x34, 0x00, 0x00, 0x00, 0xec, 0x00, 0x00, 0x00, 0x44, 0x01, 0x00, 0x00, 0x78, 0x01, 0x00, 0x00,
    0x20, 0x02, 0x00, 0x00, 0x52, 0x44, 0x45, 0x46, 0xb0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x3c, 0x00, 0x00, 0x00, 0x00, 0x05, 0xff, 0xff,
    0x00, 0x81, 0x00, 0x00, 0x85, 0x00, 0x00, 0x00, 0x52, 0x44, 0x31, 0x31, 0x3c, 0x00, 0x00, 0x00,
    0x18, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x24, 0x00, 0x00, 0x00,
    0x0c, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x7c, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x81, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00,
    0x05, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x0d, 0x00, 0x00, 0x00, 0x73, 0x61, 0x6d, 0x70, 0x00, 0x74, 0x65, 0x78,
    0x00, 0x4d, 0x69, 0x63, 0x72, 0x6f, 0x73, 0x6f, 0x66, 0x74, 0x20, 0x28, 0x52, 0x29, 0x20, 0x48,
    0x4c, 0x53, 0x4c, 0x20, 0x53, 0x68, 0x61, 0x64, 0x65, 0x72, 0x20, 0x43, 0x6f, 0x6d, 0x70, 0x69,
    0x6c, 0x65, 0x72, 0x20, 0x31, 0x30, 0x2e, 0x31, 0x00, 0xab, 0xab, 0xab, 0x49, 0x53, 0x47, 0x4e,
    0x50, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x08, 0x00, 0x00, 0x00, 0x38, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x0f, 0x00, 0x00, 0x00, 0x44, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x03, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x03, 0x03, 0x00, 0x00, 0x53, 0x56, 0x5f, 0x50,
    0x4f, 0x53, 0x49, 0x54, 0x49, 0x4f, 0x4e, 0x00, 0x54, 0x45, 0x58, 0x43, 0x4f, 0x4f, 0x52, 0x44,
    0x00, 0xab, 0xab, 0xab, 0x4f, 0x53, 0x47, 0x4e, 0x2c, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x08, 0x00, 0x00, 0x00, 0x20, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x03, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x0f, 0x00, 0x00, 0x00, 0x53, 0x56, 0x5f, 0x54,
    0x41, 0x52, 0x47, 0x45, 0x54, 0x00, 0xab, 0xab, 0x53, 0x48, 0x45, 0x58, 0xa0, 0x00, 0x00, 0x00,
    0x50, 0x00, 0x00, 0x00, 0x28, 0x00, 0x00, 0x00, 0x6a, 0x08, 0x00, 0x01, 0x5a, 0x00, 0x00, 0x03,
    0x00, 0x60, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x58, 0x18, 0x00, 0x04, 0x00, 0x70, 0x10, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x55, 0x55, 0x00, 0x00, 0x62, 0x10, 0x00, 0x03, 0x32, 0x10, 0x10, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x65, 0x00, 0x00, 0x03, 0xf2, 0x20, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x68, 0x00, 0x00, 0x02, 0x01, 0x00, 0x00, 0x00, 0x45, 0x00, 0x00, 0x8b, 0xc2, 0x00, 0x00, 0x80,
    0x43, 0x55, 0x15, 0x00, 0x72, 0x00, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46, 0x10, 0x10, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x46, 0x7e, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x60, 0x10, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x36, 0x00, 0x00, 0x05, 0x72, 0x20, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x46, 0x02, 0x10, 0x00, 0x00, 0x00, 0x00, 0x00, 0x36, 0x00, 0x00, 0x05, 0x82, 0x20, 0x10, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x40, 0x00, 0x00, 0x00, 0x00, 0x80, 0x3f, 0x3e, 0x00, 0x00, 0x01,
    0x53, 0x54, 0x41, 0x54, 0x94, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};


bool ResolveD3D12Icalls() {
    if (viewApi.nativeTexturePtrIcall && viewApi.glPluginEventIcall) return true;
    if (!viewApi.resolveIcall) return false;
    // UnityPlayer can still expose native calls for GetNativeTexturePtr and IssuePluginEvent
    // when the managed methods have been stripped.
    void* fnTex = viewApi.resolveIcall("UnityEngine.Texture::GetNativeTexturePtr_Injected");
    void* fnGl = viewApi.resolveIcall("UnityEngine.GL::GLIssuePluginEvent");
    if (!fnTex || !fnGl) return false;
    std::memcpy(&viewApi.nativeTexturePtrIcall, &fnTex, sizeof(fnTex));
    std::memcpy(&viewApi.glPluginEventIcall, &fnGl, sizeof(fnGl));
    return true;
}


ID3D12Resource* GetD3D12NativeTexturePtr(void* textureUnity) {
    if (!textureUnity || !viewApi.nativeTexturePtrIcall) return nullptr;
    void* nativePtr = UnityNativePointer(textureUnity);
    if (!nativePtr) return nullptr;
    __try {
        return reinterpret_cast<ID3D12Resource*>(viewApi.nativeTexturePtrIcall(nativePtr));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}


template <typename T>
void ReleaseComPtr(T*& objPtr) {
    if (objPtr) {
        objPtr->Release();
        objPtr = nullptr;
    }
}


int AssignD3D12SourceResource(int s, ID3D12Resource* rt) {
    auto& d = d3d12Presenters[s];
    if (!TryAcquireSRWLockExclusive(&d3d12PresenterLocks[s])) return 0;
    int eventId = 0;
    ID3D12Resource* previous = nullptr;
    if (d.isActiveFlag.load() && !d.failedFlag.load() && !deviceLost.load()) {
        if (d.sourceResource.load() != rt) {
            rt->AddRef();
            previous = d.sourceResource.exchange(rt);
            AdvanceGeneration(d);
        }
        eventId = static_cast<int>((d.generation << 4) | static_cast<unsigned>(s));
    }
    ReleaseSRWLockExclusive(&d3d12PresenterLocks[s]);
    if (previous) previous->Release();
    return eventId;
}


void LogD3D12Error(int s, const char* op, HRESULT hr, ID3D12Device* device) {
    HRESULT reason = S_OK;
    if (device) {
        __try {
            reason = device->GetDeviceRemovedReason();
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            reason = E_FAIL;
        }
    }
    gpu_trace::Event(s, op, hr, reason);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_HUNG || hr == DXGI_ERROR_DEVICE_RESET
        || (FAILED(reason) && reason != E_FAIL)) {
        RecordRemoval(device, FAILED(reason) ? reason : hr);
    }
    char msg[160]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "view=d3d12_error session=%c op=%s hr=0x%08lx reason=0x%08lx",
                IsValidSession(s) ? SessionLetter(s) : '?', op ? op : "?",
                static_cast<unsigned long>(hr), static_cast<unsigned long>(reason));
    TryLog(msg);
}


template<class SwapChain>
void ExecutePresentD3D12(D3D12Presenter& d, SwapChain* swapChain, UINT idx, std::uint64_t renderTicks) {
    const UINT baseFlags = d.allowTearing ? DXGI_PRESENT_ALLOW_TEARING : 0;
    // Prefer a nonblocking Present to keep DWM waits off the render path.
    // Some drivers only accept the base flags.
    const bool useDoNotWait = d.allowDoNotWait;
    const UINT presentFlags = baseFlags | (useDoNotWait ? DXGI_PRESENT_DO_NOT_WAIT : 0);
    // DXGI may wait for the window thread. Never hold a lock needed by WM_CLOSE
    // across Present. Each view owns its fence, even on a shared command queue.
    const std::uint64_t presStartTick = PerfClock();
    HRESULT hrPresent = swapChain->Present(0, presentFlags);
    if (hrPresent == DXGI_ERROR_INVALID_CALL && useDoNotWait) {
        d.allowDoNotWait = false;
        hrPresent = swapChain->Present(0, baseFlags);
    }
    const auto presentTicks = PerfClock() - presStartTick;
    // The allocator is in use once commands are submitted, even if Present fails.
    if (!d.completion.Signal(*d.cmdQueue, *d.fence)) {
        if (FAILED(hrPresent)) LogD3D12Error(d.session, "present", hrPresent, d.device);
        LogD3D12Error(d.session, "signal", d.completion.SignalResult(), d.device);
        d.failedFlag.store(true, std::memory_order_release);
        return;
    }
    d.fenceValues[idx] = d.completion.LastSignal();
    RecordFrame(d, "present", idx, d.fence->GetCompletedValue(), hrPresent);
    if (hrPresent == DXGI_STATUS_OCCLUDED) {
        RecordD3D12SkipPerf();
    } else if (SUCCEEDED(hrPresent)) {
        d.presentedImageCount.fetch_add(1, std::memory_order_release);
        RecordD3D12RenderThreadPerf(renderTicks, presentTicks);
    } else if (hrPresent == DXGI_ERROR_WAS_STILL_DRAWING) {
        RecordD3D12SkipPerf();
    } else {
        LogD3D12Error(d.session, "present", hrPresent, d.device);
        d.failedFlag.store(true, std::memory_order_release);
    }
}


void FinishD3D12Presentation(D3D12Presenter& d) {
    __try {
        if (!deviceLost.load()) ExecutePresentD3D12(d, d.swapChain, d.activePresentIdx, d.renderTicksEnCours);
        else d.failedFlag.store(true);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        gpu_trace::Event(d.session, "present_exception", static_cast<HRESULT>(GetExceptionCode()));
        d.failedFlag.store(true, std::memory_order_release);
    }
    // Publish the fence and allocator updates before allowing reuse or teardown.
    d.presentEnCours.store(false, std::memory_order_release);
}

void ArmRemovalEvent(D3D12Presenter& d) {
    // Removal signals all fences to UINT64_MAX, even if Unity's own swapchain
    // detects it first and all secondary windows are asleep.
    d.removalEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!d.removalEvent) return;
    const HRESULT hr = d.fence->SetEventOnCompletion(UINT64_MAX, d.removalEvent);
    if (FAILED(hr)) {
        CloseHandle(d.removalEvent);
        d.removalEvent = nullptr;
        gpu_trace::Event(d.session, "removal_watch", hr);
    }
}

DWORD WINAPI ThreadPresentD3D12(LPVOID param) {
    auto* d = static_cast<D3D12Presenter*>(param);
    const HANDLE events[]{d->eventPresent, d->removalEvent};
    DWORD count = d->removalEvent ? 2 : 1;
    for (;;) {
        const DWORD wait = WaitForMultipleObjects(count, events, FALSE, INFINITE);
        if (wait == WAIT_OBJECT_0 + 1) {
            count = 1; // Removal is permanent. Keep servicing the ordinary shutdown handshake.
            LogD3D12Error(d->session, "device_event", DXGI_ERROR_DEVICE_REMOVED, d->device);
            d->failedFlag.store(true, std::memory_order_release);
            continue;
        }
        if (wait != WAIT_OBJECT_0) break;
        if (d->stopPresent.load(std::memory_order_acquire)) break;
        if (d->presentEnCours.load(std::memory_order_acquire)) {
            FinishD3D12Presentation(*d);
            if (d->presentDoneEvent) SetEvent(d->presentDoneEvent);
        }
    }
    return 0;
}


bool ReleaseD3D12ResourcesLocked(int s, HWND* windowToDestroy = nullptr) {
    auto& d = d3d12Presenters[s];
    if (d.isActiveFlag.exchange(false)) {
        AdvanceGeneration(d);
        gpu_trace::Mark(gpu_trace::activeMask, s, false);
        gpu_trace::Event(s, "close");
    }
    d.failedFlag.store(false, std::memory_order_release);
    // Leave the HWND and its swap chain alive until both Present and the GPU
    // have finished. The window thread must remain available to service DXGI.
    if (d.presentEnCours.load(std::memory_order_acquire)
        || (d.fence && !d.completion.CanRelease(*d.cmdQueue, *d.fence))) {
        d.releasePending.store(true, std::memory_order_release);
        return false;
    }
    if (d.threadPresent) {
        d.stopPresent.store(true, std::memory_order_release);
        if (d.eventPresent) SetEvent(d.eventPresent);
        // Only an idle worker reaches this join. Keep its events alive on timeout.
        if (WaitForSingleObject(d.threadPresent, 50) != WAIT_OBJECT_0) {
            d.releasePending.store(true, std::memory_order_release);
            return false;
        }
        CloseHandle(d.threadPresent);
        d.threadPresent = nullptr;
    }
    d.releasePending.store(false, std::memory_order_release);
    if (d.eventPresent) {
        CloseHandle(d.eventPresent);
        d.eventPresent = nullptr;
    }
    if (d.presentDoneEvent) {
        CloseHandle(d.presentDoneEvent);
        d.presentDoneEvent = nullptr;
    }
    d.stopPresent.store(false, std::memory_order_release);
    d.presentEnCours.store(false, std::memory_order_release);
    d.activePresentIdx = 0;
    d.renderTicksEnCours = 0;
    ID3D12Resource* prevSource = d.sourceResource.exchange(nullptr, std::memory_order_acq_rel);
    if (prevSource) prevSource->Release();
    ReleaseComPtr(d.lastSource);
    for (auto& buf : d.backBuffers) ReleaseComPtr(buf);
    for (auto& alloc : d.cmdAllocators) ReleaseComPtr(alloc);
    ReleaseComPtr(d.commandList);
    ReleaseComPtr(d.pso);
    ReleaseComPtr(d.rootSignature);
    ReleaseComPtr(d.srvHeap);
    ReleaseComPtr(d.rtvHeap);
    ReleaseComPtr(d.swapChain);
    ReleaseComPtr(d.fence);
    if (d.removalEvent) {
        CloseHandle(d.removalEvent);
        d.removalEvent = nullptr;
    }
    if (d.latencyWaitable) {
        CloseHandle(d.latencyWaitable);
        d.latencyWaitable = nullptr;
    }
    ReleaseComPtr(d.debugQueue);
    ReleaseComPtr(d.adapter);
    ReleaseComPtr(d.cmdQueue);
    ReleaseComPtr(d.device);
    d.fenceValues = {};
    d.latencyWaitStart = 0;
    d.completion = {};
    d.retiringSource = false;
    d.rtvStep = 0;
    d.swapWidth = 0;
    d.swapHeight = 0;
    d.sourceWidth = 0;
    d.sourceHeight = 0;
    d.swapChainFlags = 0;
    d.allowTearing = false;
    d.allowDoNotWait = false;
    d.targetExtent.Store(0, 0);
    d.presentedImageCount.store(0, std::memory_order_release);
    d.session = 0;
    if (windowToDestroy) {
        *windowToDestroy = d.deferredWindow;
    }
    d.deferredWindow = nullptr;
    return true;
}

} // namespace

bool D3D12DeviceLost() { return deviceLost.load(std::memory_order_acquire); }

void InvalidateD3D12Source(int s) {
    if (!IsD3D12PresenterActive(s)) return;
    auto& d = d3d12Presenters[s];
    AcquireSRWLockExclusive(&d3d12PresenterLocks[s]);
    AdvanceGeneration(d);
    auto* src = d.sourceResource.exchange(nullptr);
    d.retiringSource = d.lastSource != nullptr;
    ReleaseSRWLockExclusive(&d3d12PresenterLocks[s]);
    if (src) src->Release();
    gpu_trace::Event(s, "source_detached");
}

bool CanRetireD3D12Source(int s) {
    if (!IsSecondarySession(s)) return true;
    if (!TryAcquireSRWLockExclusive(&d3d12PresenterLocks[s])) return false;
    auto& d = d3d12Presenters[s];
    if (d.retiringSource && !d.presentEnCours.load(std::memory_order_acquire)
        && !d.completion.NeedsSignal() && d.fence && d.fence->GetCompletedValue() >= d.completion.LastSignal()) {
        ReleaseComPtr(d.lastSource);
        d.retiringSource = false;
    }
    const bool retired = !d.retiringSource && !d.releasePending.load();
    ReleaseSRWLockExclusive(&d3d12PresenterLocks[s]);
    return retired;
}

bool DeferD3D12Targets(int s, void* current, void* replaced) {
    if (!IsSecondarySession(s) || !d3d12Presenters[s].releasePending.load()) return false;
    auto& retired = retiredTargets[s];
    // A replacement view cannot submit until the previous presenter has retired.
    if (retired.current || retired.replaced) return false;
    retired = {current, replaced};
    return true;
}

void ResizeD3D12Presenter(int s, std::uint32_t width, std::uint32_t height) {
    if (IsSecondarySession(s)) d3d12Presenters[s].targetExtent.Store(width, height);
}


bool IsD3D12PresenterActive(int s) {
    return IsSecondarySession(s) && d3d12Presenters[s].isActiveFlag.load(std::memory_order_acquire);
}


D3D12PresentationStatus GetD3D12PresentationStatus(int s) {
    if (!IsSecondarySession(s)) return {};
    const auto& d = d3d12Presenters[s];
    const bool active = d.isActiveFlag.load(std::memory_order_acquire);
    return {active, d.failedFlag.load(std::memory_order_acquire) || (active && D3D12DeviceLost()),
            d.presentedImageCount.load(std::memory_order_acquire)};
}


void CloseD3D12Presenter(int s) {
    if (!IsSecondarySession(s)) return;
    HWND toDestroy = nullptr;
    AcquireSRWLockExclusive(&d3d12PresenterLocks[s]);
    ReleaseD3D12ResourcesLocked(s, &toDestroy);
    ReleaseSRWLockExclusive(&d3d12PresenterLocks[s]);
    DrainRetiredTargets(s);
    if (toDestroy && IsWindow(toDestroy)) DestroyWindow(toDestroy);
}

bool DeferD3D12WindowDestruction(int s, HWND window) {
    if (!IsSecondarySession(s) || !window) return false;
    AcquireSRWLockExclusive(&d3d12PresenterLocks[s]);
    auto& d = d3d12Presenters[s];
    const bool pendingFlag = d.releasePending.load(std::memory_order_acquire);
    if (pendingFlag) {
        d.deferredWindow = window;
    }
    ReleaseSRWLockExclusive(&d3d12PresenterLocks[s]);
    return pendingFlag;
}

void ReleaseCompletedPresenters() {
    for (int s = FIRST_SECONDARY_SESSION; s < MAX_SESSIONS; ++s) {
        const auto& d = d3d12Presenters[s];
        if (d.isActiveFlag.load() && !D3D12DeviceLost()) SampleBudget(d.adapter);
        auto& pending = d3d12Presenters[s].releasePending;
        if (!pending.load(std::memory_order_acquire)) continue;
        if (!TryAcquireSRWLockExclusive(&d3d12PresenterLocks[s])) continue;
        HWND toDestroy = nullptr;
        if (pending.load(std::memory_order_relaxed)) ReleaseD3D12ResourcesLocked(s, &toDestroy);
        ReleaseSRWLockExclusive(&d3d12PresenterLocks[s]);
        DrainRetiredTargets(s);
        if (toDestroy && IsWindow(toDestroy)) DestroyWindow(toDestroy);
    }
}


namespace {

bool GetPeModuleBounds(HMODULE module, const std::uint8_t*& outBase, std::size_t& outSizeOfImage) {
    outBase = nullptr;
    outSizeOfImage = 0;
    if (!module) return false;
    const auto* base = reinterpret_cast<const std::uint8_t*>(module);
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 0x1000) return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;
        outBase = base;
        outSizeOfImage = nt->OptionalHeader.SizeOfImage;
        return outSizeOfImage >= 0x1000;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool MatchesD3D12MaskedPattern(const std::uint8_t* p) {
    // 48 8B 0D ?? ?? ?? ??  (mov rcx, [rip + dispDevice])
    // 4C 8D 0D ?? ?? ?? ??  (lea r9,  [rip + dispQueue])
    // 48 89 B4 24 ?? ?? ?? ?? (mov [rsp + ...], rsi)
    // 4C 8D 05 ?? ?? ?? ??  (lea r8,  [rip + ...])
    return p[0] == 0x48 && p[1] == 0x8b && p[2] == 0x0d
        && p[7] == 0x4c && p[8] == 0x8d && p[9] == 0x0d
        && p[14] == 0x48 && p[15] == 0x89 && p[16] == 0xb4 && p[17] == 0x24
        && p[22] == 0x4c && p[23] == 0x8d && p[24] == 0x05;
}

bool ValidateUnityPlayerD3D12Site(const std::uint8_t* base, std::size_t imageSize,
                                const std::uint8_t* site, ID3D12Resource* testResource,
                                ID3D12Device*& outDevice, ID3D12CommandQueue*& outQueue) {
    if (!MatchesD3D12MaskedPattern(site)) return false;
    std::int32_t dispDevice = 0;
    std::int32_t dispQueue = 0;
    std::memcpy(&dispDevice, site + 3, sizeof(dispDevice));
    std::memcpy(&dispQueue, site + 10, sizeof(dispQueue));
    const auto* ptrDevice = site + 7 + dispDevice;
    const auto* ptrQueue = site + 14 + dispQueue;
    if (ptrDevice < base || ptrDevice + sizeof(void*) > base + imageSize
        || ptrQueue < base || ptrQueue + sizeof(void*) > base + imageSize) {
        return false;
    }
    ID3D12Device* dev = nullptr;
    ID3D12CommandQueue* rawQueue = nullptr;
    __try {
        dev = *reinterpret_cast<ID3D12Device* const*>(ptrDevice);
        rawQueue = *reinterpret_cast<ID3D12CommandQueue* const*>(ptrQueue);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (!dev || !rawQueue) return false;

    // The Unity texture and the DIRECT queue must belong to the same device.
    ID3D12Device* resourceDevice = nullptr;
    if (FAILED(testResource->GetDevice(__uuidof(ID3D12Device), reinterpret_cast<void**>(&resourceDevice)))
        || !resourceDevice) {
        return false;
    }
    const bool isSameDevice = resourceDevice == dev;
    resourceDevice->Release();
    if (!isSameDevice) return false;

    ID3D12CommandQueue* queue = nullptr;
    __try {
        if (FAILED(rawQueue->QueryInterface(__uuidof(ID3D12CommandQueue), reinterpret_cast<void**>(&queue))) || !queue) {
            return false;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    ID3D12Device* devQueue = nullptr;
    const bool queueValid = SUCCEEDED(queue->GetDevice(__uuidof(ID3D12Device), reinterpret_cast<void**>(&devQueue)))
        && devQueue == dev
        && queue->GetDesc().Type == D3D12_COMMAND_LIST_TYPE_DIRECT;
    if (devQueue) devQueue->Release();
    if (!queueValid) {
        queue->Release();
        return false;
    }
    dev->AddRef();
    outDevice = dev;
    outQueue = queue;
    return true;
}

} // namespace


static bool ExtractUnityPlayerD3D12Globals(ID3D12Resource* testResource, ID3D12Device*& outDevice,
                                     ID3D12CommandQueue*& outQueue) {
    outDevice = nullptr;
    outQueue = nullptr;
    if (!testResource) return false;
    HMODULE unity = GetModuleHandleW(L"UnityPlayer.dll");
    const std::uint8_t* base = nullptr;
    std::size_t imageSize = 0;
    if (!GetPeModuleBounds(unity, base, imageSize)) return false;

    constexpr std::size_t kPatternSize = 29;
    // Known UnityPlayer 3.7/3.8 site, bounded by SizeOfImage.
    constexpr std::size_t SITE_D3D12 = 0x009a702e;
    if (SITE_D3D12 + kPatternSize <= imageSize
        && ValidateUnityPlayerD3D12Site(base, imageSize, base + SITE_D3D12, testResource, outDevice, outQueue)) {
        return true;
    }

    // The site may move between UnityPlayer builds.
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const auto* sec = IMAGE_FIRST_SECTION(nt);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i) {
        if ((sec[i].Characteristics & IMAGE_SCN_MEM_EXECUTE) == 0) continue;
        const std::size_t va = sec[i].VirtualAddress;
        const std::size_t len = sec[i].Misc.VirtualSize ? sec[i].Misc.VirtualSize : sec[i].SizeOfRawData;
        if (va >= imageSize || len < kPatternSize) continue;
        const std::size_t endPos = (va + len <= imageSize) ? (va + len) : imageSize;
        for (std::size_t off = va; off + kPatternSize <= endPos; ++off) {
            if (base[off] == 0x48 && base[off + 1] == 0x8b && base[off + 2] == 0x0d
                && ValidateUnityPlayerD3D12Site(base, imageSize, base + off, testResource, outDevice, outQueue)) {
                LogVerbose("d3d12=globals_resolved_by_aob");
                return true;
            }
        }
    }
    return false;
}


static bool CreateD3D12BackBufferRtvs(int s) {
    auto& d = d3d12Presenters[s];
    D3D12_CPU_DESCRIPTOR_HANDLE handle = d.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    for (UINT i = 0; i < NB_BUFFERS_D3D12; ++i) {
        const HRESULT result = d.swapChain->GetBuffer(i, IID_PPV_ARGS(&d.backBuffers[i]));
        if (FAILED(result) || !d.backBuffers[i]) {
            LogD3D12Error(s, "get_buffer", FAILED(result) ? result : E_POINTER, d.device);
            return false;
        }
        d.device->CreateRenderTargetView(d.backBuffers[i], nullptr, handle);
        handle.ptr += d.rtvStep;
    }
    return true;
}


static DXGI_FORMAT FormatSrvD3D12(DXGI_FORMAT format) {
    // Preserve Unity's pixel values to avoid a second sRGB conversion.
    switch (format) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default:
        return format;
    }
}


bool InitializeD3D12Presenter(int s, HWND wnd, void* textureUnity, int srcWidth, int srcHeight,
                                 const char** failReason) {
    auto failure = [&](const char* reasonStr) {
        if (failReason) *failReason = reasonStr;
        return false;
    };
    if (!IsSecondarySession(s) || !wnd || !textureUnity || viewApi.graphicsDeviceType(nullptr) != DIRECT3D12) {
        return failure("d3d12_device_incompatible");
    }
    if (D3D12DeviceLost()) return failure("d3d12_device_lost");
    if (!ResolveD3D12Icalls()) {
        return failure("d3d12_icall_missing");
    }
    ID3D12Resource* resourceObj = GetD3D12NativeTexturePtr(textureUnity);
    if (!resourceObj) return failure("d3d12_resource_missing");

    using FnCreateDXGIFactory2 = HRESULT (WINAPI*)(UINT, REFIID, void**);
    using FnSerializeRootSignature = HRESULT (WINAPI*)(const D3D12_ROOT_SIGNATURE_DESC*, D3D_ROOT_SIGNATURE_VERSION,
                                                       ID3DBlob**, ID3DBlob**);
    HMODULE modDxgi = GetModuleHandleW(L"dxgi.dll");
    if (!modDxgi) modDxgi = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE modD3D12 = GetModuleHandleW(L"d3d12.dll");
    if (!modD3D12) modD3D12 = LoadLibraryExW(L"d3d12.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    FnCreateDXGIFactory2 createFactory = nullptr;
    FnSerializeRootSignature serializeRoot = nullptr;
    if (!modDxgi || !modD3D12
        || !Resolve(modDxgi, "CreateDXGIFactory2", createFactory)
        || !Resolve(modD3D12, "D3D12SerializeRootSignature", serializeRoot)) {
        return failure("d3d12_dll_missing");
    }

    ID3D12Device* dev = nullptr;
    ID3D12CommandQueue* queue = nullptr;
    if (!ExtractUnityPlayerD3D12Globals(resourceObj, dev, queue)) {
        return failure("d3d12_globals_missing");
    }

    AcquireSRWLockExclusive(&d3d12PresenterLocks[s]);
    HWND toDestroy = nullptr;
    if (!ReleaseD3D12ResourcesLocked(s, &toDestroy)) {
        ReleaseSRWLockExclusive(&d3d12PresenterLocks[s]);
        queue->Release();
        dev->Release();
        return failure("d3d12_closing");
    }
    auto& d = d3d12Presenters[s];
    d.device = dev;
    d.cmdQueue = queue;
    d.session = s;

    RECT client{};
    GetClientRect(wnd, &client);
    const UINT swapWidth = client.right > 0 ? static_cast<UINT>(client.right) : static_cast<UINT>(srcWidth);
    const UINT swapHeight = client.bottom > 0 ? static_cast<UINT>(client.bottom) : static_cast<UINT>(srcHeight);
    d.swapWidth = swapWidth;
    d.swapHeight = swapHeight;
    d.targetExtent.Store(swapWidth, swapHeight);
    d.sourceWidth = static_cast<UINT>(srcWidth);
    d.sourceHeight = static_cast<UINT>(srcHeight);

    bool ok = false;
    IDXGIFactory4* factory4 = nullptr;
    IDXGISwapChain1* swap1 = nullptr;
    ID3DBlob* blobRoot = nullptr;
    ID3DBlob* errorBlob = nullptr;
    do {
        if (FAILED(createFactory(0, __uuidof(IDXGIFactory4), reinterpret_cast<void**>(&factory4))) || !factory4) break;
        factory4->EnumAdapterByLuid(dev->GetAdapterLuid(), IID_PPV_ARGS(&d.adapter));
        queue->QueryInterface(IID_PPV_ARGS(&d.debugQueue));
        IDXGIFactory5* factory5 = nullptr;
        if (SUCCEEDED(factory4->QueryInterface(__uuidof(IDXGIFactory5), reinterpret_cast<void**>(&factory5))) && factory5) {
            BOOL tearing = FALSE;
            if (SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing)))) {
                d.allowTearing = tearing != FALSE;
            }
            factory5->Release();
        }
        const UINT baseFlags = d.allowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
        d.swapChainFlags = baseFlags | DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

        DXGI_SWAP_CHAIN_DESC1 descSwap{};
        descSwap.Width = swapWidth;
        descSwap.Height = swapHeight;
        descSwap.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        descSwap.SampleDesc = {1, 0};
        descSwap.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        descSwap.BufferCount = NB_BUFFERS_D3D12;
        descSwap.Scaling = DXGI_SCALING_STRETCH;
        descSwap.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        descSwap.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        descSwap.Flags = d.swapChainFlags;
        HRESULT hrSwap = factory4->CreateSwapChainForHwnd(d.cmdQueue, wnd, &descSwap, nullptr, nullptr, &swap1);
        if (FAILED(hrSwap) || !swap1) {
            // Some drivers reject the frame latency waitable object.
            d.swapChainFlags = baseFlags;
            descSwap.Flags = d.swapChainFlags;
            hrSwap = factory4->CreateSwapChainForHwnd(d.cmdQueue, wnd, &descSwap, nullptr, nullptr, &swap1);
        }
        if ((FAILED(hrSwap) || !swap1) && d.allowTearing) {
            // Remote sessions and older drivers may reject tearing.
            d.allowTearing = false;
            d.swapChainFlags = 0;
            descSwap.Flags = 0;
            hrSwap = factory4->CreateSwapChainForHwnd(d.cmdQueue, wnd, &descSwap, nullptr, nullptr, &swap1);
        }
        if (FAILED(hrSwap) || !swap1) {
            LogD3D12Error(s, "create_swapchain", FAILED(hrSwap) ? hrSwap : E_POINTER, d.device);
            break;
        }
        factory4->MakeWindowAssociation(wnd, DXGI_MWA_NO_ALT_ENTER);
        if (FAILED(swap1->QueryInterface(__uuidof(IDXGISwapChain3), reinterpret_cast<void**>(&d.swapChain)))
            || !d.swapChain) break;
        if ((d.swapChainFlags & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) != 0) {
            d.swapChain->SetMaximumFrameLatency(2);
            d.latencyWaitable = d.swapChain->GetFrameLatencyWaitableObject();
        }
        d.allowDoNotWait = true;

        D3D12_DESCRIPTOR_HEAP_DESC descRtv{};
        descRtv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        descRtv.NumDescriptors = NB_BUFFERS_D3D12;
        if (FAILED(d.device->CreateDescriptorHeap(&descRtv, __uuidof(ID3D12DescriptorHeap),
                                                  reinterpret_cast<void**>(&d.rtvHeap)))) break;
        d.rtvStep = d.device->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        if (!CreateD3D12BackBufferRtvs(s)) break;

        D3D12_DESCRIPTOR_HEAP_DESC descSrv{};
        descSrv.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        descSrv.NumDescriptors = 1;
        descSrv.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (FAILED(d.device->CreateDescriptorHeap(&descSrv, __uuidof(ID3D12DescriptorHeap),
                                                  reinterpret_cast<void**>(&d.srvHeap)))) break;

        D3D12_DESCRIPTOR_RANGE srvRange{};
        srvRange.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV;
        srvRange.NumDescriptors = 1;
        srvRange.BaseShaderRegister = 0;
        srvRange.RegisterSpace = 0;
        srvRange.OffsetInDescriptorsFromTableStart = 0;

        D3D12_ROOT_PARAMETER param{};
        param.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
        param.DescriptorTable = {1, &srvRange};
        param.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_STATIC_SAMPLER_DESC sampler{};
        sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
        sampler.AddressU = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressV = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
        sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
        sampler.MaxLOD = D3D12_FLOAT32_MAX;
        sampler.ShaderRegister = 0;
        sampler.RegisterSpace = 0;
        sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;

        D3D12_ROOT_SIGNATURE_DESC descRoot{};
        descRoot.NumParameters = 1;
        descRoot.pParameters = &param;
        descRoot.NumStaticSamplers = 1;
        descRoot.pStaticSamplers = &sampler;
        descRoot.Flags = D3D12_ROOT_SIGNATURE_FLAG_DENY_HULL_SHADER_ROOT_ACCESS
            | D3D12_ROOT_SIGNATURE_FLAG_DENY_DOMAIN_SHADER_ROOT_ACCESS
            | D3D12_ROOT_SIGNATURE_FLAG_DENY_GEOMETRY_SHADER_ROOT_ACCESS;
        if (FAILED(serializeRoot(&descRoot, D3D_ROOT_SIGNATURE_VERSION_1, &blobRoot, &errorBlob)) || !blobRoot) break;
        if (FAILED(d.device->CreateRootSignature(0, blobRoot->GetBufferPointer(), blobRoot->GetBufferSize(),
                                                 __uuidof(ID3D12RootSignature),
                                                 reinterpret_cast<void**>(&d.rootSignature)))) break;

        D3D12_GRAPHICS_PIPELINE_STATE_DESC descPso{};
        descPso.pRootSignature = d.rootSignature;
        descPso.VS = {VS_DXBC, sizeof(VS_DXBC)};
        descPso.PS = {PS_DXBC, sizeof(PS_DXBC)};
        descPso.BlendState.AlphaToCoverageEnable = FALSE;
        descPso.BlendState.IndependentBlendEnable = FALSE;
        descPso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
        descPso.SampleMask = UINT_MAX;
        descPso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
        descPso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
        descPso.RasterizerState.DepthClipEnable = FALSE;
        descPso.DepthStencilState.DepthEnable = FALSE;
        descPso.DepthStencilState.StencilEnable = FALSE;
        descPso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
        descPso.NumRenderTargets = 1;
        descPso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
        descPso.SampleDesc = {1, 0};
        if (FAILED(d.device->CreateGraphicsPipelineState(&descPso, __uuidof(ID3D12PipelineState),
                                                         reinterpret_cast<void**>(&d.pso)))) break;

        bool allocatorsOk = true;
        for (UINT i = 0; i < NB_BUFFERS_D3D12; ++i) {
            if (FAILED(d.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                                        __uuidof(ID3D12CommandAllocator),
                                                        reinterpret_cast<void**>(&d.cmdAllocators[i])))) {
                allocatorsOk = false;
                break;
            }
        }
        if (!allocatorsOk) break;
        if (FAILED(d.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, d.cmdAllocators[0], d.pso,
                                               __uuidof(ID3D12GraphicsCommandList),
                                               reinterpret_cast<void**>(&d.commandList)))) break;
        if (FAILED(d.commandList->Close())) break;

        if (FAILED(d.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, __uuidof(ID3D12Fence),
                                         reinterpret_cast<void**>(&d.fence)))) break;

        // Keep Present off Unity's render thread when a worker is available.
        d.stopPresent.store(false, std::memory_order_release);
        d.presentEnCours.store(false, std::memory_order_release);
        d.eventPresent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        d.presentDoneEvent = CreateEventW(nullptr, TRUE, TRUE, nullptr);
        if (d.eventPresent && d.presentDoneEvent) {
            ArmRemovalEvent(d);
            d.threadPresent = CreateThread(nullptr, 0, &ThreadPresentD3D12, &d, 0, nullptr);
            if (!d.threadPresent) {
                CloseHandle(d.eventPresent);
                d.eventPresent = nullptr;
                CloseHandle(d.presentDoneEvent);
                d.presentDoneEvent = nullptr;
            }
        } else {
            if (d.eventPresent) {
                CloseHandle(d.eventPresent);
                d.eventPresent = nullptr;
            }
            if (d.presentDoneEvent) {
                CloseHandle(d.presentDoneEvent);
                d.presentDoneEvent = nullptr;
            }
        }

        resourceObj->AddRef();
        AdvanceGeneration(d);
        if (ID3D12Resource* prev = d.sourceResource.exchange(resourceObj, std::memory_order_acq_rel)) {
            prev->Release();
        }
        d.failedFlag.store(false, std::memory_order_release);
        d.isActiveFlag.store(true, std::memory_order_release);
        gpu_trace::Mark(gpu_trace::activeMask, s, true);
        gpu_trace::Event(s, d.debugQueue ? "ready_checked" : "ready", S_OK, S_OK, swapWidth, swapHeight);
        ok = true;
    } while (false);

    ReleaseComPtr(errorBlob);
    ReleaseComPtr(blobRoot);
    ReleaseComPtr(swap1);
    ReleaseComPtr(factory4);
    const bool tearingEnabled = ok && d.allowTearing;
    if (!ok) {
        ReleaseD3D12ResourcesLocked(s);
    }
    ReleaseSRWLockExclusive(&d3d12PresenterLocks[s]);
    DrainRetiredTargets(s);
    if (toDestroy && IsWindow(toDestroy)) DestroyWindow(toDestroy);
    if (ok) {
        char msg[96]{};
        _snprintf_s(msg, sizeof(msg), _TRUNCATE, "view=presenter_ready session=%c backend=d3d12 tearing=%d",
                    SessionLetter(s), tearingEnabled ? 1 : 0);
        Log(msg);
    } else if (failReason) {
        *failReason = "d3d12_pipeline_rejected";
    }
    return ok;
}


bool ValidSourceDescription(const D3D12_RESOURCE_DESC& desc) {
    return desc.Dimension == D3D12_RESOURCE_DIMENSION_TEXTURE2D && desc.DepthOrArraySize == 1
        && desc.SampleDesc.Count == 1 && desc.MipLevels == 1 && desc.Width && desc.Height
        && (desc.Flags & D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET)
        && !(desc.Flags & D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE);
}

bool ValidSource(D3D12Presenter& d, ID3D12Resource* src, const D3D12_RESOURCE_DESC& desc) {
    if (!ValidSourceDescription(desc)) return false;
    ID3D12Device* owner = nullptr;
    if (FAILED(src->GetDevice(IID_PPV_ARGS(&owner))) || !owner) return false;
    const bool sameDevice = owner == d.device;
    owner->Release();
    D3D12_FEATURE_DATA_FORMAT_SUPPORT support{FormatSrvD3D12(desc.Format), {}, {}};
    return sameDevice && SUCCEEDED(d.device->CheckFeatureSupport(D3D12_FEATURE_FORMAT_SUPPORT, &support, sizeof(support)))
        && (support.Support1 & D3D12_FORMAT_SUPPORT1_SHADER_SAMPLE);
}

static void PresentImageLocked(int s, std::uint64_t renderStart, bool& presentDirect) {
    auto& d = d3d12Presenters[s];
    if (!d.isActiveFlag.load(std::memory_order_acquire) || D3D12DeviceLost()
        || !d.swapChain || !d.cmdQueue || !d.device || !d.fence) return;
    if (d.presentEnCours.load(std::memory_order_acquire)) {
        RecordD3D12SkipPerf();
        return;
    }
    // Acquire the worker's publication *before* inspecting failure or fence state.
    // No allocator, SRV or swapchain can be reused after an unsignaled draw.
    if (d.failedFlag.load(std::memory_order_acquire) || d.completion.NeedsSignal()) return;
    ID3D12Resource* src = d.sourceResource.load(std::memory_order_acquire);
    const auto [targetW, targetH] = d.targetExtent.Load();
    if (!src || targetW == 0 || targetH == 0) return;

    const UINT64 completedFence = d.fence->GetCompletedValue();
    if (completedFence == UINT64_MAX) {
        LogD3D12Error(s, "fence_removed", DXGI_ERROR_DEVICE_REMOVED, d.device);
        d.failedFlag.store(true, std::memory_order_release);
        return;
    }
    const bool resizing = targetW != d.swapWidth || targetH != d.swapHeight;
    // Resizing retires every back buffer, and all outstanding draws can still use the SRV.
    // Keep the last image when either operation would have to wait for the GPU.
    if ((resizing || d.retiringSource || src != d.lastSource) && completedFence < d.completion.LastSignal()) {
        RecordD3D12SkipPerf(true);
        return;
    }
    if (resizing) {
        for (auto& buf : d.backBuffers) ReleaseComPtr(buf);
        const HRESULT hrResize = d.swapChain->ResizeBuffers(NB_BUFFERS_D3D12, targetW, targetH,
                                                            DXGI_FORMAT_R8G8B8A8_UNORM, d.swapChainFlags);
        if (FAILED(hrResize) || !CreateD3D12BackBufferRtvs(s)) {
            if (FAILED(hrResize)) LogD3D12Error(s, "resize", hrResize, d.device);
            d.failedFlag.store(true, std::memory_order_release);
            return;
        }
        d.swapWidth = targetW;
        d.swapHeight = targetH;
        d.fenceValues = {};
        gpu_trace::Event(s, "resize", S_OK, S_OK, targetW, targetH);
    }

    const UINT idx = d.swapChain->GetCurrentBackBufferIndex();
    if (idx >= NB_BUFFERS_D3D12) {
        LogD3D12Error(s, "buffer_index", E_BOUNDS, d.device);
        d.failedFlag.store(true);
        return;
    }
    if (completedFence < d.fenceValues[idx]) {
        RecordD3D12SkipPerf(true);
        return;
    }

    // Skip the frame while DWM still holds the back buffer.
    if (d.latencyWaitable) {
        if (WaitForSingleObject(d.latencyWaitable, 0) != WAIT_OBJECT_0) {
            const ULONGLONG nowTick = GetTickCount64();
            if (!d.latencyWaitStart) {
                d.latencyWaitStart = nowTick;
            }
            if (nowTick - d.latencyWaitStart < 200) {
                RecordD3D12SkipPerf();
                return;
            }
            // Occlusion can leave the latency signal pending indefinitely.
            d.latencyWaitStart = 0;
        } else {
            d.latencyWaitStart = 0;
        }
    }

    // Only the debug queue exposes the runtime's tracked state. Reject a mismatch
    // before recording any barrier. Do not guess COMMON or transition every mip.
    if (d.debugQueue && !d.debugQueue->AssertResourceState(src, 0, D3D12_RESOURCE_STATE_RENDER_TARGET)) {
        LogD3D12Error(s, "source_state", DXGI_ERROR_INVALID_CALL, d.device);
        d.failedFlag.store(true);
        return;
    }
    if (d.retiringSource || src != d.lastSource) {
        const D3D12_RESOURCE_DESC desc = src->GetDesc();
        if (!ValidSource(d, src, desc)) {
            LogD3D12Error(s, "source_description", E_INVALIDARG, d.device);
            d.failedFlag.store(true);
            return;
        }
        D3D12_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format = FormatSrvD3D12(desc.Format);
        srv.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D;
        srv.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
        srv.Texture2D.MipLevels = 1;
        d.device->CreateShaderResourceView(src, &srv, d.srvHeap->GetCPUDescriptorHandleForHeapStart());
        // The published texture can change while a previous draw still uses
        // this descriptor. Its own reference lasts until that draw completes.
        src->AddRef();
        ReleaseComPtr(d.lastSource);
        d.lastSource = src;
        d.retiringSource = false;
        d.sourceWidth = static_cast<UINT>(desc.Width);
        d.sourceHeight = desc.Height;
    }

    const HRESULT hrAlloc = d.cmdAllocators[idx]->Reset();
    const HRESULT hrCmd = SUCCEEDED(hrAlloc) ? d.commandList->Reset(d.cmdAllocators[idx], d.pso) : hrAlloc;
    if (FAILED(hrCmd)) {
        LogD3D12Error(s, FAILED(hrAlloc) ? "alloc_reset" : "cmd_reset", hrCmd, d.device);
        d.failedFlag.store(true, std::memory_order_release);
        return;
    }

    // Transition the source for sampling so the driver can decompress it before the copy.
    D3D12_RESOURCE_BARRIER prevVal[2]{};
    prevVal[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    prevVal[0].Transition = {src, 0,
                           D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE};
    prevVal[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    prevVal[1].Transition = {d.backBuffers[idx], D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                           D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_RENDER_TARGET};
    d.commandList->ResourceBarrier(2, prevVal);

    D3D12_CPU_DESCRIPTOR_HANDLE rtv = d.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    rtv.ptr += static_cast<SIZE_T>(idx) * d.rtvStep;
    d.commandList->OMSetRenderTargets(1, &rtv, FALSE, nullptr);

    // Match RectangleImage letterboxing to keep hit testing aligned.
    const UINT srcW = d.sourceWidth > 0 ? d.sourceWidth : d.swapWidth;
    const UINT srcH = d.sourceHeight > 0 ? d.sourceHeight : d.swapHeight;
    LONG imgH = static_cast<LONG>(d.swapHeight);
    LONG imgW = MulDiv(imgH, static_cast<int>(srcW), static_cast<int>(srcH));
    if (imgW > static_cast<LONG>(d.swapWidth)) {
        imgW = static_cast<LONG>(d.swapWidth);
        imgH = MulDiv(imgW, static_cast<int>(srcH), static_cast<int>(srcW));
    }
    if (imgW <= 0) imgW = 1;
    if (imgH <= 0) imgH = 1;
    const LONG dstLeft = (static_cast<LONG>(d.swapWidth) - imgW) / 2;
    const LONG dstTop = (static_cast<LONG>(d.swapHeight) - imgH) / 2;
    if (dstLeft > 0 || dstTop > 0 || imgW != static_cast<LONG>(d.swapWidth)
        || imgH != static_cast<LONG>(d.swapHeight)) {
        constexpr float blackColor[4]{0.0f, 0.0f, 0.0f, 1.0f};
        d.commandList->ClearRenderTargetView(rtv, blackColor, 0, nullptr);
    }
    const D3D12_VIEWPORT vp{static_cast<float>(dstLeft), static_cast<float>(dstTop),
                            static_cast<float>(imgW), static_cast<float>(imgH), 0.0f, 1.0f};
    const D3D12_RECT scissor{dstLeft, dstTop, dstLeft + imgW, dstTop + imgH};
    d.commandList->RSSetViewports(1, &vp);
    d.commandList->RSSetScissorRects(1, &scissor);
    d.commandList->SetGraphicsRootSignature(d.rootSignature);
    ID3D12DescriptorHeap* heaps[]{d.srvHeap};
    d.commandList->SetDescriptorHeaps(1, heaps);
    d.commandList->SetGraphicsRootDescriptorTable(0, d.srvHeap->GetGPUDescriptorHandleForHeapStart());
    d.commandList->IASetPrimitiveTopology(D3D_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    d.commandList->DrawInstanced(3, 1, 0, 0);

    // Unity's state tracker expects its texture back in RENDER_TARGET.
    D3D12_RESOURCE_BARRIER afterState[2]{};
    afterState[0].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    afterState[0].Transition = {src, 0,
                           D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_RENDER_TARGET};
    afterState[1].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    afterState[1].Transition = {d.backBuffers[idx], D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
                           D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_PRESENT};
    d.commandList->ResourceBarrier(2, afterState);

    const HRESULT hrClose = d.commandList->Close();
    if (SUCCEEDED(hrClose) && !D3D12DeviceLost()) {
        ID3D12CommandList* listsArray[]{d.commandList};
        d.completion.BeginSubmission();
        RecordFrame(d, "submit", idx, completedFence, S_OK);
        d.cmdQueue->ExecuteCommandLists(1, listsArray);
        d.activePresentIdx = idx;
        d.renderTicksEnCours = PerfClock() - renderStart;
        if (d.presentDoneEvent) ResetEvent(d.presentDoneEvent);
        d.presentEnCours.store(true, std::memory_order_release);
        // The synchronous fallback needs the same lifetime guarantee as the worker.
        presentDirect = !d.threadPresent || !d.eventPresent || !SetEvent(d.eventPresent);
    } else if (FAILED(hrClose)) {
        LogD3D12Error(s, "cmd_close", hrClose, d.device);
        d.failedFlag.store(true, std::memory_order_release);
    }
}


static void PresentD3D12Image(int s, unsigned generation) {
    if (!IsSecondarySession(s)) return;
    const auto renderStart = PerfClock();
    if (!TryAcquireSRWLockExclusive(&d3d12PresenterLocks[s])) {
        RecordD3D12SkipPerf();
        return;
    }
    bool presentDirect = false;
    __try {
        if (generation == d3d12Presenters[s].generation)
            PresentImageLocked(s, renderStart, presentDirect);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        d3d12Presenters[s].failedFlag.store(true, std::memory_order_release);
        gpu_trace::Event(s, "submit_exception", static_cast<HRESULT>(GetExceptionCode()));
    }
    ReleaseSRWLockExclusive(&d3d12PresenterLocks[s]);
    if (presentDirect) FinishD3D12Presentation(d3d12Presenters[s]);
}

static void __stdcall CallbackPresentationD3D12(int eventId) {
    if (eventId <= 0) return;
    PresentD3D12Image(eventId & 15, static_cast<unsigned>(eventId) >> 4);
}

bool ScheduleD3D12Presentation(int s, void* textureUnity) {
    if (D3D12DeviceLost() || !IsD3D12PresenterActive(s) || !viewApi.glPluginEventIcall) return false;
    auto* texture = GetD3D12NativeTexturePtr(textureUnity);
    if (!texture) return false;
    const int eventId = AssignD3D12SourceResource(s, texture);
    if (eventId) viewApi.glPluginEventIcall(reinterpret_cast<void*>(&CallbackPresentationD3D12), eventId);
    return true;
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
