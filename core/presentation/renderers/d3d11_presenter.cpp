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

struct PresentateurD3D11 {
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
    ID3D11Texture2D* derniereSource;
    HANDLE objetLatence;
    ULONGLONG debutAttenteLatence;
    UINT nbBuffers;
    UINT largeurSwap;
    UINT hauteurSwap;
    UINT largeurSource;
    UINT hauteurSource;
    UINT drapeauxSwapChain;
    bool autoriseTearing;
    bool autoriseDoNotWait;
    bool sourceEstSrgb;
    std::atomic<unsigned> generation{1};
    std::atomic<bool> actif{false};
    std::atomic<bool> enEchec{false};
    std::atomic<bool> presentEnCours{false};
    std::atomic<bool> releasePending{false};
    std::atomic<ID3D11Texture2D*> ressourceSource{nullptr};
    SharedPresentationExtent tailleCible;
    std::atomic<std::uint64_t> imagesPresentees{0};
    HWND fenetreDifferee;
};

struct D3D11PresentSubmission {
    IDXGISwapChain1* swapChain = nullptr;
    UINT drapeauxBase = 0;
    bool utiliseDoNotWait = false;
    std::uint64_t renderTicks = 0;
};

void AdvanceGenerationD3D11(PresentateurD3D11& d) noexcept {
    const unsigned cur = d.generation.load(std::memory_order_relaxed);
    d.generation.store(cur == 0x07ffffffu ? 1u : cur + 1u, std::memory_order_release);
}

std::array<SRWLOCK, MAX_SESSIONS> verrousPresentateurD3D11 = [] {
    std::array<SRWLOCK, MAX_SESSIONS> locks{};
    for (auto& lock : locks) InitializeSRWLock(&lock);
    return locks;
}();
std::array<PresentateurD3D11, MAX_SESSIONS> presentateursD3D11{};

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
void RelacheCom(T*& objet) {
    if (objet) {
        objet->Release();
        objet = nullptr;
    }
}

bool ResoutIcallsD3D11() {
    if (vueApi.pointeurTextureNatifIcall && vueApi.evenementPluginGlIcall) return true;
    if (!vueApi.resolveIcall) return false;
    void* fnTex = vueApi.resolveIcall("UnityEngine.Texture::GetNativeTexturePtr_Injected");
    void* fnGl = vueApi.resolveIcall("UnityEngine.GL::GLIssuePluginEvent");
    if (!fnTex || !fnGl) return false;
    std::memcpy(&vueApi.pointeurTextureNatifIcall, &fnTex, sizeof(fnTex));
    std::memcpy(&vueApi.evenementPluginGlIcall, &fnGl, sizeof(fnGl));
    return true;
}

ID3D11Texture2D* PointeurTextureNatifD3D11(void* textureUnity) {
    if (!textureUnity || !vueApi.pointeurTextureNatifIcall) return nullptr;
    void* natif = PointeurNatifUnity(textureUnity);
    if (!natif) return nullptr;
    __try {
        void* raw = vueApi.pointeurTextureNatifIcall(natif);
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

bool EstFormatSrgbD3D11(DXGI_FORMAT format) {
    return format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
}

void LogErreurD3D11(int s, const char* stage, HRESULT hr) {
    char msg[128]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "view=d3d11_error session=%c stage=%s hr=0x%08lx",
                LettreSession(s), stage ? stage : "unknown", static_cast<unsigned long>(hr));
    Log(msg);
}

bool CreeRtvBackBufferD3D11(PresentateurD3D11& d) {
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
            RelacheCom(d.backBufferRtvSrgb);
        }
    }
    backBuffer->Release();
    return SUCCEEDED(hr) && d.backBufferRtv != nullptr;
}

bool LibereRessourcesD3D11SousVerrou(PresentateurD3D11& d, HWND* fenetreADetruire = nullptr) {
    d.actif.store(false, std::memory_order_release);
    d.enEchec.store(false, std::memory_order_release);
    AdvanceGenerationD3D11(d);
    if (d.presentEnCours.load(std::memory_order_acquire)) {
        // Keep the swap chain and HWND alive until Present returns on the render thread.
        d.releasePending.store(true, std::memory_order_release);
        return false;
    }
    d.releasePending.store(false, std::memory_order_release);
    if (ID3D11Texture2D* src = d.ressourceSource.exchange(nullptr, std::memory_order_acq_rel)) {
        src->Release();
    }
    RelacheCom(d.sourceSrv);
    RelacheCom(d.derniereSource);
    RelacheCom(d.backBufferRtvSrgb);
    RelacheCom(d.backBufferRtv);
    RelacheCom(d.depthStencilState);
    RelacheCom(d.blendState);
    RelacheCom(d.rasterizerState);
    RelacheCom(d.sampler);
    RelacheCom(d.pixelShader);
    RelacheCom(d.vertexShader);
    if (d.objetLatence) {
        CloseHandle(d.objetLatence);
        d.objetLatence = nullptr;
    }
    RelacheCom(d.swapChain);
    RelacheCom(d.context);
    RelacheCom(d.device);
    d.debutAttenteLatence = 0;
    d.nbBuffers = 0;
    d.largeurSwap = 0;
    d.hauteurSwap = 0;
    d.largeurSource = 0;
    d.hauteurSource = 0;
    d.drapeauxSwapChain = 0;
    d.autoriseTearing = false;
    d.autoriseDoNotWait = false;
    d.sourceEstSrgb = false;
    d.tailleCible.Store(0, 0);
    d.imagesPresentees.store(0, std::memory_order_release);
    if (fenetreADetruire) {
        *fenetreADetruire = d.fenetreDifferee;
    }
    d.fenetreDifferee = nullptr;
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

        for (auto*& rtv : rtvs) RelacheCom(rtv);
        for (UINT i = rtvCount; i < uavEnd; ++i) RelacheCom(uavs[i]);
        RelacheCom(dsv);
        RelacheCom(rs);
        RelacheCom(blend);
        RelacheCom(dss);
        RelacheCom(inputLayout);
        RelacheCom(vs);
        RelacheCom(ps);
        RelacheCom(gs);
        RelacheCom(hs);
        RelacheCom(ds);
        RelacheCom(psSrv);
        RelacheCom(psSampler);
    }

    ScopedD3D11ContextState(const ScopedD3D11ContextState&) = delete;
    ScopedD3D11ContextState& operator=(const ScopedD3D11ContextState&) = delete;
};

bool AssigneRessourceSourceD3D11(int s, ID3D11Texture2D* ownedTexture, unsigned& generationOut) {
    AcquireSRWLockExclusive(&verrousPresentateurD3D11[s]);
    auto& d = presentateursD3D11[s];
    if (!EstPresentateurD3D11Actif(s)) {
        ReleaseSRWLockExclusive(&verrousPresentateurD3D11[s]);
        ownedTexture->Release();
        return false;
    }
    ID3D11Texture2D* precedente = nullptr;
    if (d.ressourceSource.load(std::memory_order_acquire) == ownedTexture) {
        precedente = ownedTexture;
    } else {
        precedente = d.ressourceSource.exchange(ownedTexture, std::memory_order_acq_rel);
        // Advance generation on source replacement so any GL.IssuePluginEvent still in flight
        // for the previous texture is rejected by CallbackPresentationD3D11.
        if (precedente != nullptr) {
            AdvanceGenerationD3D11(d);
        }
    }
    generationOut = d.generation.load(std::memory_order_acquire);
    ReleaseSRWLockExclusive(&verrousPresentateurD3D11[s]);
    if (precedente) precedente->Release();
    return true;
}

D3D11PresentSubmission PresentImageD3D11Locked(int s, unsigned expectedGen, std::uint64_t renderStart) {
    D3D11PresentSubmission submission{};
    auto& d = presentateursD3D11[s];
    if (!d.actif.load(std::memory_order_acquire) || d.enEchec.load(std::memory_order_acquire)
        || d.generation.load(std::memory_order_acquire) != expectedGen
        || d.presentEnCours.load(std::memory_order_acquire)
        || !d.swapChain || !d.device || !d.context) {
        return submission;
    }
    ID3D11Texture2D* src = d.ressourceSource.load(std::memory_order_acquire);
    const auto [cibleW, cibleH] = d.tailleCible.Load();
    if (!src || cibleW == 0 || cibleH == 0) return submission;

    if (d.objetLatence) {
        if (WaitForSingleObject(d.objetLatence, 0) != WAIT_OBJECT_0) {
            const ULONGLONG maintenant = GetTickCount64();
            if (!d.debutAttenteLatence) {
                d.debutAttenteLatence = maintenant;
            }
            if (maintenant - d.debutAttenteLatence < 200) {
                PerfEnregistreSkipD3D12();
                return submission;
            }
            d.debutAttenteLatence = 0;
        } else {
            d.debutAttenteLatence = 0;
        }
    }

    {
        ScopedD3D11ContextState saved(d.context, d.device->GetFeatureLevel());

        if (cibleW != d.largeurSwap || cibleH != d.hauteurSwap) {
            d.context->OMSetRenderTargets(0, nullptr, nullptr);
            RelacheCom(d.backBufferRtvSrgb);
            RelacheCom(d.backBufferRtv);
            const HRESULT hrResize = d.swapChain->ResizeBuffers(
                d.nbBuffers, cibleW, cibleH, DXGI_FORMAT_R8G8B8A8_UNORM, d.drapeauxSwapChain);
            if (FAILED(hrResize) || !CreeRtvBackBufferD3D11(d)) {
                LogErreurD3D11(s, "resize", hrResize);
                d.enEchec.store(true, std::memory_order_release);
                return submission;
            }
            d.largeurSwap = cibleW;
            d.hauteurSwap = cibleH;
        }

        if (!d.backBufferRtv) {
            d.enEchec.store(true, std::memory_order_release);
            return submission;
        }

        if (src != d.derniereSource || !d.sourceSrv) {
            D3D11_TEXTURE2D_DESC desc{};
            src->GetDesc(&desc);
            D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
            srvDesc.Format = FormatSrvD3D11(desc.Format);
            srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
            srvDesc.Texture2D.MipLevels = 1;
            ID3D11ShaderResourceView* newSrv = nullptr;
            const HRESULT hrSrv = d.device->CreateShaderResourceView(src, &srvDesc, &newSrv);
            if (FAILED(hrSrv) || !newSrv) {
                LogErreurD3D11(s, "srv", hrSrv);
                d.enEchec.store(true, std::memory_order_release);
                return submission;
            }
            src->AddRef();
            RelacheCom(d.derniereSource);
            RelacheCom(d.sourceSrv);
            d.derniereSource = src;
            d.sourceSrv = newSrv;
            d.sourceEstSrgb = EstFormatSrgbD3D11(srvDesc.Format);
            d.largeurSource = desc.Width;
            d.hauteurSource = desc.Height;
        }

        // Bind our back buffer first to unbind Unity's RenderTexture RTV before sampling it.
        ID3D11RenderTargetView* targetRtv = (d.sourceEstSrgb && d.backBufferRtvSrgb)
            ? d.backBufferRtvSrgb : d.backBufferRtv;
        d.context->OMSetRenderTargets(1, &targetRtv, nullptr);

        // Match RectangleImage letterboxing to keep hit testing aligned.
        const UINT srcW = d.largeurSource > 0 ? d.largeurSource : d.largeurSwap;
        const UINT srcH = d.hauteurSource > 0 ? d.hauteurSource : d.hauteurSwap;
        LONG imgH = static_cast<LONG>(d.hauteurSwap);
        LONG imgW = MulDiv(imgH, static_cast<int>(srcW), static_cast<int>(srcH));
        if (imgW > static_cast<LONG>(d.largeurSwap)) {
            imgW = static_cast<LONG>(d.largeurSwap);
            imgH = MulDiv(imgW, static_cast<int>(srcH), static_cast<int>(srcW));
        }
        if (imgW <= 0) imgW = 1;
        if (imgH <= 0) imgH = 1;
        const LONG gauche = (static_cast<LONG>(d.largeurSwap) - imgW) / 2;
        const LONG haut = (static_cast<LONG>(d.hauteurSwap) - imgH) / 2;
        if (gauche > 0 || haut > 0 || imgW != static_cast<LONG>(d.largeurSwap)
            || imgH != static_cast<LONG>(d.hauteurSwap)) {
            constexpr float noir[4]{0.0f, 0.0f, 0.0f, 1.0f};
            d.context->ClearRenderTargetView(targetRtv, noir);
        }

        const D3D11_VIEWPORT vp{
            static_cast<FLOAT>(gauche), static_cast<FLOAT>(haut),
            static_cast<FLOAT>(imgW), static_cast<FLOAT>(imgH), 0.0f, 1.0f};
        const D3D11_RECT scissor{gauche, haut, gauche + imgW, haut + imgH};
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

    submission.renderTicks = PerfHorloge() - renderStart;
    submission.drapeauxBase = d.autoriseTearing ? DXGI_PRESENT_ALLOW_TEARING : 0;
    submission.utiliseDoNotWait = d.autoriseDoNotWait;
    submission.swapChain = d.swapChain;
    submission.swapChain->AddRef();
    d.presentEnCours.store(true, std::memory_order_release);
    return submission;
}

void ExecutePresentD3D11Unlocked(int s, unsigned expectedGen, const D3D11PresentSubmission& sub) {
    auto& d = presentateursD3D11[s];
    const UINT drapeauxPresent = sub.drapeauxBase | (sub.utiliseDoNotWait ? DXGI_PRESENT_DO_NOT_WAIT : 0);
    bool disableDoNotWait = false;
    HRESULT hrPresent = E_FAIL;
    std::uint64_t presentTicks = 0;
    __try {
        const std::uint64_t tPres0 = PerfHorloge();
        hrPresent = sub.swapChain->Present(0, drapeauxPresent);
        if (hrPresent == DXGI_ERROR_INVALID_CALL && sub.utiliseDoNotWait) {
            disableDoNotWait = true;
            hrPresent = sub.swapChain->Present(0, sub.drapeauxBase);
        }
        presentTicks = PerfHorloge() - tPres0;
    } __finally {
        sub.swapChain->Release();
        if (d.generation.load(std::memory_order_acquire) == expectedGen) {
            if (disableDoNotWait) d.autoriseDoNotWait = false;
            if (hrPresent == DXGI_STATUS_OCCLUDED || hrPresent == DXGI_ERROR_WAS_STILL_DRAWING) {
                PerfEnregistreSkipD3D12();
            } else if (SUCCEEDED(hrPresent)) {
                d.imagesPresentees.fetch_add(1, std::memory_order_release);
                PerfEnregistreRenderThreadD3D12(sub.renderTicks, presentTicks);
            } else {
                LogErreurD3D11(s, "present", hrPresent);
                d.enEchec.store(true, std::memory_order_release);
            }
        }
        d.presentEnCours.store(false, std::memory_order_release);
    }
}

void PresenteImageD3D11(int s, unsigned expectedGen) {
    if (!EstSessionSecondaire(s)) return;
    const auto renderStart = PerfHorloge();
    if (!TryAcquireSRWLockExclusive(&verrousPresentateurD3D11[s])) {
        PerfEnregistreSkipD3D12();
        return;
    }
    D3D11PresentSubmission submission{};
    __try {
        submission = PresentImageD3D11Locked(s, expectedGen, renderStart);
    } __finally {
        ReleaseSRWLockExclusive(&verrousPresentateurD3D11[s]);
    }
    // DXGI Present may send messages to the HWND thread; never hold the presenter lock across it.
    if (submission.swapChain) {
        ExecutePresentD3D11Unlocked(s, expectedGen, submission);
    }
}

void __stdcall CallbackPresentationD3D11(int eventId) {
    const int s = eventId & 0xF;
    const unsigned gen = static_cast<unsigned>(eventId) >> 4;
    if (!EstSessionSecondaire(s) || gen == 0) return;
    __try {
        PresenteImageD3D11(s, gen);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (presentateursD3D11[s].generation.load(std::memory_order_acquire) == gen) {
            presentateursD3D11[s].enEchec.store(true, std::memory_order_release);
        }
    }
}

} // namespace

void RedimensionnePresentateurD3D11(int s, std::uint32_t width, std::uint32_t height) {
    if (!EstSessionSecondaire(s) || width == 0 || height == 0) return;
    presentateursD3D11[s].tailleCible.Store(width, height);
}

bool EstPresentateurD3D11Actif(int s) {
    if (!EstSessionSecondaire(s)) return false;
    return presentateursD3D11[s].actif.load(std::memory_order_acquire)
        && !presentateursD3D11[s].enEchec.load(std::memory_order_acquire);
}

D3D11PresentationStatus EtatPresentationD3D11(int s) {
    if (!EstSessionSecondaire(s)) return {};
    const auto& d = presentateursD3D11[s];
    const bool actif = d.actif.load(std::memory_order_acquire);
    const bool echec = d.enEchec.load(std::memory_order_acquire);
    return {actif && !echec, actif && echec, d.imagesPresentees.load(std::memory_order_acquire)};
}

void FermePresentateurD3D11(int s) {
    if (!EstSessionSecondaire(s)) return;
    HWND aDetruire = nullptr;
    AcquireSRWLockExclusive(&verrousPresentateurD3D11[s]);
    LibereRessourcesD3D11SousVerrou(presentateursD3D11[s], &aDetruire);
    ReleaseSRWLockExclusive(&verrousPresentateurD3D11[s]);
    if (aDetruire && IsWindow(aDetruire)) DestroyWindow(aDetruire);
}

bool DiffereDestructionFenetreD3D11(int s, HWND window) {
    if (!EstSessionSecondaire(s) || !window) return false;
    AcquireSRWLockExclusive(&verrousPresentateurD3D11[s]);
    auto& d = presentateursD3D11[s];
    const bool enAttente = d.releasePending.load(std::memory_order_acquire);
    if (enAttente) {
        d.fenetreDifferee = window;
    }
    ReleaseSRWLockExclusive(&verrousPresentateurD3D11[s]);
    return enAttente;
}

void ReleaseCompletedD3D11Presenters() {
    for (int s = PREMIERE_SESSION_SECONDAIRE; s < MAX_SESSIONS; ++s) {
        auto& pending = presentateursD3D11[s].releasePending;
        if (!pending.load(std::memory_order_acquire)) continue;
        if (!TryAcquireSRWLockExclusive(&verrousPresentateurD3D11[s])) continue;
        HWND aDetruire = nullptr;
        if (pending.load(std::memory_order_relaxed)) {
            LibereRessourcesD3D11SousVerrou(presentateursD3D11[s], &aDetruire);
        }
        ReleaseSRWLockExclusive(&verrousPresentateurD3D11[s]);
        if (aDetruire && IsWindow(aDetruire)) DestroyWindow(aDetruire);
    }
}

bool InitialisePresentateurD3D11(int s, HWND fenetre, void* textureUnity, int largeurSrc, int hauteurSrc,
                                 const char** raisonEchec) {
    auto echec = [&](const char* raison) {
        if (raisonEchec) *raisonEchec = raison;
        return false;
    };
    if (!EstSessionSecondaire(s) || !fenetre || !textureUnity || vueApi.typeAppareilGraphique(nullptr) != DIRECT3D11) {
        return echec("d3d11_device_incompatible");
    }
    if (!ResoutIcallsD3D11()) {
        return echec("d3d11_icall_missing");
    }
    ID3D11Texture2D* ressource = PointeurTextureNatifD3D11(textureUnity);
    if (!ressource) {
        return echec("d3d11_resource_missing");
    }

    ID3D11Device* dev = nullptr;
    ressource->GetDevice(&dev);
    if (!dev) {
        ressource->Release();
        return echec("d3d11_device_missing");
    }
    ID3D11DeviceContext* ctx = nullptr;
    dev->GetImmediateContext(&ctx);
    if (!ctx) {
        dev->Release();
        ressource->Release();
        return echec("d3d11_context_missing");
    }

    IDXGIDevice* dxgiDevice = nullptr;
    IDXGIAdapter* adapter = nullptr;
    IDXGIFactory2* factory2 = nullptr;
    if (FAILED(dev->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDevice))) || !dxgiDevice
        || FAILED(dxgiDevice->GetAdapter(&adapter)) || !adapter
        || FAILED(adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory2))) || !factory2) {
        RelacheCom(factory2);
        RelacheCom(adapter);
        RelacheCom(dxgiDevice);
        ctx->Release();
        dev->Release();
        ressource->Release();
        return echec("d3d11_dxgi_factory_missing");
    }
    RelacheCom(adapter);
    RelacheCom(dxgiDevice);

    AcquireSRWLockExclusive(&verrousPresentateurD3D11[s]);
    auto& d = presentateursD3D11[s];
    HWND aDetruire = nullptr;
    if (!LibereRessourcesD3D11SousVerrou(d, &aDetruire)) {
        ReleaseSRWLockExclusive(&verrousPresentateurD3D11[s]);
        RelacheCom(factory2);
        ctx->Release();
        dev->Release();
        ressource->Release();
        return echec("d3d11_closing");
    }
    d.device = dev;
    d.context = ctx;

    RECT client{};
    GetClientRect(fenetre, &client);
    const UINT largeurSwap = client.right > 0 ? static_cast<UINT>(client.right) : static_cast<UINT>(largeurSrc);
    const UINT hauteurSwap = client.bottom > 0 ? static_cast<UINT>(client.bottom) : static_cast<UINT>(hauteurSrc);
    d.largeurSwap = largeurSwap;
    d.hauteurSwap = hauteurSwap;
    d.tailleCible.Store(largeurSwap, hauteurSwap);
    d.largeurSource = static_cast<UINT>(largeurSrc);
    d.hauteurSource = static_cast<UINT>(hauteurSrc);

    bool ok = false;
    do {
        IDXGIFactory5* factory5 = nullptr;
        if (SUCCEEDED(factory2->QueryInterface(__uuidof(IDXGIFactory5), reinterpret_cast<void**>(&factory5))) && factory5) {
            BOOL tearing = FALSE;
            if (SUCCEEDED(factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &tearing, sizeof(tearing)))) {
                d.autoriseTearing = tearing != FALSE;
            }
            factory5->Release();
        }
        const UINT drapeauxBase = d.autoriseTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0;
        d.nbBuffers = NB_BUFFERS_D3D11_FLIP;
        d.drapeauxSwapChain = drapeauxBase | DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;

        DXGI_SWAP_CHAIN_DESC1 descSwap{};
        descSwap.Width = largeurSwap;
        descSwap.Height = hauteurSwap;
        descSwap.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        descSwap.SampleDesc = {1, 0};
        descSwap.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        descSwap.BufferCount = d.nbBuffers;
        descSwap.Scaling = DXGI_SCALING_STRETCH;
        descSwap.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
        descSwap.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        descSwap.Flags = d.drapeauxSwapChain;
        HRESULT hrSwap = factory2->CreateSwapChainForHwnd(d.device, fenetre, &descSwap, nullptr, nullptr, &d.swapChain);
        if (FAILED(hrSwap) || !d.swapChain) {
            d.drapeauxSwapChain = drapeauxBase;
            descSwap.Flags = d.drapeauxSwapChain;
            hrSwap = factory2->CreateSwapChainForHwnd(d.device, fenetre, &descSwap, nullptr, nullptr, &d.swapChain);
        }
        if ((FAILED(hrSwap) || !d.swapChain) && d.autoriseTearing) {
            d.autoriseTearing = false;
            d.drapeauxSwapChain = 0;
            descSwap.Flags = 0;
            hrSwap = factory2->CreateSwapChainForHwnd(d.device, fenetre, &descSwap, nullptr, nullptr, &d.swapChain);
        }
        if (FAILED(hrSwap) || !d.swapChain) {
            // Fallback for drivers that reject flip-model swap chains.
            d.autoriseTearing = false;
            d.drapeauxSwapChain = 0;
            d.nbBuffers = NB_BUFFERS_D3D11_LEGACY;
            descSwap.BufferCount = d.nbBuffers;
            descSwap.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
            descSwap.Flags = 0;
            hrSwap = factory2->CreateSwapChainForHwnd(d.device, fenetre, &descSwap, nullptr, nullptr, &d.swapChain);
        }
        if (FAILED(hrSwap) || !d.swapChain) break;

        factory2->MakeWindowAssociation(fenetre, DXGI_MWA_NO_ALT_ENTER);
        if ((d.drapeauxSwapChain & DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT) != 0) {
            IDXGISwapChain2* swap2 = nullptr;
            if (SUCCEEDED(d.swapChain->QueryInterface(__uuidof(IDXGISwapChain2), reinterpret_cast<void**>(&swap2))) && swap2) {
                swap2->SetMaximumFrameLatency(2);
                d.objetLatence = swap2->GetFrameLatencyWaitableObject();
                swap2->Release();
            }
        }
        d.autoriseDoNotWait = true;

        if (!CreeRtvBackBufferD3D11(d)) break;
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

        if (ID3D11Texture2D* prev = d.ressourceSource.exchange(ressource, std::memory_order_acq_rel)) {
            prev->Release();
        }
        ressource = nullptr;
        d.enEchec.store(false, std::memory_order_release);
        d.actif.store(true, std::memory_order_release);
        ok = true;
    } while (false);

    const bool tearingActif = ok && d.autoriseTearing;
    if (!ok) {
        LibereRessourcesD3D11SousVerrou(d);
    }
    ReleaseSRWLockExclusive(&verrousPresentateurD3D11[s]);
    if (aDetruire && IsWindow(aDetruire)) DestroyWindow(aDetruire);
    if (ressource) ressource->Release();
    RelacheCom(factory2);

    if (ok) {
        char msg[96]{};
        _snprintf_s(msg, sizeof(msg), _TRUNCATE, "view=presenter_ready session=%c backend=d3d11 tearing=%d",
                    LettreSession(s), tearingActif ? 1 : 0);
        Log(msg);
    } else if (raisonEchec) {
        *raisonEchec = "d3d11_pipeline_rejected";
    }
    return ok;
}

bool ProgrammePresentationD3D11(int s, void* textureUnity) {
    if (!EstPresentateurD3D11Actif(s) || !vueApi.evenementPluginGlIcall) return false;
    auto* texture = PointeurTextureNatifD3D11(textureUnity);
    if (!texture) return false;
    unsigned gen = 0;
    if (!AssigneRessourceSourceD3D11(s, texture, gen)) return false;
    const int eventId = static_cast<int>((gen << 4) | static_cast<unsigned>(s));
    vueApi.evenementPluginGlIcall(reinterpret_cast<void*>(&CallbackPresentationD3D11), eventId);
    return true;
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
