#include "presentation/view_state.h"
#include "presentation/renderers/d3d11_presenter.h"
#include "runtime/perf_telemetry.h"
#include "test_check.h"
#include <d3d11.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <cstring>
#include <string>
#include <vector>

namespace {

std::vector<std::string> logs;
void* currentNativePtr = nullptr;
bool deferPluginEvents = false;
void* deferredCallback = nullptr;
int deferredEventId = 0;

void* FakeGetNativeTexturePtr(void* nativeObj) {
    return nativeObj ? currentNativePtr : nullptr;
}

void FakeIssuePluginEvent(void* callback, int eventId) {
    if (deferPluginEvents) {
        deferredCallback = callback;
        deferredEventId = eventId;
        return;
    }
    reinterpret_cast<void(__stdcall*)(int)>(callback)(eventId);
}

void* FakeResolveIcall(const char* name) {
    if (std::strcmp(name, "UnityEngine.Texture::GetNativeTexturePtr_Injected") == 0) {
        return reinterpret_cast<void*>(&FakeGetNativeTexturePtr);
    }
    if (std::strcmp(name, "UnityEngine.GL::GLIssuePluginEvent") == 0) {
        return reinterpret_cast<void*>(&FakeIssuePluginEvent);
    }
    return nullptr;
}

HWND CreateHiddenWindow(int width, int height) {
    WNDCLASSW wc{};
    wc.lpfnWndProc = DefWindowProcW;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"SharedEngineD3D11WarpTestWindow";
    RegisterClassW(&wc);
    RECT rect{0, 0, width, height};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    return CreateWindowExW(0, wc.lpszClassName, L"D3D11 WARP Test", WS_OVERLAPPEDWINDOW,
                           0, 0, rect.right - rect.left, rect.bottom - rect.top,
                           nullptr, nullptr, wc.hInstance, nullptr);
}

} // namespace

namespace shared_engine {
void Log(const char* line) { logs.emplace_back(line ? line : ""); }
void* PointeurNatifUnity(void* obj) { return obj; }
void PerfEnregistreSkipD3D12(bool) {}
void PerfEnregistreRenderThreadD3D12(std::uint64_t, std::uint64_t) {}
} // namespace shared_engine

static void CheckPresentation(D3D_FEATURE_LEVEL featureLevel) {
    using Microsoft::WRL::ComPtr;
    using namespace shared_engine;

    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    const HRESULT created = D3D11CreateDevice(
        nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
        &featureLevel, 1, D3D11_SDK_VERSION,
        &device, nullptr, &context);
    if (featureLevel == D3D_FEATURE_LEVEL_11_1 && created == DXGI_ERROR_UNSUPPORTED) {
        std::cout << "WARP feature level 11.1 unavailable\n";
        return;
    }
    CHECK(SUCCEEDED(created));

    // Create a 64x64 RenderTexture matching Unity's bottom-up sRGB layout:
    // top of memory (y < 32) = red (bottom of screen), bottom of memory (y >= 32) = green (top of screen).
    std::vector<std::uint32_t> pixels(64 * 64);
    for (int y = 0; y < 64; ++y) {
        const std::uint32_t color = (y < 32) ? 0xFF0000FFu : 0xFF00FF00u; // ABGR: red / green
        for (int x = 0; x < 64; ++x) pixels[static_cast<size_t>(y) * 64 + x] = color;
    }
    D3D11_TEXTURE2D_DESC texDesc{};
    texDesc.Width = 64;
    texDesc.Height = 64;
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    texDesc.SampleDesc = {1, 0};
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA initData{pixels.data(), 64 * 4, 0};
    ComPtr<ID3D11Texture2D> sourceTex;
    CHECK(SUCCEEDED(device->CreateTexture2D(&texDesc, &initData, &sourceTex)));
    ComPtr<ID3D11RenderTargetView> sourceRtv;
    CHECK(SUCCEEDED(device->CreateRenderTargetView(sourceTex.Get(), nullptr, &sourceRtv)));
    ComPtr<ID3D11ShaderResourceView> sourceSrv;
    CHECK(SUCCEEDED(device->CreateShaderResourceView(sourceTex.Get(), nullptr, &sourceSrv)));

    HWND hwnd = CreateHiddenWindow(64, 64);
    CHECK(hwnd != nullptr);

    vueApi.typeAppareilGraphique = [](const void*) { return DIRECT3D11; };
    vueApi.resolveIcall = &FakeResolveIcall;
    vueApi.pointeurTextureNatifIcall = nullptr;
    vueApi.evenementPluginGlIcall = nullptr;

    int fakeUnityTexture = 1;
    const char* failure = nullptr;

    // 1. Test initialization when Unity returns ID3D11ShaderResourceView* (standard Unity D3D11 path).
    currentNativePtr = sourceSrv.Get();
    CHECK(InitialisePresentateurD3D11(1, hwnd, &fakeUnityTexture, 64, 64, &failure));
    CHECK(EstPresentateurD3D11Actif(1));
    CHECK(!logs.empty() && logs.back().find("view=presenter_ready session=B backend=d3d11") == 0);

    // Render targets and pixel shader UAVs share the same output slots.
    D3D11_TEXTURE2D_DESC outputDesc = texDesc;
    outputDesc.Format = DXGI_FORMAT_R32_UINT;
    outputDesc.BindFlags = D3D11_BIND_UNORDERED_ACCESS;
    ComPtr<ID3D11Texture2D> output;
    CHECK(SUCCEEDED(device->CreateTexture2D(&outputDesc, nullptr, &output)));
    ComPtr<ID3D11UnorderedAccessView> outputView;
    CHECK(SUCCEEDED(device->CreateUnorderedAccessView(output.Get(), nullptr, &outputView)));
    ID3D11UnorderedAccessView* unityUav = outputView.Get();
    auto checkUav = [&](UINT slot) {
        ComPtr<ID3D11UnorderedAccessView> restored;
        context->OMGetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, slot, 1, &restored);
        CHECK(restored.Get() == unityUav);
    };
    ID3D11RenderTargetView* unityRtv = sourceRtv.Get();
    const UINT slot = featureLevel == D3D_FEATURE_LEVEL_11_1 ? D3D11_1_UAV_SLOT_COUNT - 1 : 1;
    ID3D11UnorderedAccessView* bindings[D3D11_1_UAV_SLOT_COUNT]{};
    bindings[slot - 1] = unityUav;
    context->OMSetRenderTargetsAndUnorderedAccessViews(1, &unityRtv, nullptr, 1, slot, bindings, nullptr);
    checkUav(slot);
    D3D11_VIEWPORT unityVp{3.0f, 5.0f, 32.0f, 24.0f, 0.0f, 1.0f};
    context->RSSetViewports(1, &unityVp);
    context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_LINELIST);

    CHECK(ProgrammePresentationD3D11(1, &fakeUnityTexture));
    const auto status1 = EtatPresentationD3D11(1);
    CHECK(status1.active && !status1.failed && status1.imagesPresented == 1);

    // Verify Unity's D3D11 immediate-context state was preserved cleanly.
    ComPtr<ID3D11RenderTargetView> restoredRtv;
    context->OMGetRenderTargets(1, &restoredRtv, nullptr);
    CHECK(restoredRtv.Get() == sourceRtv.Get());
    checkUav(slot);
    UINT vpCount = 1;
    D3D11_VIEWPORT restoredVp{};
    context->RSGetViewports(&vpCount, &restoredVp);
    CHECK(vpCount == 1 && restoredVp.TopLeftX == 3.0f && restoredVp.TopLeftY == 5.0f
          && restoredVp.Width == 32.0f && restoredVp.Height == 24.0f);
    D3D11_PRIMITIVE_TOPOLOGY restoredTopo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
    context->IAGetPrimitiveTopology(&restoredTopo);
    CHECK(restoredTopo == D3D11_PRIMITIVE_TOPOLOGY_LINELIST);

    // 2. Test resize (letterboxing) + switching to raw ID3D11Texture2D* pointer with TYPELESS format.
    D3D11_TEXTURE2D_DESC typelessDesc = texDesc;
    typelessDesc.Format = DXGI_FORMAT_R8G8B8A8_TYPELESS;
    ComPtr<ID3D11Texture2D> typelessTex;
    CHECK(SUCCEEDED(device->CreateTexture2D(&typelessDesc, &initData, &typelessTex)));
    currentNativePtr = typelessTex.Get();
    // Resize also clears the output merger. Exercise a UAV-only pass at slot zero.
    context->OMSetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, 0, 1, &unityUav, nullptr);
    checkUav(0);
    RedimensionnePresentateurD3D11(1, 128, 64);
    CHECK(ProgrammePresentationD3D11(1, &fakeUnityTexture));
    const auto status2 = EtatPresentationD3D11(1);
    CHECK(status2.active && !status2.failed && status2.imagesPresented == 2);
    checkUav(0);

    // 2a. Verify source texture replacement advances generation so stale in-flight events are rejected.
    deferPluginEvents = true;
    deferredCallback = nullptr;
    deferredEventId = 0;
    CHECK(ProgrammePresentationD3D11(1, &fakeUnityTexture));
    CHECK(deferredCallback != nullptr && deferredEventId != 0);
    void* const oldSourceCallback = deferredCallback;
    const int oldSourceEventId = deferredEventId;

    deferredCallback = nullptr;
    deferredEventId = 0;
    currentNativePtr = sourceSrv.Get();
    CHECK(ProgrammePresentationD3D11(1, &fakeUnityTexture));
    CHECK(deferredCallback != nullptr && deferredEventId != 0 && deferredEventId != oldSourceEventId);
    void* const newSourceCallback = deferredCallback;
    const int newSourceEventId = deferredEventId;
    deferPluginEvents = false;

    reinterpret_cast<void(__stdcall*)(int)>(oldSourceCallback)(oldSourceEventId);
    CHECK(EtatPresentationD3D11(1).imagesPresented == 2);
    // Allow WARP's flip-model waitable latency object to signal before presenting the new source.
    for (int attempt = 0; attempt < 20 && EtatPresentationD3D11(1).imagesPresented == 2; ++attempt) {
        if (attempt > 0) Sleep(10);
        reinterpret_cast<void(__stdcall*)(int)>(newSourceCallback)(newSourceEventId);
    }
    CHECK(EtatPresentationD3D11(1).imagesPresented == 3);

    // 2b. Verify stale generation events queued before close/recreate are rejected cleanly.
    deferPluginEvents = true;
    deferredCallback = nullptr;
    deferredEventId = 0;
    CHECK(ProgrammePresentationD3D11(1, &fakeUnityTexture));
    CHECK(deferredCallback != nullptr && deferredEventId != 0);
    void* const staleCallback = deferredCallback;
    const int staleEventId = deferredEventId;
    deferPluginEvents = false;

    FermePresentateurD3D11(1);
    CHECK(!EstPresentateurD3D11Actif(1));
    CHECK(EtatPresentationD3D11(1).imagesPresented == 0);

    currentNativePtr = sourceSrv.Get();
    CHECK(InitialisePresentateurD3D11(1, hwnd, &fakeUnityTexture, 64, 64, &failure));
    reinterpret_cast<void(__stdcall*)(int)>(staleCallback)(staleEventId);
    CHECK(EtatPresentationD3D11(1).imagesPresented == 0);
    CHECK(ProgrammePresentationD3D11(1, &fakeUnityTexture));
    CHECK(EtatPresentationD3D11(1).imagesPresented == 1);

    FermePresentateurD3D11(1);
    CHECK(!EstPresentateurD3D11Actif(1));
    CHECK(EtatPresentationD3D11(1).imagesPresented == 0);

    // 3. Reject incompatible graphics device type cleanly.
    vueApi.typeAppareilGraphique = [](const void*) { return 18; }; // D3D12
    failure = nullptr;
    CHECK(!InitialisePresentateurD3D11(1, hwnd, &fakeUnityTexture, 64, 64, &failure));
    CHECK(failure && std::strcmp(failure, "d3d11_device_incompatible") == 0);

    DestroyWindow(hwnd);
    currentNativePtr = nullptr;
    std::cout << "Verified UAV slots 0 and " << slot << '\n';
}

int main() {
    CheckPresentation(D3D_FEATURE_LEVEL_11_0);
    CheckPresentation(D3D_FEATURE_LEVEL_11_1);
    return 0;
}
