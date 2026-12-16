#pragma once

#include <windows.h>
#include <cstdint>

namespace shared_engine {

constexpr int DIRECT3D12 = 0x12; // UnityEngine.Rendering.GraphicsDeviceType.Direct3D12

struct D3D12PresentationStatus {
    bool active = false;
    bool failed = false;
    std::uint64_t imagesPresented = 0;
};

bool InitializeD3D12Presenter(int s, HWND window, void* textureUnity, int width, int height,
                                 const char** failure = nullptr);
void ResizeD3D12Presenter(int s, std::uint32_t width, std::uint32_t height);
bool IsD3D12PresenterActive(int s);
D3D12PresentationStatus GetD3D12PresentationStatus(int s);
bool ScheduleD3D12Presentation(int s, void* textureUnity);
void InvalidateD3D12Source(int s);
bool CanRetireD3D12Source(int s);
bool D3D12DeviceLost();
bool DeferD3D12Targets(int s, void* current, void* replaced);
void CloseD3D12Presenter(int s);
bool DeferD3D12WindowDestruction(int s, HWND window);
void ReleaseCompletedPresenters();

} // namespace shared_engine
