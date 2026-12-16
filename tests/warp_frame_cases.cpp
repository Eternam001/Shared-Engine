#include "test_check.h"
#include "presentation/renderers/gdi_presenter.h"
#include <wrl/client.h>
#include <thread>

namespace shared_engine {
HWND MakeWarpWindow();

namespace {
using Microsoft::WRL::ComPtr;

struct MismatchedQueue final : ID3D12DebugCommandQueue {
    unsigned checks = 0;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID, void**) override { return E_NOINTERFACE; }
    ULONG STDMETHODCALLTYPE AddRef() override { return 1; }
    ULONG STDMETHODCALLTYPE Release() override { return 1; }
    BOOL STDMETHODCALLTYPE AssertResourceState(ID3D12Resource* resource, UINT subresource, UINT state) override {
        CHECK(resource && subresource == 0 && state == D3D12_RESOURCE_STATE_RENDER_TARGET);
        ++checks;
        return FALSE;
    }
};

// Model DXGI waiting for the window thread while it closes another view on
// the same command queue. The deadline only prevents a deadlocked test run.
struct WaitingSwapChain {
    HANDLE entered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE resumed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    bool timedOut = false;

    HRESULT Present(UINT, UINT) {
        CHECK(SetEvent(entered));
        timedOut = WaitForSingleObject(resumed, 3000) != WAIT_OBJECT_0;
        return DXGI_STATUS_OCCLUDED;
    }
};

void WaitForFence(ID3D12Fence* fence, UINT64 value) {
    HANDLE fenceEvent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    CHECK(fenceEvent && SUCCEEDED(fence->SetEventOnCompletion(value, fenceEvent)));
    CHECK(WaitForSingleObject(fenceEvent, 5000) == WAIT_OBJECT_0);
    CHECK(CloseHandle(fenceEvent));
    CHECK(fence->GetCompletedValue() == value);
}

void CreateWarpPipeline(PresentateurD3D12& d) {
    D3D12_DESCRIPTOR_RANGE range{D3D12_DESCRIPTOR_RANGE_TYPE_SRV, 1, 0, 0, 0};
    D3D12_ROOT_PARAMETER table{};
    table.ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
    table.DescriptorTable = {1, &range};
    table.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_STATIC_SAMPLER_DESC sampler{};
    sampler.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
    sampler.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
    sampler.MaxLOD = D3D12_FLOAT32_MAX;
    sampler.ShaderVisibility = D3D12_SHADER_VISIBILITY_PIXEL;
    D3D12_ROOT_SIGNATURE_DESC signature{1, &table, 1, &sampler, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    ComPtr<ID3DBlob> blob;
    CHECK(SUCCEEDED(D3D12SerializeRootSignature(&signature, D3D_ROOT_SIGNATURE_VERSION_1, &blob, nullptr)));
    CHECK(SUCCEEDED(d.device->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(),
                                                 IID_PPV_ARGS(&d.rootSignature))));
    D3D12_GRAPHICS_PIPELINE_STATE_DESC pso{};
    pso.pRootSignature = d.rootSignature;
    pso.VS = {VS_DXBC, sizeof(VS_DXBC)};
    pso.PS = {PS_DXBC, sizeof(PS_DXBC)};
    pso.BlendState.RenderTarget[0].RenderTargetWriteMask = D3D12_COLOR_WRITE_ENABLE_ALL;
    pso.SampleMask = UINT_MAX;
    pso.RasterizerState.FillMode = D3D12_FILL_MODE_SOLID;
    pso.RasterizerState.CullMode = D3D12_CULL_MODE_NONE;
    pso.PrimitiveTopologyType = D3D12_PRIMITIVE_TOPOLOGY_TYPE_TRIANGLE;
    pso.NumRenderTargets = 1;
    pso.RTVFormats[0] = DXGI_FORMAT_R8G8B8A8_UNORM;
    pso.SampleDesc = {1, 0};
    CHECK(SUCCEEDED(d.device->CreateGraphicsPipelineState(&pso, IID_PPV_ARGS(&d.pso))));
}

void CreateWarpSurface(PresentateurD3D12& d) {
    ComPtr<IDXGIFactory4> factory;
    ComPtr<IDXGIAdapter> adapter;
    CHECK(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))));
    CHECK(SUCCEEDED(factory->EnumWarpAdapter(IID_PPV_ARGS(&adapter))));
    CHECK(SUCCEEDED(adapter->QueryInterface(IID_PPV_ARGS(&d.adapter))));
    SampleBudget(d.adapter);
    CHECK(std::strstr(gpu_trace::memory.line, "budget_mib="));
    CHECK(SUCCEEDED(D3D12CreateDevice(adapter.Get(), D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&d.device))));
    D3D12_COMMAND_QUEUE_DESC queue{};
    CHECK(SUCCEEDED(d.device->CreateCommandQueue(&queue, IID_PPV_ARGS(&d.fileCommandes))));
    CHECK(SUCCEEDED(d.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&d.fence))));

    DXGI_SWAP_CHAIN_DESC1 swap{};
    swap.Width = swap.Height = 64;
    swap.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    swap.SampleDesc = {1, 0};
    swap.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    swap.BufferCount = NB_BUFFERS_D3D12;
    swap.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    swap.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
    ComPtr<IDXGISwapChain1> chain;
    CHECK(SUCCEEDED(factory->CreateSwapChainForComposition(d.fileCommandes, &swap, nullptr, &chain)));
    CHECK(SUCCEEDED(chain->QueryInterface(IID_PPV_ARGS(&d.swapChain))));
    d.largeurSwap = d.hauteurSwap = 64;
    d.tailleCible.Store(64, 64);
    D3D12_DESCRIPTOR_HEAP_DESC rtv{D3D12_DESCRIPTOR_HEAP_TYPE_RTV, NB_BUFFERS_D3D12 + 1,
                                    D3D12_DESCRIPTOR_HEAP_FLAG_NONE, 0};
    D3D12_DESCRIPTOR_HEAP_DESC srv{D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV, 1,
                                    D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE, 0};
    CHECK(SUCCEEDED(d.device->CreateDescriptorHeap(&rtv, IID_PPV_ARGS(&d.rtvHeap))));
    CHECK(SUCCEEDED(d.device->CreateDescriptorHeap(&srv, IID_PPV_ARGS(&d.srvHeap))));
    d.pasRtv = d.device->GetDescriptorHandleIncrementSize(rtv.Type);
    CHECK(CreeRtvBackBuffersD3D12(1));
    CreateWarpPipeline(d);
    for (auto& allocator : d.allocateurs) {
        CHECK(SUCCEEDED(d.device->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&allocator))));
    }
    CHECK(SUCCEEDED(d.device->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, d.allocateurs[0], nullptr,
                                                IID_PPV_ARGS(&d.listeCommandes))));
    d.actif = true;
}

ComPtr<ID3D12Resource> CreateSurfaceResource(ID3D12Device* device, bool readback) {
    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = readback ? D3D12_HEAP_TYPE_READBACK : D3D12_HEAP_TYPE_DEFAULT;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = readback ? D3D12_RESOURCE_DIMENSION_BUFFER : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
    desc.Width = readback ? 64 * 256 : 16;
    desc.Height = readback ? 1 : 8;
    desc.DepthOrArraySize = desc.MipLevels = 1;
    desc.Format = readback ? DXGI_FORMAT_UNKNOWN : DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc = {1, 0};
    desc.Layout = readback ? D3D12_TEXTURE_LAYOUT_ROW_MAJOR : D3D12_TEXTURE_LAYOUT_UNKNOWN;
    desc.Flags = readback ? D3D12_RESOURCE_FLAG_NONE : D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET;
    auto state = readback ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_RENDER_TARGET;
    ComPtr<ID3D12Resource> result;
    CHECK(SUCCEEDED(device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, state, nullptr,
                                                   IID_PPV_ARGS(&result))));
    return result;
}

void SubmitAndWait(PresentateurD3D12& d) {
    CHECK(SUCCEEDED(d.listeCommandes->Close()));
    ID3D12CommandList* batch[]{d.listeCommandes};
    d.fileCommandes->ExecuteCommandLists(1, batch);
    ComPtr<ID3D12Fence> done;
    CHECK(SUCCEEDED(d.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&done))));
    CHECK(SUCCEEDED(d.fileCommandes->Signal(done.Get(), 1)));
    WaitForFence(done.Get(), 1);
}

void VerifyLetterbox(PresentateurD3D12& d, RECT expected) {
    CHECK(d.largeurSwap <= 64 && d.hauteurSwap <= 64);
    RECT client{0, 0, static_cast<LONG>(d.largeurSwap), static_cast<LONG>(d.hauteurSwap)};
    const RECT hitArea = RectangleImage(1, client);
    CHECK(EqualRect(&hitArea, &expected));
    auto output = CreateSurfaceResource(d.device, true);
    D3D12_TEXTURE_COPY_LOCATION src{}, dst{};
    src.pResource = d.backBuffers[d.idxPresentEnCours];
    src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    dst.pResource = output.Get();
    dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    dst.PlacedFootprint.Footprint = {DXGI_FORMAT_R8G8B8A8_UNORM, d.largeurSwap, d.hauteurSwap, 1, 256};
    CHECK(SUCCEEDED(d.listeCommandes->Reset(d.allocateurs[d.idxPresentEnCours], nullptr)));
    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Transition = {src.pResource, 0, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE};
    d.listeCommandes->ResourceBarrier(1, &barrier);
    d.listeCommandes->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    d.listeCommandes->ResourceBarrier(1, &barrier);
    SubmitAndWait(d);
    void* mapped = nullptr;
    CHECK(SUCCEEDED(output->Map(0, nullptr, &mapped)));
    const auto* pixels = static_cast<const std::uint32_t*>(mapped);
    for (LONG y = 0; y < client.bottom; ++y) {
        for (LONG x = 0; x < client.right; ++x) {
            const unsigned rgb = pixels[64 * y + x] & 0x00ffffff;
            CHECK(rgb == (PtInRect(&expected, {x, y}) ? 0x00ff00ffu : 0u));
        }
    }
    output->Unmap(0, nullptr);
}
} // namespace

void CheckWarpFrame(bool resizeBeforeDraw) {
    const HWND window = MakeWarpWindow();
    auto resize = [window](int w, int h) {
        SendMessageW(window, WM_SIZE, SIZE_RESTORED, MAKELPARAM(w, h));
    };
    auto& d = presentateursD3D12[1];
    CreateWarpSurface(d);
    d.session = 1;
    auto texture = CreateSurfaceResource(d.device, false);
    auto invalid = texture->GetDesc();
    CHECK(ValidSource(d, texture.Get(), invalid));
    invalid.SampleDesc.Count = 4;
    CHECK(!ValidSourceDescription(invalid));
    invalid = texture->GetDesc();
    invalid.Flags |= D3D12_RESOURCE_FLAG_DENY_SHADER_RESOURCE;
    CHECK(!ValidSourceDescription(invalid));
    invalid = texture->GetDesc();
    invalid.DepthOrArraySize = 2;
    CHECK(!ValidSourceDescription(invalid));
    auto handle = d.rtvHeap->GetCPUDescriptorHandleForHeapStart();
    handle.ptr += NB_BUFFERS_D3D12 * d.pasRtv;
    d.device->CreateRenderTargetView(texture.Get(), nullptr, handle);
    const float color[]{1, 0, 1, 1};
    d.listeCommandes->ClearRenderTargetView(handle, color, 0, nullptr);
    SubmitAndWait(d);
    const int token = AssigneRessourceSourceD3D12(1, texture.Get());
    CHECK(token > 0);
    InvalidateD3D12Source(1);
    const int current = AssigneRessourceSourceD3D12(1, texture.Get());
    CHECK(current > 0 && current != token);
    CallbackPresentationD3D12(token);
    CHECK(!d.presentEnCours && !d.completion.LastSignal());
    MismatchedQueue mismatch;
    d.debugQueue = &mismatch;
    CallbackPresentationD3D12(current);
    CHECK(mismatch.checks == 1 && d.enEchec && !d.derniereSource && !d.completion.NeedsSignal());
    d.debugQueue = nullptr;
    d.enEchec = false;
    // Neither stale events nor a missing completion signal may touch the SRV or resize.
    d.completion.BeginSubmission();
    resize(42, 42);
    CallbackPresentationD3D12(current);
    CHECK(!d.derniereSource && d.largeurSwap == 64 && d.completion.NeedsSignal());
    d.completion = {}; // No work was submitted by this synthetic failure.
    resize(64, 64);
    texture.Reset();

    // Exercise the synchronous fallback before a presentation worker exists.
    if (!resizeBeforeDraw) {
        CallbackPresentationD3D12(current);
        CHECK(!d.presentEnCours && !d.enEchec && d.completion.LastSignal() == 1);
        WaitForFence(d.fence, 1);
    }

    // Read the back buffer before DXGI takes ownership. The worker starts only after the copy.
    d.eventPresent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    d.eventPresentFini = CreateEventW(nullptr, TRUE, TRUE, nullptr);
    ArmRemovalEvent(d);
    CHECK(d.removalEvent);
    d.threadPresent = CreateThread(nullptr, 0, ThreadPresentD3D12, &d, CREATE_SUSPENDED, nullptr);
    CHECK(d.eventPresent && d.eventPresentFini && d.threadPresent);
    if (resizeBeforeDraw) {
        resize(0, 21);
        CallbackPresentationD3D12(current);
        CHECK(!d.presentEnCours && !d.enEchec && !d.completion.LastSignal());

        // Hold the queue behind a real fence so the resize cannot race the software GPU.
        ComPtr<ID3D12Fence> gate;
        CHECK(SUCCEEDED(d.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gate))));
        CHECK(SUCCEEDED(d.fileCommandes->Wait(gate.Get(), 1)));
        CHECK(d.completion.Signal(*d.fileCommandes, *d.fence));
        resize(48, 32);
        CallbackPresentationD3D12(current);
        CHECK(!d.presentEnCours && !d.enEchec && d.largeurSwap == 64 && d.hauteurSwap == 64);
        resize(63, 21);
        CHECK(SUCCEEDED(gate->Signal(1)));
        WaitForFence(d.fence, 1);
    }
    const UINT64 firstFrame = d.completion.LastSignal() + 1;
    CallbackPresentationD3D12(current);
    CHECK(d.presentEnCours && d.largeurSource == 16 && d.hauteurSource == 8);
    const UINT expectedWidth = resizeBeforeDraw ? 63 : 64;
    const UINT expectedHeight = resizeBeforeDraw ? 21 : 64;
    CHECK(d.largeurSwap == expectedWidth && d.hauteurSwap == expectedHeight);
    VerifyLetterbox(d, resizeBeforeDraw ? RECT{10, 0, 52, 21} : RECT{0, 16, 64, 48});
    resize(32, 48);
    CallbackPresentationD3D12(current);
    CHECK(d.largeurSwap == expectedWidth && d.hauteurSwap == expectedHeight);
    CHECK(ResumeThread(d.threadPresent) == 1);
    CHECK(WaitForSingleObject(d.eventPresentFini, 5000) == WAIT_OBJECT_0);
    CHECK(!d.presentEnCours && !d.enEchec && d.completion.LastSignal() == firstFrame);
    WaitForFence(d.fence, firstFrame);

    CallbackPresentationD3D12(current);
    CHECK(WaitForSingleObject(d.eventPresentFini, 5000) == WAIT_OBJECT_0);
    CHECK(!d.enEchec && d.completion.LastSignal() == firstFrame + 1);
    WaitForFence(d.fence, firstFrame + 1);
    for (auto* buffer : d.backBuffers) {
        CHECK(buffer->GetDesc().Width == 32 && buffer->GetDesc().Height == 48);
    }
    CHECK(SUCCEEDED(d.device->GetDeviceRemovedReason()));
    ComPtr<ID3D12Fence> retirementGate;
    CHECK(SUCCEEDED(d.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&retirementGate))));
    CHECK(SUCCEEDED(d.fileCommandes->Wait(retirementGate.Get(), 1)));
    CHECK(d.completion.Signal(*d.fileCommandes, *d.fence));
    InvalidateD3D12Source(1);
    CHECK(!CanRetireD3D12Source(1) && d.derniereSource && !d.ressourceSource.load());
    auto next = CreateSurfaceResource(d.device, false);
    const int nextToken = AssigneRessourceSourceD3D12(1, next.Get());
    CHECK(nextToken && nextToken != current);
    CallbackPresentationD3D12(nextToken);
    CHECK(!d.presentEnCours && d.derniereSource != next.Get());
    CHECK(SUCCEEDED(retirementGate->Signal(1)));
    WaitForFence(d.fence, d.completion.LastSignal());
    CHECK(CanRetireD3D12Source(1) && !d.derniereSource);
    CallbackPresentationD3D12(current);
    CHECK(!d.derniereSource && !d.presentEnCours);
    auto& other = presentateursD3D12[2];
    ComPtr<ID3D12Fence> gpuGate;
    CHECK(SUCCEEDED(d.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&gpuGate))));
    other.fileCommandes = d.fileCommandes;
    other.fileCommandes->AddRef();
    CHECK(SUCCEEDED(d.device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&other.fence))));
    other.completion.BeginSubmission();
    other.presentEnCours = true;
    WaitingSwapChain blocked;
    CHECK(blocked.entered && blocked.resumed);
    std::thread worker([&] {
        ExecutePresentD3D12(other, &blocked, 0, 0);
        other.presentEnCours = false;
    });
    CHECK(WaitForSingleObject(blocked.entered, 5000) == WAIT_OBJECT_0);
    // Closing the window via WM_CLOSE must release its swap chain before DestroyWindow.
    SendMessageW(window, WM_CLOSE, 0, 0);
    // Retire the other view in two stages: first its Present, then its GPU work.
    FermePresentateurD3D12(2);
    CHECK(other.releasePending && other.fence && other.fileCommandes);
    static int held{}, previous{}, destroyed{}, released{};
    vueApi.target = [](void* item) { return item; };
    vueApi.isAlive = [](void* item, const void*) { return item != nullptr; };
    vueApi.detruitObjet = [](void* item, const void*) { CHECK(item == &held || item == &previous); ++destroyed; };
    vueApi.release = [](void* item) { CHECK(item == &held || item == &previous); ++released; };
    CHECK(DeferD3D12Targets(2, &held, &previous));
    CHECK(SUCCEEDED(other.fileCommandes->Wait(gpuGate.Get(), 1)));
    CHECK(SetEvent(blocked.resumed));
    worker.join();
    CHECK(!blocked.timedOut);
    CHECK(CloseHandle(blocked.entered) && CloseHandle(blocked.resumed));
    CHECK(other.completion.LastSignal() == 1);
    ReleaseCompletedPresenters();
    CHECK(other.releasePending && other.fence && other.fileCommandes);
    CHECK(!destroyed && !released);
    CHECK(SUCCEEDED(gpuGate->Signal(1)));
    WaitForFence(other.fence, 1);
    ReleaseCompletedPresenters();
    CHECK(!other.releasePending && !other.fence && !other.fileCommandes);
    ReleaseCompletedPresenters();
    CHECK(destroyed == 2 && released == 2);
    CHECK(!d.actif && !d.releasePending && !d.threadPresent && !d.swapChain && !d.removalEvent);
    CHECK(!d.ressourceSource.load() && !d.derniereSource && !d.device && !d.fileCommandes);
    CHECK(!d.adapter);
    CHECK(!IsWindow(window));
    CHECK(!D3D12DeviceLost());
    // Simulate the removal notification on an idle worker without resetting a GPU.
    other.session = 2;
    other.eventPresent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    other.removalEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    other.threadPresent = CreateThread(nullptr, 0, ThreadPresentD3D12, &other, 0, nullptr);
    CHECK(other.eventPresent && other.threadPresent && other.removalEvent);
    CHECK(SetEvent(other.removalEvent));
    const auto deadline = GetTickCount64() + 3000;
    while (!other.enEchec.load() && GetTickCount64() < deadline) Sleep(1);
    CHECK(other.enEchec.load() && D3D12DeviceLost());
    FermePresentateurD3D12(2);
    CHECK(!other.threadPresent && !other.eventPresent && !other.removalEvent);
}

} // namespace shared_engine
