#pragma once

#include <windows.h>
#include <cstdint>

namespace shared_engine {

constexpr int DIRECT3D11 = 0x02; // UnityEngine.Rendering.GraphicsDeviceType.Direct3D11

struct D3D11PresentationStatus {
    bool active = false;
    bool failed = false;
    std::uint64_t imagesPresented = 0;
};

bool InitializeD3D11Presenter(int s, HWND window, void* textureUnity, int width, int height,
                                 const char** failure = nullptr);
void ResizeD3D11Presenter(int s, std::uint32_t width, std::uint32_t height);
bool IsD3D11PresenterActive(int s);
D3D11PresentationStatus GetD3D11PresentationStatus(int s);
bool ScheduleD3D11Presentation(int s, void* textureUnity);
void CloseD3D11Presenter(int s);
bool DeferD3D11WindowDestruction(int s, HWND window);
void ReleaseCompletedD3D11Presenters();

} // namespace shared_engine
