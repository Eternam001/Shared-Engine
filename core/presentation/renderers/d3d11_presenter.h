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

bool InitialisePresentateurD3D11(int s, HWND window, void* textureUnity, int width, int height,
                                 const char** failure = nullptr);
void RedimensionnePresentateurD3D11(int s, std::uint32_t width, std::uint32_t height);
bool EstPresentateurD3D11Actif(int s);
D3D11PresentationStatus EtatPresentationD3D11(int s);
bool ProgrammePresentationD3D11(int s, void* textureUnity);
void FermePresentateurD3D11(int s);
bool DiffereDestructionFenetreD3D11(int s, HWND window);
void ReleaseCompletedD3D11Presenters();

} // namespace shared_engine
