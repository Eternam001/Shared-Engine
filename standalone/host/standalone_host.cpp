// Host services for the standalone background renderer.
#include "engine_state.h"
#include "audio/audio_fmod.h"
#include "background_host.h"
#include "host_idle_timer.h"
#include "presentation/renderers/d3d12_diagnostics.h"
#include "standalone/diagnostics/crash_report.h"
#include "standalone/diagnostics/sentry_guard.h"
#include "standalone/diagnostics/session_diagnostics.h"
#include <dwmapi.h>

namespace shared_engine {

namespace {

HWND surfaceHote = nullptr;
constexpr wchar_t PROP_SURFACE_MOTEUR[] = L"Dofus.SharedEngine.EngineOnly";
constexpr wchar_t PROP_MASQUE_DEMARRAGE[] = L"Dofus.SharedEngine.StartupCloak";
constexpr wchar_t PROP_REGION_DEMARRAGE[] = L"Dofus.SharedEngine.StartupRegion";
constexpr wchar_t PROP_HORS_BARRE_DEMARRAGE[] = L"Dofus.SharedEngine.StartupNoTaskbar";
constexpr LONG_PTR STYLES_BARRE_DES_TACHES = WS_EX_APPWINDOW | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;

HWND TrouveFenetreInterneUnity() {
    HWND candidat = nullptr;
    while ((candidat = FindWindowExW(nullptr, candidat, L"UnityWndClass", nullptr)) != nullptr) {
        DWORD processus = 0;
        GetWindowThreadProcessId(candidat, &processus);
        RECT cadre{};
        if (processus == GetCurrentProcessId() && GetWindowTextLengthW(candidat) > 0
            && GetClientRect(candidat, &cadre) && cadre.right >= 100 && cadre.bottom >= 100) {
            return candidat;
        }
    }
    return nullptr;
}

bool ExclutSurfaceDeLaBarreDesTaches(HWND fenetre) {
    const LONG_PTR actuel = GetWindowLongPtrW(fenetre, GWL_EXSTYLE);
    if ((actuel & STYLES_BARRE_DES_TACHES) == WS_EX_NOACTIVATE) return true;

    const LONG_PTR voulu = (actuel | WS_EX_TOOLWINDOW) & ~static_cast<LONG_PTR>(WS_EX_APPWINDOW);
    if (actuel == voulu) return true;

    ShowWindow(fenetre, SW_HIDE);
    SetLastError(ERROR_SUCCESS);
    if (!SetWindowLongPtrW(fenetre, GWL_EXSTYLE, voulu) && GetLastError() != ERROR_SUCCESS) return false;
    return SetWindowPos(fenetre, nullptr, 0, 0, 0, 0,
                        SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE) != FALSE;
}

// Checked with verrouHotAttach held to include requests received between Unity frames.
std::bitset<MAX_SESSIONS> CollectActiveOrQueuedAccounts() {
    std::bitset<MAX_SESSIONS> accounts;
    for (int s = PREMIERE_SESSION_SECONDAIRE; s < MAX_SESSIONS; ++s) {
        const auto state = amorcages[s].etat.load(std::memory_order_acquire);
        if (parametresLanceurSessions[s].pret || (state != EtatAmorcage::Disponible && state != EtatAmorcage::Termine)) {
            accounts.set(s);
        }
    }
    return accounts;
}

} // namespace

static void CALLBACK OnBgHostWindowCreated(
    HWINEVENTHOOK, DWORD evenement, HWND fenetre, LONG objet, LONG enfant, DWORD, DWORD) {
    if (evenement != EVENT_OBJECT_CREATE || !fenetre || objet != OBJID_WINDOW || enfant != CHILDID_SELF
        || !HoteUnityNeutre() || GetAncestor(fenetre, GA_ROOT) != fenetre) {
        return;
    }

    DWORD pid = 0;
    GetWindowThreadProcessId(fenetre, &pid);
    wchar_t classe[48]{};
    if (pid != GetCurrentProcessId() || !GetClassNameW(fenetre, classe, static_cast<int>(std::size(classe)))
        || std::wcscmp(classe, L"UnityWndClass") != 0) {
        return;
    }

    // Hide the host before its first show to keep it out of the taskbar.
    const LONG_PTR exstyle = GetWindowLongPtrW(fenetre, GWL_EXSTYLE);
    const LONG_PTR voulu = (exstyle | WS_EX_NOACTIVATE) & ~static_cast<LONG_PTR>(WS_EX_APPWINDOW);
    if (exstyle != voulu) SetWindowLongPtrW(fenetre, GWL_EXSTYLE, voulu);
    if (!IsWindowVisible(fenetre) && (GetWindowLongPtrW(fenetre, GWL_EXSTYLE) & STYLES_BARRE_DES_TACHES) == WS_EX_NOACTIVATE) {
        SetPropW(fenetre, PROP_HORS_BARRE_DEMARRAGE, reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(1)));
    }

    const BOOL masque = TRUE;
    if (SUCCEEDED(DwmSetWindowAttribute(fenetre, DWMWA_CLOAK, &masque, sizeof(masque)))) {
        SetPropW(fenetre, PROP_MASQUE_DEMARRAGE, reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(1)));
    } else if (const HRGN vide = CreateRectRgn(0, 0, 0, 0)) {
        if (SetWindowRgn(fenetre, vide, FALSE)) {
            SetPropW(fenetre, PROP_REGION_DEMARRAGE, reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(1)));
        } else {
            DeleteObject(vide);
        }
    }
}

HWINEVENTHOOK background_host::ObserveWindowCreation() {
    return SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_CREATE, moduleHandle, OnBgHostWindowCreated,
                           GetCurrentProcessId(), 0, WINEVENT_INCONTEXT);
}

namespace {

constexpr wchar_t BaseHotAttachPipeName[] = L"\\\\.\\pipe\\DofusSharedEngineHotAttach";
constexpr wchar_t BaseHotAttachMutexName[] = L"Local\\DofusSharedEngineHotAttachInit";
wchar_t activeHotAttachPipeName[128] = L"\\\\.\\pipe\\DofusSharedEngineHotAttach";
wchar_t activeHotAttachMutexName[128] = L"Local\\DofusSharedEngineHotAttachInit";

} // namespace

void background_host::SelectActiveHostIndex(std::size_t hostIndex) noexcept {
    gpu_trace::hostIndex.store(static_cast<unsigned>(hostIndex + 1));
    if (hostIndex == 0) {
        _snwprintf_s(activeHotAttachPipeName, std::size(activeHotAttachPipeName), _TRUNCATE,
                     L"%s", BaseHotAttachPipeName);
        _snwprintf_s(activeHotAttachMutexName, std::size(activeHotAttachMutexName), _TRUNCATE,
                     L"%s", BaseHotAttachMutexName);
    } else {
        _snwprintf_s(activeHotAttachPipeName, std::size(activeHotAttachPipeName), _TRUNCATE,
                     L"%s-%zu", BaseHotAttachPipeName, hostIndex + 1);
        _snwprintf_s(activeHotAttachMutexName, std::size(activeHotAttachMutexName), _TRUNCATE,
                     L"%s-%zu", BaseHotAttachMutexName, hostIndex + 1);
    }
}

const HostConfig& GetHostConfig() {
    static const HostConfig kConfig{
        activeHotAttachPipeName,
        activeHotAttachMutexName,
        "DOFUS_SHARED_HOT_ATTACH",
        background_host::HotAttachEnvironment,
        L"DOFUS_SHARED_PERF",
        true,
        L"Dofus.SharedEngine.View",
        "DofusSharedMouse",
        R"({"name":"DofusSharedMouse","extend":"Mouse","runInBackground":"enabled"})",
        "DofusSharedKeyboard",
        R"({"name":"DofusSharedKeyboard","extend":"Keyboard","runInBackground":"enabled"})",
        L"shared-engine-%lu-%016llx.log",
        L"shared-engine-perf-%lu-%016llx.log",
        standalone::OpenSessionLog,
        true,
    };
    return kConfig;
}

void OnHotAttachServerStarted() {}
bool IsAuthorizedHotAttachClientExe(const wchar_t*, const wchar_t*) { return false; }
bool HasExtraSecondarySessionEnv() { return false; }
void ReadHostSecondarySessionsFromEnv() {}

bool HoteUnityNeutre() {
    return background_host::Current() != nullptr;
}

bool ValidationMoteurNeutre() { return false; }
void ObserveDemarrageMoteurNeutre() {}
HWND SurfaceHoteUnity() { return surfaceHote; }

bool PrepareSurfaceHoteUnity() {
    if (surfaceHote && IsWindow(surfaceHote)) return true;
    static const ULONGLONG limite = GetTickCount64() + 30000;
    static bool echec = false;
    if (echec) return false;
    if (const HWND unity = TrouveFenetreInterneUnity()) {
        const BOOL masquee = TRUE;
        const bool cloaked = SUCCEEDED(DwmSetWindowAttribute(unity, DWMWA_CLOAK, &masquee, sizeof(masquee)));
        bool cachee = cloaked;
        if (!cachee) {
            // Use an empty region when DWM cloaking is unavailable.
            if (HRGN vide = CreateRectRgn(0, 0, 0, 0)) {
                if (SetWindowRgn(unity, vide, FALSE) != 0) {
                    cachee = true;
                } else {
                    DeleteObject(vide);
                }
            }
        }
        if (cachee) {
            const bool exclue = ExclutSurfaceDeLaBarreDesTaches(unity);
            const bool marquee = exclue && SetPropW(unity, PROP_SURFACE_MOTEUR,
                                                    reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(1)));
            // URP initialization requires active composition.
            ShowWindow(unity, SW_SHOWNA);
            if (marquee) {
                surfaceHote = unity;
                if (cloaked && RemovePropW(unity, PROP_REGION_DEMARRAGE)) {
                    SetWindowRgn(unity, nullptr, FALSE);
                    LogVerbose("host=surface_region_cleared");
                }
                if (RemovePropW(unity, PROP_MASQUE_DEMARRAGE)) LogVerbose("host=surface_cloaked_at_create");
                if (RemovePropW(unity, PROP_HORS_BARRE_DEMARRAGE)) LogVerbose("host=surface_no_taskbar_at_create");
                LogVerbose("host=surface_hidden");
                return true;
            }
        }
    }
    if (GetTickCount64() >= limite) {
        echec = true;
        Log("host=surface_unavailable");
        void (*quitte)(int, const void*) = nullptr;
        if (BindMethod(FindClass("UnityEngine", "Application"), "Quit", 1, quitte)) quitte(7, nullptr);
    }
    return false;
}

void AvanceHoteUnityNeutre() {
    static HostIdleTimer idleTimer;
    static bool arretDemande = false;
    static HWND surfacePrete = nullptr;
    if (arretDemande) return;
    if (surfacePrete != surfaceHote) {
        auto* startup = background_host::Current();
        if (!startup || !surfaceHote || !apiAmorcagePrete || !apiCompositionVuePrete) return;
        const auto params = ParametresLiaisonPrimaire();
        if (!params) return;
        if (EntierParametre(params, "port") != startup->NeutralPort()) {
            static bool signale = false;
            if (!signale) Log("host=unexpected_neutral_port");
            signale = true;
            return;
        }
        // The host needs these calls before accepting the account that will create the first view.
        if (!LieApiRenduArrierePlan()) {
            static bool signale = false;
            if (!signale) Log("host=background_render_api_unavailable");
            signale = true;
            return;
        }
        apiMonde.setArrierePlan(true);
        if (!SetEnvironmentVariableW(GetHostConfig().hotAttachEnvVarW, L"1")) return;
        if (!SetPropW(surfaceHote, background_host::ReadyProperty, reinterpret_cast<HANDLE>(static_cast<UINT_PTR>(1)))) return;
        if (!startup->MarkReady()) {
            RemovePropW(surfaceHote, background_host::ReadyProperty);
            return;
        }
        if (!startup->FirstAccount().empty()) {
            const bool staged = StageFirstLauncherAccount(startup->FirstAccount());
            startup->ClearFirstAccount();
            if (!staged) {
                Log("host=first_account_rejected");
                arretDemande = true;
                RemovePropW(surfaceHote, background_host::ReadyProperty);
                void (*quitte)(int, const void*) = nullptr;
                if (BindMethod(FindClass("UnityEngine", "Application"), "Quit", 1, quitte)) quitte(7, nullptr);
                else TerminateProcess(GetCurrentProcess(), ERROR_INVALID_DATA);
                return;
            }
        }
        surfacePrete = surfaceHote;
        DemarreServeurHotAttach();
        Log("host=ready");
    }

    const ULONGLONG maintenant = GetTickCount64();

    AcquireSRWLockShared(&verrouHotAttach);
    const auto comptes = CollectActiveOrQueuedAccounts();
    ReleaseSRWLockShared(&verrouHotAttach);
    gpu_trace::activeOrQueued.store(static_cast<unsigned>(comptes.count()), std::memory_order_relaxed);

    // Keep windows from the same launch together, including accounts still queued for startup.
    if (AfficheVuesGroupees(comptes)) {
        Log("host=windows_shown");
    }

    if (!idleTimer.ShutdownDue(maintenant, comptes.any())) return;

    AcquireSRWLockExclusive(&verrouHotAttach);
    const bool vientDeRecevoirCompte = CollectActiveOrQueuedAccounts().any();
    if (!vientDeRecevoirCompte) hotAttachActif.store(false, std::memory_order_release);
    ReleaseSRWLockExclusive(&verrouHotAttach);
    if (vientDeRecevoirCompte) {
        idleTimer.ShutdownDue(maintenant, true);
        return;
    }

    arretDemande = true;
    RemovePropW(surfaceHote, background_host::ReadyProperty);
    CoupeAudioArretMoteur();
    const UINT codeSortie = idleTimer.HadAccounts() ? 0u : 1u;
    if (HANDLE chien = CreateThread(nullptr, 0,
            [](LPVOID param) -> DWORD {
                Sleep(1500);
                Log("host=shutdown_forced_timeout");
                TerminateProcess(GetCurrentProcess(), static_cast<UINT>(reinterpret_cast<std::uintptr_t>(param)));
                return 0;
            },
            reinterpret_cast<LPVOID>(static_cast<std::uintptr_t>(codeSortie)), 0, nullptr)) {
        CloseHandle(chien);
    }
    void (*quitte)(int, const void*) = nullptr;
    if (BindMethod(FindClass("UnityEngine", "Application"), "Quit", 1, quitte)) {
        Log(idleTimer.HadAccounts() ? "host=last_window_closed" : "host=no_account_received");
        quitte(static_cast<int>(codeSortie), nullptr);
    } else {
        TerminateProcess(GetCurrentProcess(), codeSortie);
    }
}

void SignaleFermetureHoteUnityNeutre(int) {}
int ReadRequestedAccountRevision() { return 0; }

bool LieApiComptes(HMODULE game) {
    return Resolve(game, "il2cpp_string_chars", il2cppStringChars);
}

int CompteDuBus(void* bus) {
    if (!bus) return -1;
    bool uneSecondairePubliee = false;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        const auto* secondaire = sessionsPubliees[s].load(std::memory_order_acquire);
        if (secondaire) {
            uneSecondairePubliee = true;
            if (bus == secondaire->bus) return s;
        }
    }
    AcquireSRWLockExclusive(&verrouBusPrimaire);
    if (!referenceBusPrimaire && !uneSecondairePubliee) referenceBusPrimaire = vueApi.keep(bus, false);
    const bool primaire = referenceBusPrimaire && vueApi.target(referenceBusPrimaire) == bus;
    ReleaseSRWLockExclusive(&verrouBusPrimaire);
    return primaire ? 0 : -1;
}

bool LoadAddedAccountProfile(int, const AddedAccountLaunch&) { return false; }
bool ChargeContextesComptes() { contextesComptesDemandes = false; return true; }
bool ReadPendingAccounts(std::uint16_t&, AddedAccountLaunch*) { return false; }
bool PrepareReseauSecondaire() { return true; }
void OnSessionSlotClosed(int) {}
void* ConfigurationEnCache(void*) { return nullptr; }
void RattacheReseauChat(void*, int) {}

void AppelUrlVideoPartagee(void* composant, void* url, const void* original, const void* methode) {
    reinterpret_cast<void (*)(void*, void*, const void*)>(original)(composant, url, methode);
}

std::uintptr_t AppelHttpCompte(void* argument, std::uintptr_t suivant, void*, AppelSession appel,
                               const void* original, const void* methode, void* troisieme) {
    if (appel == AppelSession::ConstruitHandlerEub) {
        reinterpret_cast<void (*)(void*, void*, void*, const void*)>(original)(
            argument, reinterpret_cast<void*>(suivant), troisieme, methode);
        return 0;
    }
    if (appel == AppelSession::ConstruitAccountApiEou) {
        reinterpret_cast<void (*)(void*, void*, const void*)>(original)(
            argument, reinterpret_cast<void*>(suivant), methode);
        return 0;
    }
    reinterpret_cast<void (*)(void*, const void*)>(original)(argument, methode);
    return 0;
}

std::uintptr_t AppelRequeteWebPartagee(void* url, const void* original, const void* methode) {
    return reinterpret_cast<std::uintptr_t (*)(void*, const void*)>(original)(url, methode);
}

std::uintptr_t AppelConfiguration(void* argument, void*, AppelSession,
                                  const void* original, const void* methode) {
    return reinterpret_cast<std::uintptr_t (*)(void*, const void*)>(original)(argument, methode);
}

std::uintptr_t AppelCompte(void* argument, std::uintptr_t suivant, void*, AppelSession appel,
                           const void* original, const void* methode, void* troisieme) {
    if (appel == AppelSession::IdentifiantCompte || appel == AppelSession::IdentifiantChatCompte) {
        return reinterpret_cast<std::uintptr_t (*)(const void*)>(original)(methode);
    }
    void* cible = reinterpret_cast<void*>(suivant);
    if (appel == AppelSession::ConnexionJeuCompte) {
        return reinterpret_cast<std::uintptr_t (*)(void*, void*, const void*)>(original)(argument, cible, methode);
    }
    return reinterpret_cast<std::uintptr_t (*)(void*, void*, void*, const void*)>(original)(argument, cible, troisieme, methode);
}

} // namespace shared_engine

// Internal callbacks are outside the version.dll export table.
extern "C" void SharedEngineStart(HMODULE game, shared_engine::OptionsSecondaires* options) {
    shared_engine::standalone::RefreshCrashFilter();
    shared_engine::SafeStart(game, options);
}

extern "C" void SharedEngineTick(void* compositor) {
    shared_engine::SafeTick(compositor);
}

extern "C" std::uintptr_t SharedEngineScopedCall(
    void* argument, std::uintptr_t suivant, void* proprietaire, unsigned appel,
    const void* original, const void* methode, void* progression) {
    return shared_engine::SafeScopedCall(argument, suivant, proprietaire, appel, original, methode, progression);
}
