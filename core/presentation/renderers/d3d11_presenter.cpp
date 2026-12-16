#include "presentation/view_state.h"
#include "d3d11_presenter.h"
#include "runtime/perf_telemetry.h"
#include "presentation/presentation_extent.h"
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <d3d11.h>
#include <dxgi1_5.h>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

namespace {

constexpr UINT NB_BUFFERS_D3D11_FLIP = 3;
constexpr UINT NB_BUFFERS_D3D11_LEGACY = 2;
static_assert(MAX_SESSIONS <= 16);

struct D3D11Presenter {
    ID3D11Device* device;
    ID3D11DeviceContext* context;
    IDXGISwapChain1* swapChain;
    ID3D11RenderTargetView* backBufferRtv;
    ID3D11RenderTargetView* backBufferRtvSrgb;
    ID3D11VertexShader* vertexShader;
    ID3D11PixelShader* pixelShader;
    ID3D11SamplerState* sampler;
    ID3D11RasterizerState* rasterizerState;
    ID3D11BlendState* blendState;
    ID3D11DepthStencilState* depthStencilState;
    ID3D11ShaderResourceView* sourceSrv;
    ID3D11Texture2D* lastSource;
    HANDLE latencyWaitable;
    ULONGLONG latencyWaitStart;
    UINT bufferCount;
    UINT swapWidth;
    UINT swapHeight;
    UINT sourceWidth;
    UINT sourceHeight;
    UINT swapChainFlags;
    bool allowTearing;
    bool allowDoNotWait;
    bool sourceIsSrgb;
    std::atomic<unsigned> generation{1};
    std::atomic<bool> isActiveFlag{false};
    std::atomic<bool> failedFlag{false};
    std::atomic<bool> presentEnCours{false};
    std::atomic<bool> releasePending{false};
    std::atomic<ID3D11Texture2D*> sourceResource{nullptr};
    SharedPresentationExtent targetExtent;
    std::atomic<std::uint64_t> presentedImageCount{0};
    HWND deferredWindow;
};

struct D3D11PresentSubmission {
    IDXGISwapChain1* swapChain = nullptr;
    UINT baseFlags = 0;
    bool useDoNotWait = false;
    std::uint64_t renderTicks = 0;
};

void AdvanceGenerationD3D11(D3D11Presenter& d) noexcept {
    const unsigned cur = d.generation.load(std::memory_order_relaxed);
    d.generation.store(cur == 0x07ffffffu ? 1u : cur + 1u, std::memory_order_release);
}

std::array<SRWLOCK, MAX_SESSIONS> d3d11PresenterLocks = [] {
    std::array<SRWLOCK, MAX_SESSIONS> locks{};
    for (auto& lock : locks) InitializeSRWLock(&lock);
    return locks;
}();
std::array<D3D11Presenter, MAX_SESSIONS> d3d11Presenters{};

// Fullscreen DXBC shaders (vs_5_0, ps_5_0) copy Unity's bottom-up RenderTexture to the swap chain.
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

template <typename T>
void ReleaseComPtr(T*& objPtr) {
    if (objPtr) {
        objPtr->Release();
        objPtr = nullptr;
    }
}

bool ResolveD3D11Icalls() {
    if (viewApi.nativeTexturePtrIcall && viewApi.glPluginEventIcall) return true;
    if (!viewApi.resolveIcall) return false;
    void* fnTex = viewApi.resolveIcall("UnityEngine.Texture::GetNativeTexturePtr_Injected");
    void* fnGl = viewApi.resolveIcall("UnityEngine.GL::GLIssuePluginEvent");
    if (!fnTex || !fnGl) return false;
    std::memcpy(&viewApi.nativeTexturePtrIcall, &fnTex, sizeof(fnTex));
    std::memcpy(&viewApi.glPluginEventIcall, &fnGl, sizeof(fnGl));
    return true;
}

ID3D11Texture2D* GetD3D11NativeTexturePtr(void* textureUnity) {
    if (!textureUnity || !viewApi.nativeTexturePtrIcall) return nullptr;
    void* nativePtr = UnityNativePointer(textureUnity);
    if (!nativePtr) return nullptr;
    __try {
        void* raw = viewApi.nativeTexturePtrIcall(nativePtr);
        if (!raw) return nullptr;
        auto* unknown = static_cast<IUnknown*>(raw);
        ID3D11Texture2D* texture = nullptr;
        if (SUCCEEDED(unknown->QueryInterface(__uuidof(ID3D11Texture2D),
                                              reinterpret_cast<void**>(&texture))) && texture) {
            return texture;
        }
        ID3D11ShaderResourceView* srv = nullptr;
        if (SUCCEEDED(unknown->QueryInterface(__uuidof(ID3D11ShaderResourceView),
                                              reinterpret_cast<void**>(&srv))) && srv) {
            ID3D11Resource* resource = nullptr;
            srv->GetResource(&resource);
            srv->Release();
            if (resource) {
                resource->QueryInterface(__uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&texture));
                resource->Release();
            }
        }
        return texture;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

DXGI_FORMAT FormatSrvD3D11(DXGI_FORMAT format) {
    // Only typeless textures can be reinterpreted in D3D11; typed textures must keep their exact format.
    switch (format) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default:
        return format;
    }
}

bool IsD3D11SrgbFormat(DXGI_FORMAT format) {
    return format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
}

void LogD3D11Error(int s, const char* stage, HRESULT hr) {
    char msg[128]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "view=d3d11_error session=%c stage=%s hr=0x%08lx",
                SessionLetter(s), stage ? stage : "unknown", static_cast<unsigned long>(hr));
    Log(msg);
}

bool CreateD3D11BackBufferRtv(D3D11Presenter& d) {
    ID3D11Texture2D* backBuffer = nullptr;
    if (FAILED(d.swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&backBuffer)))
        || !backBuffer) {
        return false;
    }
    const HRESULT hr = d.device->CreateRenderTargetView(backBuffer, nullptr, &d.backBufferRtv);
    if (SUCCEEDED(hr) && d.backBufferRtv) {
        D3D11_RENDER_TARGET_VIEW_DESC srgbDesc{};
        srgbDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        srgbDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
        if (FAILED(d.device->CreateRenderTargetView(backBuffer, &srgbDesc, &d.backBufferRtvSrgb))) {
            ReleaseComPtr(d.backBufferRtvSrgb);
        }
    }
    backBuffer->Release();
    return SUCCEEDED(hr) && d.backBufferRtv != nullptr;
}

bool ReleaseD3D11ResourcesLocked(D3D11Presenter& d, HWND* windowToDestroy = nullptr) {
    d.isActiveFlag.store(false, std::memory_order_release);
    d.failedFlag.store(false, std::memory_order_release);
    AdvanceGenerationD3D11(d);
    if (d.presentEnCours.load(std::memory_order_acquire)) {
        // Keep the swap chain and HWND alive until Present returns on the render thread.
        d.releasePending.store(true, std::memory_order_release);
        return false;
    }
    d.releasePending.store(false, std::memory_order_release);
    if (ID3D11Texture2D* src = d.sourceResource.exchange(nullptr, std::memory_order_acq_rel)) {
        src->Release();
    }
    ReleaseComPtr(d.sourceSrv);
    ReleaseComPtr(d.lastSource);
    ReleaseComPtr(d.backBufferRtvSrgb);
    ReleaseComPtr(d.backBufferRtv);
    ReleaseComPtr(d.depthStencilState);
    ReleaseComPtr(d.blendState);
    ReleaseComPtr(d.rasterizerState);
    ReleaseComPtr(d.sampler);
    ReleaseComPtr(d.pixelShader);
    ReleaseComPtr(d.vertexShader);
    if (d.latencyWaitable) {
        CloseHandle(d.latencyWaitable);
        d.latencyWaitable = nullptr;
    }
    ReleaseComPtr(d.swapChain);
    ReleaseComPtr(d.context);
    ReleaseComPtr(d.device);
    d.latencyWaitStart = 0;
    d.bufferCount = 0;
    d.swapWidth = 0;
    d.swapHeight = 0;
    d.sourceWidth = 0;
    d.sourceHeight = 0;
    d.swapChainFlags = 0;
    d.allowTearing = false;
    d.allowDoNotWait = false;
    d.sourceIsSrgb = false;
    d.targetExtent.Store(0, 0);
    d.presentedImageCount.store(0, std::memory_order_release);
    if (windowToDestroy) {
        *windowToDestroy = d.deferredWindow;
    }
    d.deferredWindow = nullptr;
    return true;
}

// Preserves the exact D3D11 immediate-context slots touched by our fullscreen blit
// so Unity's native GfxDeviceD3D11 state cache stays consistent.
struct ScopedD3D11ContextState {
    ID3D11DeviceContext* ctx = nullptr;
    ID3D11RenderTargetView* rtvs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
    ID3D11UnorderedAccessView* uavs[D3D11_1_UAV_SLOT_COUNT]{};
    UINT rtvCount = D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;
    UINT uavEnd = 0;
    ID3D11DepthStencilView* dsv = nullptr;
    UINT numViewports = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_VIEWPORT viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    UINT numScissors = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
    D3D11_RECT scissors[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE]{};
    ID3D11RasterizerState* rs = nullptr;
    ID3D11BlendState* blend = nullptr;
    FLOAT blendFactor[4]{};
    UINT sampleMask = 0xffffffffu;
    ID3D11DepthStencilState* dss = nullptr;
    UINT stencilRef = 0;
    ID3D11InputLayout* inputLayout = nullptr;
    D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    ID3D11VertexShader* vs = nullptr;
    ID3D11PixelShader* ps = nullptr;
    ID3D11GeometryShader* gs = nullptr;
    ID3D11HullShader* hs = nullptr;
    ID3D11DomainShader* ds = nullptr;
    ID3D11ShaderResourceView* psSrv = nullptr;
    ID3D11SamplerState* psSampler = nullptr;

    ScopedD3D11ContextState(ID3D11DeviceContext* context, D3D_FEATURE_LEVEL level) : ctx(context) {
        if (!ctx) return;
        ctx->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, rtvs, &dsv);
        // OMSetRenderTargets also unbinds pixel shader UAVs. The two arrays share
        // output slots, so preserve gaps and start UAVs after the last live RTV.
        while (rtvCount && !rtvs[rtvCount - 1]) --rtvCount;
        if (level >= D3D_FEATURE_LEVEL_11_0) {
            uavEnd = level >= D3D_FEATURE_LEVEL_11_1 ? D3D11_1_UAV_SLOT_COUNT : D3D11_PS_CS_UAV_REGISTER_COUNT;
            if (uavEnd > rtvCount) {
                ctx->OMGetRenderTargetsAndUnorderedAccessViews(
                    0, nullptr, nullptr, rtvCount, uavEnd - rtvCount, uavs + rtvCount);
                while (uavEnd > rtvCount && !uavs[uavEnd - 1]) --uavEnd;
            }
        }
        ctx->RSGetViewports(&numViewports, viewports);
        ctx->RSGetScissorRects(&numScissors, scissors);
        ctx->RSGetState(&rs);
        ctx->OMGetBlendState(&blend, blendFactor, &sampleMask);
        ctx->OMGetDepthStencilState(&dss, &stencilRef);
        ctx->IAGetInputLayout(&inputLayout);
        ctx->IAGetPrimitiveTopology(&topology);
        UINT zero = 0;
        ctx->VSGetShader(&vs, nullptr, &zero);
        zero = 0;
        ctx->PSGetShader(&ps, nullptr, &zero);
        zero = 0;
        ctx->GSGetShader(&gs, nullptr, &zero);
        zero = 0;
        ctx->HSGetShader(&hs, nullptr, &zero);
        zero = 0;
        ctx->DSGetShader(&ds, nullptr, &zero);
        ctx->PSGetShaderResources(0, 1, &psSrv);
        ctx->PSGetSamplers(0, 1, &psSampler);
    }

    ~ScopedD3D11ContextState() {
        if (!ctx) return;
        // Unbind our source SRV first so restoring Unity's RTV cannot trigger a D3D11 hazard.
        ID3D11ShaderResourceView* nullSrv = nullptr;
        ctx->PSSetShaderResources(0, 1, &nullSrv);
        if (uavEnd > rtvCount) {
            // Preserve append/consume counters across the blit.
            std::array<UINT, D3D11_1_UAV_SLOT_COUNT> counts;
            counts.fill(UINT(-1));
            ctx->OMSetRenderTargetsAndUnorderedAccessViews(
                rtvCount, rtvs, dsv, rtvCount, uavEnd - rtvCount, uavs + rtvCount, counts.data());
        } else {
            ctx->OMSetRenderTargets(rtvCount, rtvs, dsv);
        }
        ctx->PSSetShaderResources(0, 1, &psSrv);
        ctx->PSSetSamplers(0, 1, &psSampler);
        ctx->RSSetViewports(numViewports, viewports);
        ctx->RSSetScissorRects(numScissors, scissors);
        ctx->RSSetState(rs);
        ctx->OMSetBlendState(blend, blendFactor, sampleMask);
        ctx->OMSetDepthStencilState(dss, stencilRef);
        ctx->IASetInputLayout(inputLayout);
        ctx->IASetPrimitiveTopology(topology);
        ctx->VSSetShader(vs, nullptr, 0);
        ctx->PSSetShader(ps, nullptr, 0);
        ctx->GSSetShader(gs, nullptr, 0);
        ctx->HSSetShader(hs, nullptr, 0);
        ctx->DSSetShader(ds, nullptr, 0);

        for (auto*& rtv : rtvs) ReleaseComPtr(rtv);
        for (UINT i = rtvCount; i < uavEnd; ++i) ReleaseComPtr(uavs[i]);
        ReleaseComPtr(dsv);
        ReleaseComPtr(rs);
        ReleaseComPtr(blend);
        ReleaseComPtr(dss);
        ReleaseComPtr(inputLayout);
        ReleaseComPtr(vs);
        ReleaseComPtr(ps);
        ReleaseComPtr(gs);
        ReleaseComPtr(hs);
        ReleaseComPtr(ds);
        ReleaseComPtr(psSrv);
        ReleaseComPtr(psSampler);
    }

    ScopedD3D11ContextState(const ScopedD3D11ContextState&) = delete;
    ScopedD3D11ContextState& operator=(const ScopedD3D11ContextState&) = delete;
};

bool AssignD3D11SourceResource(int s, ID3D11Texture2D* ownedTexture, unsigned& generationOut) {
    AcquireSRWLockExclusive(&d3d11PresenterLocks[s]);
    auto& d = d3d11Presenters[s];
    if (!IsD3D11PresenterActive(s)) {
        ReleaseSRWLockExclusive(&d3d11PresenterLocks[s]);
        ownedTexture->Release();
        return false;
    }
    ID3D11Texture2D* prevObj = nullptr;
    if (d.sourceResource.load(std::memory_order_acquire) == ownedTexture) {
        prevObj = ownedTexture;
    } else {
        prevObj = d.sourceResource.exchange(ownedTexture, std::memory_order_acq_rel);
        // Advance generation on source replacement so any GL.IssuePluginEvent still in flight
        // for the previous texture is rejected by CallbackPresentationD3D11.
        if (prevObj != nullptr) {
            AdvanceGenerationD3D11(d);
        }
    }
    generationOut = d.generation.load(std::memory_order_acquire);
    ReleaseSRWLockExclusive(&d3d11PresenterLocks[s]);
    if (prevObj) prevObj->Release();
    return true;
}

D3D11PresentSubmission PresentImageD3D11Locked(int s, unsigned expectedGen, std::uint64_t renderStart) {
    D3D11PresentSubmission submission{};
    auto& d = d3d11Presenters[s];
    if (!d.isActiveFlag.load(std::memory_order_acquire) || d.failedFlag.load(std::memory_order_acquire)
        || d.generation.load(std::memory_order_acquire) != expectedGen
        || d.presentEnCours.load(std::memory_order_acquire)
        || !d.swapChain || !d.device || !d.context) {
        return submission;
    }
    ID3D11Texture2D* src = d.sourceResource.load(std::memory_order_acquire);
    const auto [targetW, targetH] = d.targetExtent.Load();
    if (!src || targetW == 0 || targetH == 0) return submission;

    if (d.latencyWaitable) {
        if (WaitForSingleObject(d.latencyWaitable, 0) != WAIT_OBJECT_0) {
            const ULONGLONG nowTick = GetTickCount64();
            if (!d.latencyWaitStart) {
                d.latencyWaitStart = nowTick;
            }
            if (nowTick - d.latencyWaitStart < 200) {
                RecordD3D12SkipPerf();
                return submission;
            }
            d.latencyWaitStart = 0;
        } else {
            d.latencyWaitStart = 0;
        }
    }

    {
        ScopedD3D11ContextState saved(d.context, d.device->GetFeatureLevel());

        if (targetW != d.swapWidth || targetH != d.swapHeight) {
            d.context->OMSetRenderTargets(0, nullptr, nullptr);
            ReleaseComPtr(d.backBufferRtvSrgb);
            ReleaseComPtr(d.backBufferRtv);
            const HRESULT hrResize = d.swapChain->ResizeBuffers(
                d.bufferCount, targetW, targetH, DXGI_FORMAT_R8G8B8A8_UNORM, d.swapChainFlags);
            if (FAILED(hrResize) || !CreateD3D11BackBufferRtv(d)) {
                LogD3D11Error(s, "resize", hrResize);
                d.failedFlag.store(true, std::memory_order_release);
                return submission;
            }
            d.swapWidth = targetW;
            d.swapHeight = targetH;
        }

        if (!d.backBufferRtv) {
            d.failedFlag.store(true, std::memory_order_release);
            return submission;
        }

        if (src != d.lastSource || !d.sourceSrv) {
            D3D11_TEXTURE2D_DESC desc{};
            src->GetDesc(&desc);
            D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
            srvDesc.Format = FormatSrvD3D11(desc.Format);
            srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Texture2D.MipLevels = 1;
            ID3D11ShaderResourceView* newSrv = nullptr;
            const HRESULT hrSrv = d.device->CreateShaderResourceView(src, &srvDesc, &newSrv);
            if (FAILED(hrSrv) || !newSrv) {
                LogD3D11Error(s, "srv", hrSrv);
                d.failedFlag.store(true, std::memory_order_release);
                return submission;
            }
            src->AddRef();
            ReleaseComPtr(d.lastSource);
            ReleaseComPtr(d.sourceSrv);
            d.lastSource = src;
            d.sourceSrv = newSrv;
            d.sourceIsSrgb = IsD3D11SrgbFormat(srvDesc.Format);
            d.sourceWidth = desc.Width;
            d.sourceHeight = desc.Height;
        }

        // Bind our back buffer first to unbind Unity's RenderTexture RTV before sampling it.
        ID3D11RenderTargetView* targetRtv = (d.sourceIsSrgb && d.backBufferRtvSrgb)
            ? d.backBufferRtvSrgb : d.backBufferRtv;
        d.context->OMSetRenderTargets(1, &targetRtv, nullptr);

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
            d.context->ClearRenderTargetView(targetRtv, blackColor);
        }

        const D3D11_VIEWPORT vp{
            static_cast<FLOAT>(dstLeft), static_cast<FLOAT>(dstTop),
            static_cast<FLOAT>(imgW), static_cast<FLOAT>(imgH), 0.0f, 1.0f};
        const D3D11_RECT scissor{dstLeft, dstTop, dstLeft + imgW, dstTop + imgH};
        constexpr FLOAT blendFactor[4]{0.0f, 0.0f, 0.0f, 0.0f};
        d.context->RSSetViewports(1, &vp);
        d.context->RSSetScissorRects(1, &scissor);
        d.context->RSSetState(d.rasterizerState);
        d.context->OMSetBlendState(d.blendState, blendFactor, 0xffffffffu);
        d.context->OMSetDepthStencilState(d.depthStencilState, 0);
        d.context->IASetInputLayout(nullptr);
        d.context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        d.context->VSSetShader(d.vertexShader, nullptr, 0);
        d.context->PSSetShader(d.pixelShader, nullptr, 0);
        d.context->GSSetShader(nullptr, nullptr, 0);
        d.context->HSSetShader(nullptr, nullptr, 0);
        d.context->DSSetShader(nullptr, nullptr, 0);
        d.context->PSSetSamplers(0, 1, &d.sampler);
        d.context->PSSetShaderResources(0, 1, &d.sourceSrv);
        d.context->Draw(3, 0);
    }

    submission.renderTicks = PerfClock() - renderStart;
    submission.baseFlags = d.allowTearing ? DXGI_PRESENT_ALLOW_TEARING : 0;
    submission.useDoNotWait = d.allowDoNotWait;
    submission.swapChain = d.swapChain;
    submission.swapChain->AddRef();
    d.presentEnCours.store(true, std::memory_order_release);
    return submission;
}

void ExecutePresentD3D11Unlocked(int s, unsigned expectedGen, const D3D11PresentSubmission& sub) {
    auto& d = d3d11Presenters[s];
    const UINT presentFlags = sub.baseFlags | (sub.useDoNotWait ? DXGI_PRESENT_DO_NOT_WAIT : 0);
    bool disableDoNotWait = false;
    HRESULT hrPresent = E_FAIL;
    std::uint64_t presentTicks = 0;
    __try {
        const std::uint64_t presStartTick = PerfClock();
        hrPresent = sub.swapChain->Present(0, presentFlags);
        if (hrPresent == DXGI_ERROR_INVALID_CALL && sub.useDoNotWait) {
            disableDoNotWait = true;
            hrPresent = sub.swapChain->Present(0, sub.baseFlags);
        }
        presentTicks = PerfClock() - presStartTick;
    } __finally {
        sub.swapChain->Release();
        if (d.generation.load(std::memory_order_acquire) == expectedGen) {
            if (disableDoNotWait) d.allowDoNotWait = false;
            if (hrPresent == DXGI_STATUS_OCCLUDED || hrPresent == DXGI_ERROR_WAS_STILL_DRAWING) {
                RecordD3D12SkipPerf();
            } else if (SUCCEEDED(hrPresent)) {
                d.presentedImageCount.fetch_add(1, std::memory_order_release);
                RecordD3D12RenderThreadPerf(sub.renderTicks, presentTicks);
            } else {
                LogD3D11Error(s, "present", hrPresent);
                d.failedFlag.store(true, std::memory_order_release);
            }
        }
        d.presentEnCours.store(false, std::memory_order_release);
    }
}

void PresentD3D11Image(int s, unsigned expectedGen) {
    if (!IsSecondarySession(s)) return;
    const auto renderStart = PerfClock();
    if (!TryAcquireSRWLockExclusive(&d3d11PresenterLocks[s])) {
        RecordD3D12SkipPerf();
        return;
    }
    D3D11PresentSubmission submission{};
    __try {
        submission = PresentImageD3D11Locked(s, expectedGen, renderStart);
    } __finally {
        ReleaseSRWLockExclusive(&d3d11PresenterLocks[s]);
    }
    // DXGI Present may send messages to the HWND thread; never hold the presenter lock across it.
    if (submission.swapChain) {
        ExecutePresentD3D11Unlocked(s, expectedGen, submission);
    }
}

void __stdcall CallbackPresentationD3D11(int eventId) {
    const int s = eventId & 0xF;
    const unsigned gen = static_cast<unsigned>(eventId) >> 4;
    if (!IsSecondarySession(s) || gen == 0) return;
    __try {
        PresentD3D11Image(s, gen);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (d3d11Presenters[s].generation.load(std::memory_order_acquire) == gen) {
            d3d11Presenters[s].failedFlag.store(true, std::memory_order_release);
        }
    }
}

} // namespace

void ResizeD3D11Presenter(int s, std::uint32_t width, std::uint32_t height) {
    if (!IsSecondarySession(s) || width == 0 || height == 0) return;
    d3d11Presenters[s].targetExtent.Store(width, height);
}

bool IsD3D11PresenterActive(int s) {
    if (!IsSecondarySession(s)) return false;
    return d3d11Presenters[s].isActiveFlag.load(std::memory_order_acquire)
        && !d3d11Presenters[s].failedFlag.load(std::memory_order_acquire);
}

D3D11PresentationStatus GetD3D11PresentationStatus(int s) {
    if (!IsSecondarySession(s)) return {};
    const auto& d = d3d11Presenters[s];
    const bool isActiveFlag = d.isActiveFlag.load(std::memory_order_acquire);
    const bool failure = d.failedFlag.load(std::memory_order_acquire);
    return {isActiveFlag && !failure, isActiveFlag && failure, d.presentedImageCount.load(std::memory_order_acquire)};
}

void CloseD3D11Presenter(int s) {
    if (!IsSecondarySession(s)) return;
    HWND toDestroy = nullptr;
    AcquireSRWLockExclusive(&d3d11PresenterLocks[s]);
    ReleaseD3D11ResourcesLocked(d3d11Presenters[s], &toDestroy);
    ReleaseSRWLockExclusive(&d3d11PresenterLocks[s]);
    if (toDestroy && IsWindow(toDestroy)) DestroyWindow(toDestroy);
}

bool DeferD3D11WindowDestruction(int s, HWND window) {
    if (!IsSecondarySession(s) || !window) return false;
    AcquireSRWLockExclusive(&d3d11PresenterLocks[s]);
    auto& d = d3d11Presenters[s];
    const bool pendingFlag = d.releasePending.load(std::memory_order_acquire);
    if (pendingFlag) {
        d.deferredWindow = window;
    }
    ReleaseSRWLockExclusive(&d3d11PresenterLocks[s]);
    return pendingFlag;
}

void ReleaseCompletedD3D11Presenters() {
    for (int s = FIRST_SECONDARY_SESSION; s < MAX_SESSIONS; ++s) {
        auto& pending = d3d11Presenters[s].releasePending;
        if (!pending.load(std::memory_order_acquire)) continue;
        if (!TryAcquireSRWLockExclusive(&d3d11PresenterLocks[s])) continue;
        HWND toDestroy = nullptr;
        if (pending.load(std::memory_order_relaxed)) {
            ReleaseD3D11ResourcesLocked(d3d11Presenters[s], &toDestroy);
        }
        ReleaseSRWLockExclusive(&d3d11PresenterLocks[s]);
        if (toDestroy && IsWindow(toDestroy)) DestroyWindow(toDestroy);
    }
}

bool InitializeD3D11Presenter(int s, HWND wnd, void* textureUnity, int srcWidth, int srcHeight,
                                 const char** failReason) {
    auto failure = [&](const char* reasonStr) {
        if (failReason) *failReason = reasonStr;
        return false;
    };
    if (!IsSecondarySession(s) || !wnd || !textureUnity || viewApi.graphicsDeviceType(nullptr) != DIRECT3D11) {
        return failure("d3d11_device_incompatible");
    }
    if (!ResolveD3D11Icalls()) {
        return failure("d3d11_icall_missing");
    }
    ID3D11Texture2D* resourceObj = GetD3D11NativeTexturePtr(textureUnity);
    if (!resourceObj) {
        return failure("d3d11_resource_missing");
    }

    ID3D11Device* dev = nullptr;
    resourceObj->GetDevice(&dev);
    if (!dev) {
        resourceObj->Release();
        return failure("d3d11_device_missing");
    }
    ID3D11DeviceContext* ctx = nullptr;
    dev->GetImmediateContext(&ctx);
    if (!ctx) {
        dev->Release();
        resourceObj->Release();
        return failure("d3d11_context_missing");
    }

    IDXGIDevice* dxgiDevice = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGIFactory2* factory2 = nullptr;
    if (FAILED(dev->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDevice))) || !dxgiDevice
        || FAILED(dxgiDevice->GetAdapter(&adapter)) || !adapter
        || FAILED(adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory2))) || !factory2) {
        ReleaseComPtr(factory2);
        ReleaseComPtr(adapter);
        ReleaseComPtr(dxgiDevice);
        ctx->Release();
        dev->Release();
        resourceObj->Release();
        return failure("d3d11_dxgi_factory_missing");
    }
    ReleaseComPtr(adapter);
    ReleaseComPtr(dxgiDevice);

    AcquireSRWLockExclusive(&d3d11PresenterLocks[s]);
    auto& d = d3d11Presenters[s];
    HWND toDestroy = nullptr;
    if (!ReleaseD3D11ResourcesLocked(d, &toDestroy)) {
        ReleaseSRWLockExclusive(&d3d11PresenterLocks[s]);
        ReleaseComPtr(factory2);
        ctx->Release();
        dev->Release();
        resourceObj->Release();
        return failure("d3d11_closing");
    }
    d.device = dev;
    d.context = ctx;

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
    do {
        IDXGIFactory5* factory5 = nullptr;
        if (SUCCEEDED(factory2->QueryInterface(__uuidof(IDXGIFactory5), reinterpret_cast<void**>(&factory5))) && factory5) {
            BOOL tearing = FALSE;
            if (SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing)))) {
                d.allowTearing = tearing != FALSE;
            }
            factory5->Release();
        }
        const UINT baseFlags = d.allowTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
        d.bufferCount = NB_BUFFERS_D3D11_FLIP;
        d.swapChainFlags = baseFlags | DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

        DXGI_SWAP_CHAIN_DESC1 descSwap{};
        descSwap.Width = swapWidth;
        descSwap.Height = swapHeight;
        descSwap.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        descSwap.SampleDesc = {1, 0};
        descSwap.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        descSwap.BufferCount = d.bufferCount;
        descSwap.Scaling = DXGI_SCALING_STRETCH;
        descSwap.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        descSwap.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        descSwap.Flags = d.swapChainFlags;
        HRESULT hrSwap = factory2->CreateSwapChainForHwnd(d.device, wnd, &descSwap, nullptr, nullptr, &d.swapChain);
        if (FAILED(hrSwap) || !d.swapChain) {
            d.swapChainFlags = baseFlags;
            descSwap.Flags = d.swapChainFlags;
            hrSwap = factory2->CreateSwapChainForHwnd(d.device, wnd, &descSwap, nullptr, nullptr, &d.swapChain);
        }
        if ((FAILED(hrSwap) || !d.swapChain) && d.allowTearing) {
            d.allowTearing = false;
            d.swapChainFlags = 0;
            descSwap.Flags = 0;
            hrSwap = factory2->CreateSwapChainForHwnd(d.device, wnd, &descSwap, nullptr, nullptr, &d.swapChain);
        }
        if (FAILED(hrSwap) || !d.swapChain) {
            // Fallback for drivers that reject flip-model swap chains.
            d.allowTearing = false;
            d.swapChainFlags = 0;
            d.bufferCount = NB_BUFFERS_D3D11_LEGACY;
            descSwap.BufferCount = d.bufferCount;
            descSwap.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            descSwap.Flags = 0;
            hrSwap = factory2->CreateSwapChainForHwnd(d.device, wnd, &descSwap, nullptr, nullptr, &d.swapChain);
        }
        if (FAILED(hrSwap) || !d.swapChain) break;

        factory2->MakeWindowAssociation(wnd, DXGI_MWA_NO_ALT_ENTER);
        if ((d.swapChainFlags & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) != 0) {
            IDXGISwapChain2* swap2 = nullptr;
            if (SUCCEEDED(d.swapChain->QueryInterface(__uuidof(IDXGISwapChain2), reinterpret_cast<void**>(&swap2))) && swap2) {
                swap2->SetMaximumFrameLatency(2);
                d.latencyWaitable = swap2->GetFrameLatencyWaitableObject();
                swap2->Release();
            }
        }
        d.allowDoNotWait = true;

        if (!CreateD3D11BackBufferRtv(d)) break;
        if (FAILED(d.device->CreateVertexShader(VS_DXBC, sizeof(VS_DXBC), nullptr, &d.vertexShader)) || !d.vertexShader) break;
        if (FAILED(d.device->CreatePixelShader(PS_DXBC, sizeof(PS_DXBC), nullptr, &d.pixelShader)) || !d.pixelShader) break;

        D3D11_SAMPLER_DESC samplerDesc{};
        samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
        samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
        samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
        samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;
        if (FAILED(d.device->CreateSamplerState(&samplerDesc, &d.sampler)) || !d.sampler) break;

        D3D11_RASTERIZER_DESC rsDesc{};
        rsDesc.FillMode = D3D11_FILL_SOLID;
        rsDesc.CullMode = D3D11_CULL_NONE;
        rsDesc.DepthClipEnable = FALSE;
        rsDesc.ScissorEnable = TRUE;
        if (FAILED(d.device->CreateRasterizerState(&rsDesc, &d.rasterizerState)) || !d.rasterizerState) break;

        D3D11_BLEND_DESC blendDesc{};
        blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        if (FAILED(d.device->CreateBlendState(&blendDesc, &d.blendState)) || !d.blendState) break;

        D3D11_DEPTH_STENCIL_DESC dssDesc{};
        dssDesc.DepthEnable = FALSE;
        dssDesc.StencilEnable = FALSE;
        if (FAILED(d.device->CreateDepthStencilState(&dssDesc, &d.depthStencilState)) || !d.depthStencilState) break;

        if (ID3D11Texture2D* prev = d.sourceResource.exchange(resourceObj, std::memory_order_acq_rel)) {
            prev->Release();
        }
        resourceObj = nullptr;
        d.failedFlag.store(false, std::memory_order_release);
        d.isActiveFlag.store(true, std::memory_order_release);
        ok = true;
    } while (false);

    const bool tearingEnabled = ok && d.allowTearing;
    if (!ok) {
        ReleaseD3D11ResourcesLocked(d);
    }
    ReleaseSRWLockExclusive(&d3d11PresenterLocks[s]);
    if (toDestroy && IsWindow(toDestroy)) DestroyWindow(toDestroy);
    if (resourceObj) resourceObj->Release();
    ReleaseComPtr(factory2);

    if (ok) {
        char msg[96]{};
        _snprintf_s(msg, sizeof(msg), _TRUNCATE, "view=presenter_ready session=%c backend=d3d11 tearing=%d",
                    SessionLetter(s), tearingEnabled ? 1 : 0);
        Log(msg);
    } else if (failReason) {
        *failReason = "d3d11_pipeline_rejected";
    }
    return ok;
}

bool ScheduleD3D11Presentation(int s, void* textureUnity) {
    if (!IsD3D11PresenterActive(s) || !viewApi.glPluginEventIcall) return false;
    auto* texture = GetD3D11NativeTexturePtr(textureUnity);
    if (!texture) return false;
    unsigned gen = 0;
    if (!AssignD3D11SourceResource(s, texture, gen)) return false;
    const int eventId = static_cast<int>((gen << 4) | static_cast<unsigned>(s));
    viewApi.glPluginEventIcall(reinterpret_cast<void*>(&CallbackPresentationD3D11), eventId);
    return true;
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
