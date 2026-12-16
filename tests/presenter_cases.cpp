#include "test_check.h"

namespace shared_engine {

void ExpectSwapTarget(int slot, unsigned width, unsigned height) {
    const auto target = d3d12Presenters[slot].targetExtent.Load();
    CHECK(target.width == width && target.height == height);
}

void SetPresenterStatus(bool failed, std::uint64_t frames) {
    auto& presenter = d3d12Presenters[1];
    presenter.isActiveFlag = true;
    presenter.failedFlag = failed;
    presenter.presentedImageCount = frames;
}

void CheckPresenter() {
    CHECK(FormatSrvD3D12(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) == DXGI_FORMAT_R8G8B8A8_UNORM);
    CHECK(FormatSrvD3D12(DXGI_FORMAT_B8G8R8A8_TYPELESS) == DXGI_FORMAT_B8G8R8A8_UNORM);
    CHECK(FormatSrvD3D12(DXGI_FORMAT_R16G16B16A16_TYPELESS) == DXGI_FORMAT_R16G16B16A16_FLOAT);
    CHECK(FormatSrvD3D12(DXGI_FORMAT_R10G10B10A2_UNORM) == DXGI_FORMAT_R10G10B10A2_UNORM);

    auto& d = d3d12Presenters[1];
    d.eventPresent = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    CHECK(d.eventPresent);
    d.isActiveFlag = true;
    d.presentedImageCount = 31;
    d.presentEnCours = true;
    CloseD3D12Presenter(1);
    ReleaseCompletedPresenters();
    const auto pending = GetD3D12PresentationStatus(1);
    CHECK(!pending.active && pending.imagesPresented == 31);
    CHECK(d.releasePending && d.eventPresent && SetEvent(d.eventPresent));
    // WM_CLOSE / LibereVue must not destroy an HWND while a swap chain release is still pending.
    HWND deferred = CreateWindowExW(WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP,
                                    -28000, -28000, 32, 32, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    CHECK(deferred && DeferD3D12WindowDestruction(1, deferred));
    CHECK(IsWindow(deferred));
    d.presentEnCours = false;
    ReleaseCompletedPresenters();
    CHECK(!d.releasePending && !d.eventPresent);
    CHECK(!IsWindow(deferred));
    CHECK(GetD3D12PresentationStatus(1).imagesPresented == 0);
}

} // namespace shared_engine
