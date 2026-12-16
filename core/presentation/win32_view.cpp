#include "view_state.h"
#include "win32_view.h"
#include "window_placement.h"
#include "window_reveal.h"
#include "presentation_extent.h"
#include "render_target.h"
#include "view_target.h"
#include "renderers/d3d11_presenter.h"
#include "renderers/d3d12_presenter.h"
#include "renderers/d3d12_diagnostics.h"
#include "renderers/gdi_presenter.h"
#include "sessions/session_state.h"
#include "sessions/ui_state.h"
#include "world/map_state.h"
#include "world/world_state.h"
#include "world/skin_deferral.h"
#include <algorithm>
#include <cstdio>
#include <cwchar>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

namespace {

int TypeAppareilGraphiqueActuel() {
    return vueApi.typeAppareilGraphique ? vueApi.typeAppareilGraphique(nullptr) : 0;
}

bool EstBackendGpuNatif(int type) {
    return type == DIRECT3D12 || type == DIRECT3D11;
}

const char* NomBackendGpu(int type) {
    if (type == DIRECT3D12) return "d3d12";
    if (type == DIRECT3D11) return "d3d11";
    return "other";
}

bool InitialisePresentateurGpu(int s, HWND window, void* textureUnity, int width, int height,
                               const char** failure = nullptr) {
    const int type = TypeAppareilGraphiqueActuel();
    if (type == DIRECT3D12) {
        return InitialisePresentateurD3D12(s, window, textureUnity, width, height, failure);
    }
    if (type == DIRECT3D11) {
        return InitialisePresentateurD3D11(s, window, textureUnity, width, height, failure);
    }
    if (failure) *failure = "gpu_backend_unsupported";
    return false;
}

void RedimensionnePresentateurGpu(int s, std::uint32_t width, std::uint32_t height) {
    RedimensionnePresentateurD3D12(s, width, height);
    RedimensionnePresentateurD3D11(s, width, height);
}

bool EstPresentateurGpuActif(int s) {
    return EstPresentateurD3D12Actif(s) || EstPresentateurD3D11Actif(s);
}

D3D12PresentationStatus EtatPresentationGpu(int s) {
    const auto d12 = EtatPresentationD3D12(s);
    if (d12.active || d12.failed) return d12;
    const auto d11 = EtatPresentationD3D11(s);
    return {d11.active, d11.failed, d11.imagesPresented};
}

bool ProgrammePresentationGpu(int s, void* textureUnity) {
    return ProgrammePresentationD3D12(s, textureUnity) || ProgrammePresentationD3D11(s, textureUnity);
}

void FermePresentateurGpu(int s) {
    FermePresentateurD3D12(s);
    FermePresentateurD3D11(s);
}

constexpr unsigned VIEWPORT_FAST_RETRY_LIMIT = 15u;
constexpr unsigned VIEWPORT_SLOW_RETRY_INTERVAL = 15u;

bool ShouldAttemptViewportRetry(unsigned retries) noexcept {
    if (retries < VIEWPORT_FAST_RETRY_LIMIT) return true;
    return ((retries - VIEWPORT_FAST_RETRY_LIMIT) % VIEWPORT_SLOW_RETRY_INTERVAL)
        == (VIEWPORT_SLOW_RETRY_INTERVAL - 1u);
}

unsigned AdvanceViewportRetry(unsigned retries) noexcept {
    constexpr unsigned wrapThreshold = VIEWPORT_FAST_RETRY_LIMIT + VIEWPORT_SLOW_RETRY_INTERVAL * 1024u;
    return (retries >= wrapThreshold) ? (VIEWPORT_FAST_RETRY_LIMIT + 1u) : (retries + 1u);
}

void FermeFenetreVue(int s, HWND window) {
    if (!window) return;
    // Release the swap chain before destroying its HWND; DXGI/UMD drivers can
    // fault if Present or Release runs against a destroyed window handle.
    FermePresentateurGpu(s);
    if (DiffereDestructionFenetreD3D12(s, window) || DiffereDestructionFenetreD3D11(s, window)) {
        ShowWindow(window, SW_HIDE);
        auto& v = vues[s];
        if (v.window == window) {
            AnnuleAppuisCarte(s);
            AnnuleClavier(s);
            v.window = nullptr;
        }
        return;
    }
    DestroyWindow(window);
}

} // namespace

LRESULT CALLBACK VueWndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        if (cs) {
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }
    const int s = static_cast<int>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!EstSessionSecondaire(s)) {
        return DefWindowProcW(window, message, wParam, lParam);
    }
    auto& v = vues[s];
    switch (message) {
    case WM_MOUSEMOVE:
    case WM_MOUSEWHEEL: case WM_MOUSEHWHEEL:
    case WM_LBUTTONDOWN: case WM_LBUTTONUP: case WM_LBUTTONDBLCLK:
    case WM_RBUTTONDOWN: case WM_RBUTTONUP: case WM_RBUTTONDBLCLK:
    case WM_MBUTTONDOWN: case WM_MBUTTONUP: case WM_MBUTTONDBLCLK:
        EnregistrePointeur(s, window, message, wParam, lParam);
        return 0;
    case WM_KEYDOWN: case WM_KEYUP:
        EnregistreClavierUi(s, window, message, wParam, lParam);
        EnregistreClavier(s, window, message, wParam, lParam);
        return 0;
    case WM_CHAR:
        EnregistreClavierUi(s, window, message, wParam, lParam);
        return 0;
    case WM_SYSKEYDOWN: case WM_SYSKEYUP:
        EnregistreClavierUi(s, window, message, wParam, lParam);
        EnregistreClavier(s, window, message, wParam, lParam);
        // Alt alone would enter DefWindowProcW's modal SC_KEYMENU loop and stall the view.
        if (wParam == VK_F4) break;
        return 0;
    case WM_SYSCOMMAND:
        if ((wParam & 0xFFF0) == SC_KEYMENU) return 0;
        break;
    case WM_SETFOCUS:
        if (window == v.window) {
            // All views share the Unity thread. A focus switch on that thread preserves mouse capture.
            if (const HWND capture = GetCapture(); capture && capture != window) {
                ReleaseCapture();
            }
            v.dernierPointClientConnu = false;
            v.surveilleSortie = false;
            InvalideOcclusionFenetres();
        }
        break;
    case WM_ACTIVATE:
        if (window == v.window) {
            if (LOWORD(wParam) == WA_INACTIVE) {
                if (GetCapture() == window) {
                    ReleaseCapture();
                }
                v.boutonsWin32 = 0;
                v.dernierPointClientConnu = false;
                v.surveilleSortie = false;
                AnnuleAppuisCarte(s);
                AnnuleClavier(s);
            } else {
                if (const HWND capture = GetCapture(); capture && capture != window) {
                    ReleaseCapture();
                }
                v.dernierPointClientConnu = false;
                v.surveilleSortie = false;
            }
            InvalideOcclusionFenetres();
        }
        break;
    case WM_KILLFOCUS:
        if (window == v.window) {
            if (GetCapture() == window) {
                ReleaseCapture();
            }
            v.nombreEntrees = 0;
            v.nombreEntreesClavierUi = 0;
            v.champTexteActif = false;
            v.boutonsWin32 = 0;
            v.dernierPointClientConnu = false;
            v.surveilleSortie = false;
            AnnuleAppuisCarte(s);
            AnnuleClavier(s);
            if (v.boutonsUnity) MemoriseEntree(s, {Entree::Annule, v.dernierePositionWin32, -1, 0, 0, 0});
            if (v.positionUnityConnue) MemoriseEntree(s, {Entree::Quitte, v.dernierePositionWin32, -1, 0, 0, 0});
        }
        break;
    case WM_CAPTURECHANGED:
        if (window == v.window && v.boutonsWin32) {
            v.boutonsWin32 = 0;
            AnnuleAppuisCarte(s);
            MemoriseEntree(s, {Entree::Annule, v.dernierePositionWin32, -1, 0, 0, 0});
        }
        break;
    case WM_MOUSELEAVE:
        if (window == v.window && v.surveilleSortie) {
            v.surveilleSortie = false;
            if (!v.boutonsWin32) {
                MemoriseEntree(s, {Entree::Quitte, v.dernierePositionWin32, -1, 0, 0, 0});
            }
        }
        return 0;
    case WM_SETICON:
        // The game destroys the previous shared HICON on update, invalidating other windows' icons.
        // Keep the native icon installed by ReprendIconesFenetre.
        return DefWindowProcW(window, WM_GETICON, wParam, 0);
    case WM_CLOSE:
        FermeFenetreVue(s, window);
        return 0;
    case WM_NCDESTROY:
        if (v.window == window) {
            AnnuleAppuisCarte(s);
            AnnuleClavier(s);
            v.window = nullptr;
        }
        break;
    case WM_SETCURSOR:
        if (window == v.window && LOWORD(lParam) == HTCLIENT) {
            HCURSOR curseur = CurseurCourantUnity();
            HCURSOR effectif = curseur ? curseur : LoadCursorW(nullptr, IDC_ARROW);
            SetCursor(effectif);
            v.dernierCurseur = effectif;
            return TRUE;
        }
        break;
    case WM_DPICHANGED:
        InvalideOcclusionFenetres();
        if (window == v.window && lParam && AdjustWindowForDisplay(window, reinterpret_cast<const RECT*>(lParam))) {
            if (v.fenetrePrincipale) ReprendIconesFenetre(v.fenetrePrincipale, window);
            return 0;
        }
        break;
    case WM_DISPLAYCHANGE:
        InvalideOcclusionFenetres();
        if (window == v.window) AdjustWindowForDisplay(window, nullptr);
        break;
    case WM_SIZE:
        InvalideOcclusionFenetres();
        if (window == v.window && wParam != SIZE_MINIMIZED) {
            const std::uint32_t largeur = LOWORD(lParam);
            const std::uint32_t hauteur = HIWORD(lParam);
            RedimensionnePresentateurGpu(s, largeur, hauteur);
            if (largeur > 0 && hauteur > 0) {
                v.cibleLargeurClient = largeur;
                v.cibleHauteurClient = hauteur;
                v.dernierResizeClientMs = GetTickCount64();
                v.prochainResizeEssaiMs = 0;
                v.textureResizeRetries = 0;
                v.viewportRetries = 0;
                v.viewportLayoutRetries = 0;
            }
        }
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        if (EstPresentateurGpuActif(s)) {
            ValidateRect(window, nullptr);
            return 0;
        }
        PAINTSTRUCT paint{};
        const HDC dc = BeginPaint(window, &paint);
        RECT bounds{};
        GetClientRect(window, &bounds);
        PeintImageVue(s, dc, bounds, true);
        EndPaint(window, &paint);
        return 0;
    }
    default:
        break;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}


void* PanneauSecondaireCourant(int s) {
    if (!EstSessionSecondaire(s)) return nullptr;
    const auto& v = vues[s];
    if (!v.panneauHandle || !v.panneauPrincipalHandle) {
        return nullptr;
    }
    void* reglages = vueApi.target(v.panneauHandle);
    void* reglagesPrincipaux = vueApi.target(v.panneauPrincipalHandle);
    void* ciblePanneau = vueApi.target(v.textureHandle);
    if (!InstanceVivante(reglages, vueApi.panelClass) || !InstanceVivante(reglagesPrincipaux, vueApi.panelClass)
        || vueApi.panelTexture(reglages, nullptr) != ciblePanneau) {
        return nullptr;
    }
    void* panneau = pointeurApi.panneau(reglages, nullptr);
    return panneau != pointeurApi.panneau(reglagesPrincipaux, nullptr) ? panneau : nullptr;
}


int SessionDuPanneau(void* panneau) {
    if (!panneau) return SESSION_INDETERMINEE;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (vues[s].window && panneau == PanneauSecondaireCourant(s)) return s;
    }
    return 0;
}


void LibereVue(int s, bool distribueAnnulation) {
    if (!EstSessionSecondaire(s)) return;
    LibereSkinsDifferes(s);
    gpu_trace::Mark(gpu_trace::viewMask, s, false);
    auto& v = vues[s];
    if (v.window) {
        FermeFenetreVue(s, v.window);
    } else {
        FermePresentateurGpu(s);
    }
    if (v.donneesPointeurHandle) {
        if (distribueAnnulation) {
            if (void* panneau = PanneauSecondaireCourant(s)) {
                void* donnees = vueApi.target(v.donneesPointeurHandle);
                if (donnees && v.boutonsUnity) {
                    DistribuePointeur(s, panneau, donnees, {Entree::Annule, v.dernierePositionWin32, -1, 0, 0, 0});
                }
                if (donnees && v.positionUnityConnue) {
                    DistribuePointeur(s, panneau, donnees, {Entree::Quitte, v.dernierePositionWin32, -1, 0, 0, 0});
                }
            }
        }
    }
    while (v.readbackCompte > 0) {
        auto& rb = v.readbacks[v.readbackDebut];
        v.readbackDebut = (v.readbackDebut + 1) % MAX_READBACKS;
        --v.readbackCompte;
        vueApi.attendLecture(&rb, nullptr);
    }
    void* owned = nullptr;
    ReleaseViewTarget(vueApi, v.renderTarget, v.textureHandle, v.cameraHandle, v.panneauHandle, &owned);
    if (!DeferD3D12Targets(s, owned, v.textureRemplaceeHandle)) {
        for (void* handle : {owned, v.textureRemplaceeHandle}) {
            if (!handle) continue;
            void* texture = vueApi.target(handle);
            if (texture && vueApi.isAlive(texture, nullptr)) vueApi.detruitObjet(texture, nullptr);
            vueApi.release(handle);
        }
    }
    for (void* handle : {v.donneesPointeurHandle, v.panneauHandle, v.panneauPrincipalHandle,
                         v.compositorHandle, v.cameraHandle}) {
        if (handle) {
            vueApi.release(handle);
        }
    }
    LibereTamponsDib(s);
    v = {};
}


BOOL CALLBACK TrouveFenetreUnity(HWND fenetre, LPARAM resultat) {
    DWORD processus = 0;
    GetWindowThreadProcessId(fenetre, &processus);
    if (processus == GetCurrentProcessId() && IsWindowVisible(fenetre)) {
        wchar_t classe[64]{};
        if (GetClassNameW(fenetre, classe, static_cast<int>(std::size(classe))) && std::wcscmp(classe, L"UnityWndClass") == 0) {
            *reinterpret_cast<HWND*>(resultat) = fenetre;
            return FALSE;
        }
    }
    return TRUE;
}


static HICON IconeDofus(bool petite, UINT dpi) {
    // Dofus.exe icon group (3.7.14.18).
    const int largeur = GetSystemMetricsForDpi(petite ? SM_CXSMICON : SM_CXICON, dpi);
    const int hauteur = GetSystemMetricsForDpi(petite ? SM_CYSMICON : SM_CYICON, dpi);
    return static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(103), IMAGE_ICON,
                                         largeur, hauteur, LR_SHARED));
}


void ReprendIconesFenetre(HWND fenetreA, HWND fenetreB) {
    for (const auto taille : {ICON_BIG, ICON_SMALL}) {
        if (const HICON icone = IconeDofus(taille == ICON_SMALL, GetDpiForWindow(fenetreB))) {
            DefWindowProcW(fenetreB, WM_SETICON, taille, reinterpret_cast<LPARAM>(icone));
            continue;
        }
        DWORD_PTR icone = 0;
        SendMessageTimeoutW(fenetreA, WM_GETICON, taille, 0, SMTO_ABORTIFHUNG | SMTO_BLOCK, 50, &icone);
        if (!icone) icone = GetClassLongPtrW(fenetreA, taille == ICON_BIG ? GCLP_HICON : GCLP_HICONSM);
        if (icone) DefWindowProcW(fenetreB, WM_SETICON, taille, static_cast<LPARAM>(icone));
    }
}

HWND CreeFenetreSecondaire(int s, int largeur, int hauteur) {
    const bool neutre = HoteUnityNeutre();
    HWND fenetreA = nullptr;
    if (neutre) {
        fenetreA = SurfaceHoteUnity();
        if (!fenetreA) return nullptr;
    } else {
        EnumWindows(TrouveFenetreUnity, reinterpret_cast<LPARAM>(&fenetreA));
        if (fenetreA) fenetrePrincipaleUnity = fenetreA;
    }
    vues[s].fenetrePrincipale = fenetreA;
    const DWORD styleA = fenetreA ? static_cast<DWORD>(GetWindowLongPtrW(fenetreA, GWL_STYLE)) : WS_OVERLAPPEDWINDOW;
    const int mode = vueApi.modeEcran(nullptr);
    const bool sansBordure = mode == 0 || mode == 1 || ((styleA & WS_POPUP) != 0 && (styleA & WS_CAPTION) == 0);
    const bool maximisee = !sansBordure && (mode == 2 || (fenetreA && IsZoomed(fenetreA)));
    DWORD style = sansBordure ? WS_POPUP : WS_OVERLAPPEDWINDOW;
    if (maximisee) style |= WS_MAXIMIZE;
    const UINT dpi = fenetreA ? GetDpiForWindow(fenetreA) : GetDpiForSystem();
    RECT cadre{0, 0, largeur, hauteur};
    AdjustWindowRectExForDpi(&cadre, style, FALSE, 0, dpi);
    LONG largeurCadre = cadre.right - cadre.left;
    LONG hauteurCadre = cadre.bottom - cadre.top;
    MONITORINFO ecran{sizeof(MONITORINFO)};
    LONG x = CW_USEDEFAULT;
    LONG y = CW_USEDEFAULT;
    if (GetMonitorInfoW(MonitorFromWindow(fenetreA, MONITOR_DEFAULTTOPRIMARY), &ecran)) {
        const auto& zone = sansBordure ? ecran.rcMonitor : ecran.rcWork;
        const LONG largeurDispo = zone.right - zone.left;
        const LONG hauteurDispo = zone.bottom - zone.top;
        if (sansBordure) {
            largeurCadre = largeurDispo;
            hauteurCadre = hauteurDispo;
        } else if (largeurCadre > largeurDispo) {
            hauteurCadre = MulDiv(hauteurCadre, largeurDispo, largeurCadre);
            largeurCadre = largeurDispo;
        }
        if (hauteurCadre > hauteurDispo) {
            largeurCadre = MulDiv(largeurCadre, hauteurDispo, hauteurCadre);
            hauteurCadre = hauteurDispo;
        }
        const LONG decalage = (!sansBordure && !maximisee)
            ? MulDiv((s - 1) * 28, static_cast<int>(dpi ? dpi : 96u), 96) : 0;
        x = std::min(zone.right - largeurCadre, zone.left + (largeurDispo - largeurCadre) / 2 + decalage);
        y = std::min(zone.bottom - hauteurCadre, zone.top + (hauteurDispo - hauteurCadre) / 2 + decalage);
    }
    wchar_t titre[128]{};
    if (!neutre || !GetWindowTextW(fenetreA, titre, static_cast<int>(std::size(titre)))) {
        _snwprintf_s(titre, std::size(titre), _TRUNCATE, L"Dofus — Compte %c", static_cast<wchar_t>(LettreSession(s)));
    }
    const HWND fenetre = CreateWindowExW(0, WindowClassName(), titre, style,
                                         x, y, largeurCadre, hauteurCadre, nullptr, nullptr, moduleHandle,
                                         reinterpret_cast<LPVOID>(static_cast<INT_PTR>(s)));
    if (fenetre) {
        if (fenetreA) ReprendIconesFenetre(fenetreA, fenetre);
        LogVerbose(sansBordure ? "view=window_borderless" : maximisee ? "view=window_maximized" : "view=window_normal");
    }
    return fenetre;
}


namespace {

void AffichePremiereImage(int s) {
    vues[s].hasFrame = true;
    if (!HoteUnityNeutre()) AfficheVue(vues[s].window);
}

} // namespace


bool OuvreVue(int s, void* compositeur, void* cameraA, void* panneauA, void* cameraB, void* panneauB) {
    if (!EstSessionSecondaire(s)) return false;
    auto& v = vues[s];
    if (!ready || GetCurrentThreadId() != mainThread || !vueApiReady || !pointeurApiPret || v.textureHandle
        || !primaryHandle || !compositeur || !VueDeSessionSecondaire(s, compositeur, panneauA, panneauB)) {
        return false;
    }
    void* primaryCompositor = vueApi.target(primaryHandle);
    if (!primaryCompositor || primaryCompositor == compositeur
        || !vueApi.isAlive(primaryCompositor, nullptr)) {
        return false;
    }
    void* classe = api.objectGetClass(primaryCompositor);
    if (!InstanceVivante(compositeur, classe) || !ServicesDistincts(primaryCompositor, compositeur, classe)
        || cameraA == cameraB || panneauA == panneauB
        || !InstanceVivante(cameraA, vueApi.cameraClass) || !InstanceVivante(cameraB, vueApi.cameraClass)
        || !InstanceVivante(panneauA, vueApi.panelClass) || !InstanceVivante(panneauB, vueApi.panelClass)) {
        return false;
    }
    void* texture = vueApi.cameraTexture(cameraB, nullptr);
    void* ciblePrecedente = vueApi.panelTexture(panneauB, nullptr);
    void* textureCameraA = vueApi.cameraTexture(cameraA, nullptr);
    void* texturePanneauA = vueApi.panelTexture(panneauA, nullptr);
    const bool textureReutilisable = texture && vueApi.isAlive(texture, nullptr)
        && ciblePrecedente == texture
        && texture != textureCameraA && texture != texturePanneauA;
    const int largeurDemandee = textureReutilisable ? vueApi.width(texture, nullptr) : vueApi.largeurCamera(cameraA, nullptr);
    const int hauteurDemandee = textureReutilisable ? vueApi.height(texture, nullptr) : vueApi.hauteurCamera(cameraA, nullptr);
    const auto taille = FitViewRenderExtent(largeurDemandee, hauteurDemandee);
    if (!taille.width) return false;
    const int width = static_cast<int>(taille.width);
    const int height = static_cast<int>(taille.height);
    const bool textureDediee = textureReutilisable && width == largeurDemandee && height == hauteurDemandee;
    void* panneau = pointeurApi.panneau(panneauB, nullptr);
    int nombrePointeurs = 0;
    void* souris = nullptr;
    pointeurApi.initialiseClasse(pointeurApi.classeIdentifiantPointeur);
    pointeurApi.initialiseClasse(pointeurApi.classeTypeSouris);
    pointeurApi.litStatique(pointeurApi.champNombrePointeurs, &nombrePointeurs);
    pointeurApi.litStatique(pointeurApi.champTypeSouris, &souris);
    const int idPointeur = nombrePointeurs - s;
    if (!panneau || panneau == pointeurApi.panneau(panneauA, nullptr) || !souris || idPointeur < 1
        || pointeurApi.panneauDuPointeur(idPointeur, 0, nullptr)) {
        return false;
    }
    void* donnees = pointeurApi.alloueObjet(pointeurApi.classeDonnees);
    if (!donnees) {
        return false;
    }
    void* exception = nullptr;
    pointeurApi.appelle(pointeurApi.constructeurDonnees, donnees, nullptr, &exception);
    if (exception) {
        return false;
    }
    v.identifiantPointeur = idPointeur;
    pointeurApi.identifiant(donnees, v.identifiantPointeur, nullptr);
    pointeurApi.type(donnees, souris, nullptr);
    pointeurApi.sourisPrincipale(donnees, true, nullptr);
    const UINT dpi = GetDpiForSystem();
    const WNDCLASSEXW windowClass{sizeof(WNDCLASSEXW), CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS, VueWndProc,
                                 0, 0, moduleHandle, IconeDofus(false, dpi),
                                 nullptr, nullptr, nullptr, WindowClassName(), IconeDofus(true, dpi)};
    if (!RegisterClassExW(&windowClass) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        return false;
    }
    v.compositorHandle = vueApi.keep(compositeur, false);
    v.panneauHandle = vueApi.keep(panneauB, false);
    v.panneauPrincipalHandle = vueApi.keep(panneauA, false);
    v.donneesPointeurHandle = vueApi.keep(donnees, false);
    v.cameraHandle = vueApi.keep(cameraB, false);
    v.bytes = static_cast<size_t>(width) * height * 4;
    if (!v.compositorHandle || !v.panneauHandle || !v.panneauPrincipalHandle
        || !v.donneesPointeurHandle || !v.cameraHandle) {
        LibereVue(s);
        return false;
    }
    if (!textureDediee) {
        if (!RetainPreviousTargets(vueApi, v.renderTarget, texture, ciblePrecedente)) {
            LogTargetFailure(s, "target_retention_failed", taille);
            LibereVue(s);
            return false;
        }
        texture = pointeurApi.alloueObjet(vueApi.classeTextureRendu);
        if (!texture) {
            LogTargetFailure(s, "texture_alloc_failed", taille);
            LibereVue(s);
            return false;
        }
        v.textureHandle = vueApi.keep(texture, false);
        if (!v.textureHandle) {
            LogTargetFailure(s, "texture_handle_failed", taille);
            LibereVue(s);
            return false;
        }
        v.renderTarget.owned = true;
        if (!CreateRenderTarget(texture, taille)) {
            LogTargetFailure(s, "texture_create_failed", taille);
            LibereVue(s);
            return false;
        }
        AttachViewTarget(vueApi, v.renderTarget, texture, cameraB, panneauB);
    } else {
        v.textureHandle = vueApi.keep(texture, false);
        if (!v.textureHandle) {
            LogTargetFailure(s, "texture_handle_failed", taille);
            LibereVue(s);
            return false;
        }
    }
    v.bitmap.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    v.bitmap.bmiHeader.biWidth = width;
    v.bitmap.bmiHeader.biHeight = vueApi.typeAppareilGraphique(nullptr) == DIRECT3D12 ? height : -height;
    v.bitmap.bmiHeader.biPlanes = 1;
    v.bitmap.bmiHeader.biBitCount = 32;
    // Allocate the DIB pair only for GDI fallback (about 16 MiB per 1080p view).
    LARGE_INTEGER frequence{};
    if (!QueryPerformanceFrequency(&frequence)) {
        LibereVue(s, false);
        return false;
    }
    v.frequenceCompteur = frequence.QuadPart;
    v.window = CreeFenetreSecondaire(s, width, height);
    if (!v.window) {
        LibereVue(s, false);
        return false;
    }
    const int gfxType = TypeAppareilGraphiqueActuel();
    if (!InitialisePresentateurGpu(s, v.window, texture, width, height)
        && EstBackendGpuNatif(gfxType)) {
        v.initD3D12Differee = true;
    }
    v.ouverture = GetTickCount64();
    gpu_trace::Mark(gpu_trace::viewMask, s, true);
    char msg[96]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "view=attached session=%c resolution=%dx%d gfx=%s",
                LettreSession(s), width, height, NomBackendGpu(gfxType));
    Log(msg);
    return true;
}


// A secondary WM_SIZE never resizes the Unity player. Replay only the two
// synchronous steps of CheckCameraRatio, with Screen bound to this view's RT.
static bool RefreshWorldViewport(int s, void* camera, void* panel, void* texture, bool layoutOnly) {
    const auto& owner = amorcages[s];
    const auto* session = sessionsPubliees[s].load(std::memory_order_acquire);
    if (!session || !session->bus || !owner.viewportHandle || !apiInterfacePrete || !pointeurApi.appelle
        || !camera || camera != owner.cameraB || !panel || panel != owner.panneauB || texture != owner.texture
        || !vueApi.isAlive(camera, nullptr) || !vueApi.isAlive(panel, nullptr)
        || vueApi.cameraTexture(camera, nullptr) != texture || vueApi.panelTexture(panel, nullptr) != texture) return false;

    void* controller = vueApi.target(owner.viewportHandle);
    const auto& service = apiInterface.services[ApiInterface::viewportIndex];
    if (!controller || api.objectGetClass(controller) != service.classe) return false;
    void* bus = nullptr;
    void* boundCamera = nullptr;
    api.fieldGetValue(controller, service.champBus, &bus);
    api.fieldGetValue(controller, apiInterface.viewportCameraField, &boundCamera);
    if (bus != session->bus || boundCamera != camera) {
        LogTargetFailure(s, "viewport_owner_mismatch", {static_cast<unsigned>(vues[s].bitmap.bmiHeader.biWidth),
                                                        static_cast<unsigned>(HauteurVue(s))});
        return false;
    }

    const auto readRect = apiInterface.viewportRect;
    const auto before = readRect && !layoutOnly ? readRect(camera, nullptr) : RectangleUnity{};
    void* exception = nullptr;
    const auto previous = EntreContexteVisuel(s);
    __try {
        if (!layoutOnly) pointeurApi.appelle(apiInterface.viewportApplyRect, controller, nullptr, &exception);
        if (!exception) pointeurApi.appelle(apiInterface.viewportLayoutBars, controller, nullptr, &exception);
    } __finally {
        QuitteContexteVisuel(previous);
    }
    if (!layoutOnly || exception) {
        char change[100] = "unavailable";
        if (readRect && !layoutOnly) {
            const auto after = readRect(camera, nullptr);
            _snprintf_s(change, sizeof(change), _TRUNCATE, "%.3f,%.3f,%.3f,%.3f->%.3f,%.3f,%.3f,%.3f",
                        before.x, before.y, before.largeur, before.hauteur,
                        after.x, after.y, after.largeur, after.hauteur);
        }
        char message[240]{};
        _snprintf_s(message, sizeof(message), _TRUNCATE,
                    "view=viewport session=%c target=%ldx%ld pixels=%dx%d rect=%s status=%s",
                    LettreSession(s), vues[s].bitmap.bmiHeader.biWidth, HauteurVue(s),
                    vueApi.largeurCamera(camera, nullptr), vueApi.hauteurCamera(camera, nullptr), change,
                    exception ? "exception" : "ok");
        Log(message);
    }
    return !exception;
}

void TermineRenduVue(int s) {
    if (!EstSessionSecondaire(s) || D3D12DeviceLost()) return;
    auto& v = vues[s];
    if (v.lectureEnEchec || !v.window || IsIconic(v.window)) return;
    if (!v.doitRendreTrame && v.hasFrame && GetForegroundWindow() != v.window) return;
    void* panneau = PanneauSecondaireCourant(s);
    if (!panneau) return;
    void* texture = vueApi.target(v.textureHandle);
    if (!ValidateViewTexture(vueApi, s, texture, v.bitmap.bmiHeader.biWidth, HauteurVue(s))) {
        v.lectureEnEchec = true;
        return;
    }
    GardeSectionPerf gardePanneauB(SectionPerf::RenduPanneauB);
    vueApi.rendPanneau(panneau, true, nullptr);
    // The D3D12 copy expects this exact target to have just received the UI pass.
    // A rebuild can replace the panel's target during composition.
    if (EstPresentateurD3D12Actif(s)) {
        void* settings = vueApi.target(v.panneauHandle);
        if (!settings || !vueApi.isAlive(settings, nullptr) || vueApi.panelTexture(settings, nullptr) != texture) {
            InvalidateD3D12Source(s);
            return;
        }
    }
    // resolvedStyle may still describe the previous target until the panel has rendered.
    if (v.viewportAfterLayout) {
        if (ShouldAttemptViewportRetry(v.viewportLayoutRetries)) {
            if (RefreshWorldViewport(s, vueApi.target(v.cameraHandle), vueApi.target(v.panneauHandle), texture, true)) {
                v.viewportAfterLayout = false;
                v.viewportLayoutRetries = 0;
            } else {
                v.viewportLayoutRetries = AdvanceViewportRetry(v.viewportLayoutRetries);
                if (v.viewportLayoutRetries == VIEWPORT_FAST_RETRY_LIMIT) {
                    char msg[96]{};
                    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "view=viewport_layout_retry_backoff session=%c", LettreSession(s));
                    LogVerbose(msg);
                }
            }
        } else {
            v.viewportLayoutRetries = AdvanceViewportRetry(v.viewportLayoutRetries);
        }
    }
    if (CarteSecondaireVisible(s) && !v.journaliseInterfaceEnCarte) {
        v.journaliseInterfaceEnCarte = true;
        LogVerbose("ui=panel_composed_after_map");
    }

    if (v.initD3D12Differee && !EstPresentateurGpuActif(s)) {
        const ULONGLONG maintenant = GetTickCount64();
        if (maintenant >= v.prochainEssaiD3D12Ms) {
            const char* raison = nullptr;
            if (InitialisePresentateurGpu(s, v.window, texture, v.bitmap.bmiHeader.biWidth, HauteurVue(s), &raison)) {
                v.initD3D12Differee = false;
                v.essaisInitD3D12 = 0;
                v.prochainEssaiD3D12Ms = 0;
            } else if (++v.essaisInitD3D12 >= 15) {
                v.initD3D12Differee = false;
                if (!v.journaliseEchecD3D12) {
                    v.journaliseEchecD3D12 = true;
                    char message[96]{};
                    _snprintf_s(message, sizeof(message), _TRUNCATE, "view=%s session=%c",
                                raison ? raison : "gpu_presenter_unavailable", LettreSession(s));
                    Log(message);
                }
            } else {
                // Give the driver time to recover from a reset or resize.
                v.prochainEssaiD3D12Ms = maintenant + (v.recuperationsD3D12 > 0 ? 500ULL : 100ULL);
            }
        }
    }
    if (ProgrammePresentationGpu(s, texture)) return;

    if (!vueApi.request || v.readbackCompte >= MAX_READBACKS) return;
    const Readback req = vueApi.request(texture, 0, BGRA32, nullptr, nullptr);
    if (!req.pointer) {
        if (!v.journaliseLectureIgnoree) {
            v.journaliseLectureIgnoree = true;
            Log("view=gpu_readback_unavailable");
        }
        return;
    }
    const size_t slot = (v.readbackDebut + v.readbackCompte) % MAX_READBACKS;
    v.readbacks[slot] = req;
    ++v.readbackCompte;
    if (!v.hasFrame && v.readbackCompte == 1) LogVerbose("view=gpu_composition_before_readback");
}


void ActualiseVue(int s, const ViewFrame& frame) {
    if (!EstSessionSecondaire(s)) return;
    auto& v = vues[s];
    if (!v.textureHandle) {
        return;
    }
    if (v.lectureEnEchec || !v.window) {
        LibereVue(s);
        return;
    }
    void* compositeur = vueApi.target(v.compositorHandle);
    void* texture = vueApi.target(v.textureHandle);
    void* camera = vueApi.target(v.cameraHandle);
    if (!vueApi.isAlive(texture, nullptr)) {
        LogTargetFailure(s, "texture_lost", {static_cast<unsigned>(v.bitmap.bmiHeader.biWidth),
                                             static_cast<unsigned>(HauteurVue(s))});
        LibereVue(s);
        return;
    }
    if (!vueApi.isAlive(compositeur, nullptr)
        || !InstanceVivante(camera, vueApi.cameraClass)) {
        LibereVue(s);
        return;
    }
    if (!v.hasFrame && GetTickCount64() - v.ouverture >= 30000) {
        Log("view=first_frame_timeout");
        LibereVue(s);
        return;
    }
    MaintientCameraSecondaireActive(s);
    if (FocusCarteSession(s)) {
        HCURSOR curseur = CurseurCourantUnity();
        HCURSOR effectif = curseur ? curseur : LoadCursorW(nullptr, IDC_ARROW);
        if (effectif != v.dernierCurseur) {
            POINT pt{};
            if (GetCursorPos(&pt) && WindowFromPoint(pt) == v.window) {
                SetCursor(effectif);
            }
            v.dernierCurseur = effectif;
        }
    }
    void* reglages = vueApi.target(v.panneauHandle);
    const ULONGLONG maintenantMs = GetTickCount64();
    if (v.textureRemplaceeHandle && maintenantMs >= v.libereTextureRemplaceeMs && CanRetireD3D12Source(s)) {
        void* ancienneTexture = vueApi.target(v.textureRemplaceeHandle);
        if (ancienneTexture && vueApi.isAlive(ancienneTexture, nullptr)) {
            vueApi.detruitObjet(ancienneTexture, nullptr);
        }
        vueApi.release(v.textureRemplaceeHandle);
        v.textureRemplaceeHandle = nullptr;
        v.libereTextureRemplaceeMs = 0;
    }
    const bool debounceResizePret = v.dernierResizeClientMs != 0
        && (maintenantMs - v.dernierResizeClientMs) >= 350ULL;
    const bool retryResizePret = v.prochainResizeEssaiMs != 0
        && maintenantMs >= v.prochainResizeEssaiMs;
    if (v.hasFrame && EstPresentateurGpuActif(s) && !D3D12DeviceLost() && !v.textureRemplaceeHandle && !IsIconic(v.window)
        && (debounceResizePret || retryResizePret)) {
        v.dernierResizeClientMs = 0;
        v.prochainResizeEssaiMs = 0;
        if (v.cibleLargeurClient >= 320 && v.cibleHauteurClient >= 200) {
            const auto nouvelleTaille = FitViewRenderExtent(
                static_cast<int>(v.cibleLargeurClient), static_cast<int>(v.cibleHauteurClient));
            if (nouvelleTaille.width > 0
                && (static_cast<int>(nouvelleTaille.width) != v.bitmap.bmiHeader.biWidth
                    || static_cast<int>(nouvelleTaille.height) != HauteurVue(s))) {
                void* nouvelleTexture = pointeurApi.alloueObjet(vueApi.classeTextureRendu);
                if (nouvelleTexture && CreateRenderTarget(nouvelleTexture, nouvelleTaille)) {
                    if (void* nouveauHandle = vueApi.keep(nouvelleTexture, false)) {
                        InvalidateD3D12Source(s);
                        vueApi.cibleCamera(camera, nouvelleTexture, nullptr);
                        if (vueApi.isAlive(reglages, nullptr)) {
                            vueApi.ciblePanneau(reglages, nouvelleTexture, nullptr);
                        }
                        if (amorcages[s].texture == texture) {
                            amorcages[s].texture = nouvelleTexture;
                        }
                        if (v.renderTarget.owned) {
                            v.textureRemplaceeHandle = v.textureHandle;
                            v.libereTextureRemplaceeMs = maintenantMs + 500ULL;
                        } else {
                            // The first target may belong to Unity. Restore it on detach,
                            // and only destroy the textures this view allocated.
                            v.renderTarget.borrowedBeforeResize = v.textureHandle;
                            v.renderTarget.owned = true;
                        }
                        v.textureHandle = nouveauHandle;
                        texture = nouvelleTexture;
                        v.bitmap.bmiHeader.biWidth = static_cast<LONG>(nouvelleTaille.width);
                        const LONG height = static_cast<LONG>(nouvelleTaille.height);
                        v.bitmap.bmiHeader.biHeight = v.bitmap.bmiHeader.biHeight < 0 ? -height : height;
                        v.bytes = static_cast<size_t>(nouvelleTaille.width) * nouvelleTaille.height * 4;
                        v.viewportPending = true;
                        v.viewportRetries = 0;
                        v.viewportLayoutRetries = 0;
                        v.textureResizeRetries = 0;
                        v.prochainResizeEssaiMs = 0;
                        char msg[96]{};
                        _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                                    "view=texture_resized session=%c size=%ux%u",
                                    LettreSession(s), nouvelleTaille.width, nouvelleTaille.height);
                        LogVerbose(msg);
                    } else {
                        if (vueApi.isAlive(nouvelleTexture, nullptr)) {
                            vueApi.detruitObjet(nouvelleTexture, nullptr);
                        }
                        if (++v.textureResizeRetries < 3u) {
                            v.prochainResizeEssaiMs = maintenantMs + 150ULL;
                        }
                    }
                } else {
                    if (nouvelleTexture && vueApi.isAlive(nouvelleTexture, nullptr)) {
                        vueApi.detruitObjet(nouvelleTexture, nullptr);
                    }
                    LogTargetFailure(s, "texture_resize_failed", nouvelleTaille);
                    if (++v.textureResizeRetries < 3u) {
                        v.prochainResizeEssaiMs = maintenantMs + 150ULL;
                    }
                }
            }
        }
    }
    if (vueApi.isAlive(reglages, nullptr) && vueApi.panelTexture(reglages, nullptr) != texture) {
        vueApi.ciblePanneau(reglages, texture, nullptr);
    }
    if (v.viewportPending) {
        if (ShouldAttemptViewportRetry(v.viewportRetries)) {
            if (RefreshWorldViewport(s, camera, reglages, texture, false)) {
                v.viewportPending = false;
                v.viewportRetries = 0;
                v.viewportAfterLayout = true;
                v.viewportLayoutRetries = 0;
            } else {
                v.viewportRetries = AdvanceViewportRetry(v.viewportRetries);
                if (v.viewportRetries == VIEWPORT_FAST_RETRY_LIMIT) {
                    char msg[96]{};
                    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "view=viewport_retry_backoff session=%c", LettreSession(s));
                    LogVerbose(msg);
                }
            }
        } else {
            v.viewportRetries = AdvanceViewportRetry(v.viewportRetries);
        }
    }

    auto presentation = EtatPresentationGpu(s);
    if (presentation.failed) {
        FermePresentateurGpu(s);
        presentation = {};
        // The 3.8 client lacks AsyncGPUReadback.Request. A transient GPU presenter failure
        // would leave the view blank without a retry.
        const int gfxType = TypeAppareilGraphiqueActuel();
        if (D3D12DeviceLost()) {
            v.initD3D12Differee = false;
        } else if (EstBackendGpuNatif(gfxType) && v.recuperationsD3D12 < 8) {
            ++v.recuperationsD3D12;
            v.initD3D12Differee = true;
            v.essaisInitD3D12 = 0;
            v.prochainEssaiD3D12Ms = GetTickCount64() + 500ULL;
            Log(gfxType == DIRECT3D11 ? "view=d3d11_recovery" : "view=d3d12_recovery");
        } else {
            Log(gfxType == DIRECT3D11 ? "view=d3d11_fallback_gdi" : "view=d3d12_fallback_gdi");
        }
    }

    const bool premierPlan = frame.focusedSession == s;
    if (!premierPlan) v.foregroundSample.Interrupt();
    const bool modeD3D12 = presentation.active;
    if (modeD3D12) {
        const auto presentees = presentation.imagesPresented;
        if (presentees > v.dernieresImagesPresentees) {
            const auto deltaImages = presentees - v.dernieresImagesPresentees;
            v.dernieresImagesPresentees = presentees;
            if (!v.hasFrame) {
                AffichePremiereImage(s);
                char msg[80]{};
                _snprintf_s(msg, sizeof(msg), _TRUNCATE, "view=first_frame session=%c", LettreSession(s));
                Log(msg);
            }
            RecordPresentedFrames(s, premierPlan, deltaImages);
        }
    } else {
        bool aNouvelleImage = false;
        Readback dernierTermine{};
        while (v.readbackCompte > 0) {
            auto& tete = v.readbacks[v.readbackDebut];
            const bool erreur = vueApi.hasError(&tete, nullptr);
            if (!erreur && !vueApi.done(&tete, nullptr)) break;
            Readback courant = tete;
            v.readbackDebut = (v.readbackDebut + 1) % MAX_READBACKS;
            --v.readbackCompte;
            if (erreur || vueApi.layers(&courant, nullptr) != 1
                || vueApi.layerBytes(&courant, nullptr) != static_cast<int>(v.bytes)) {
                if (!v.journaliseLectureIgnoree) {
                    v.journaliseLectureIgnoree = true;
                    Log("view=gpu_readback_skipped");
                }
                continue;
            }
            dernierTermine = courant;
            aNouvelleImage = true;
        }
        if (aNouvelleImage && AssureTamponsDib(s)) {
            const void* pixels = vueApi.pixels(&dernierTermine, 0, nullptr);
            if (pixels) {
                const size_t arriere = 1u - v.tamponAffiche;
                std::memcpy(v.tampons[arriere].pixels, pixels, v.bytes);
                v.tamponAffiche = arriere;
                if (!v.hasFrame) {
                    AffichePremiereImage(s);
                    char msg[64]{};
                    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "view=first_frame session=%c", LettreSession(s));
                    Log(msg);
                }
                if (v.window && !IsIconic(v.window)) {
                    if (HDC dc = GetDC(v.window)) {
                        RECT bounds{};
                        GetClientRect(v.window, &bounds);
                        PeintImageVue(s, dc, bounds, false);
                        ReleaseDC(v.window, dc);
                    }
                }
                RecordPresentedFrames(s, premierPlan, 1);
            }
        }
    }
    const bool pretPourRendu = modeD3D12 || v.readbackCompte < MAX_READBACKS;
    const bool doitRendre = pretPourRendu && frame.presentation.render.test(s - PREMIERE_SESSION_SECONDAIRE);
    v.doitRendreTrame = doitRendre;
    if (vueApi.cameraActive(camera, nullptr) != doitRendre) vueApi.activeCamera(camera, doitRendre, nullptr);
}


void ArreteVueSurException(int s) {
    Log("view=native_exception");
    __try {
        LibereVue(s, false);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        Log("view=release_interrupted");
    }
}


void InitialiseCurseurUnity() {
    if (curseurManagerUnitySlot || !apiMonde.resolveIcall) return;
    // In UnityPlayer, SetCursor_Injected calls GetCursorManager (E8 rel32, 48 8B F0).
    // The getter reads g_CursorManager via RIP-relative MOV. The active HCURSOR is at +0x18.
    const auto* setCursor = static_cast<const std::uint8_t*>(
        apiMonde.resolveIcall("UnityEngine.Cursor::SetCursor_Injected"));
    if (!setCursor) return;
    __try {
        const std::uint8_t* callSite = nullptr;
        for (std::size_t off = 0x10; off <= 0x60; ++off) {
            if (setCursor[off] == 0xe8 && setCursor[off + 5] == 0x48
                && setCursor[off + 6] == 0x8b && setCursor[off + 7] == 0xf0) {
                callSite = setCursor + off;
                break;
            }
        }
        if (!callSite) return;
        std::int32_t dispCall = 0;
        std::memcpy(&dispCall, callSite + 1, sizeof(dispCall));
        const auto* getMgr = callSite + 5 + dispCall;
        if (getMgr[0] != 0x48 || getMgr[1] != 0x83 || getMgr[2] != 0xec
            || getMgr[4] != 0x48 || getMgr[5] != 0x8b || getMgr[6] != 0x05
            || getMgr[11] != 0x48 || getMgr[12] != 0x85 || getMgr[13] != 0xc0) {
            return;
        }
        std::int32_t dispMgr = 0;
        std::memcpy(&dispMgr, getMgr + 7, sizeof(dispMgr));
        curseurManagerUnitySlot = reinterpret_cast<void* const*>(getMgr + 11 + dispMgr);
        LogVerbose("view=unity_cursor_manager_resolved");
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        curseurManagerUnitySlot = nullptr;
    }
}


HCURSOR CurseurCourantUnity() {
    if (!curseurManagerUnitySlot) return nullptr;
    const auto* mgr = static_cast<const std::uint8_t*>(*curseurManagerUnitySlot);
    if (!mgr) return nullptr;
    HCURSOR curseur = nullptr;
    std::memcpy(&curseur, mgr + 0x18, sizeof(curseur));
    return curseur;
}


RectangleUnity ZoneRenduSession(int s) {
    if (!EstSessionSecondaire(s)) return {};
    const auto& v = vues[s];
    if (v.bitmap.bmiHeader.biWidth > 0 && HauteurVue(s) > 0) {
        return {0.0f, 0.0f, static_cast<float>(v.bitmap.bmiHeader.biWidth), static_cast<float>(HauteurVue(s))};
    }
    if (amorcages[s].texture) {
        return {0.0f, 0.0f, static_cast<float>(vueApi.width(amorcages[s].texture, nullptr)),
                            static_cast<float>(vueApi.height(amorcages[s].texture, nullptr))};
    }
    return {};
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
