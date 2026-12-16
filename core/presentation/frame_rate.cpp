#include "view_state.h"
#include "frame_rate_policy.h"
#include "win32_view.h"
#include "audio/audio_fmod.h"
#include <cstdio>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

void RecordPresentedFrames(int slot, bool foreground, std::uint64_t count) {
    auto& view = vues[slot];
    if (view.frameSample.Complete() && (!foreground || view.foregroundSample.Complete())) return;
    LARGE_INTEGER now{};
    if (!QueryPerformanceCounter(&now)) return;
    char message[128]{};
    if (const auto fps = view.frameSample.Observe(count, now.QuadPart, view.frequenceCompteur)) {
        _snprintf_s(message, sizeof(message), _TRUNCATE, "view=fps_sample session=%c fps=%u",
                    LettreSession(slot), *fps);
        LogVerbose(message);
    }
    if (!foreground) return;
    if (const auto fps = view.foregroundSample.Observe(count, now.QuadPart, view.frequenceCompteur)) {
        _snprintf_s(message, sizeof(message), _TRUNCATE,
                    "view=foreground_fps session=%c fps=%u target=%d vsync=%d",
                    LettreSession(slot), *fps, vueApi.cadenceCible(nullptr), vueApi.vsyncActuel(nullptr));
        LogVerbose(message);
    }
}

namespace {
int cadenceArrierePlanCible = 0;
} // namespace

bool EstCadenceHorsFocusActive() {
    return cadenceArrierePlanCible != 0;
}

void MaintientCadencePremierPlan(int focus, bool allowUnfocusedCap, bool hasVisibleView) {
    static FrameRatePolicy policy;
    static bool journaliseCadenceLeveeUnity = false;
    const ULONGLONG maintenantMs = GetTickCount64();
    SynchroniseAudioFocus(focus, maintenantMs);
    // Concurrent sessions can exceed DOTween's default capacity of 200 during loading.
    static bool dotweenDimensionne = false;
    if (!dotweenDimensionne && vueApi.fixeCapaciteDotween) {
        dotweenDimensionne = true;
        vueApi.fixeCapaciteDotween(1000, 125, nullptr);
    }
    // Avoid resolving managed stacks for routine logs. Keep traces for errors, asserts and exceptions.
    static bool stackTraceLogConfigure = false;
    if (!stackTraceLogConfigure && vueApi.fixeStackTraceLog) {
        stackTraceLogConfigure = true;
        constexpr int LOG_TYPE_WARNING = 2;
        constexpr int LOG_TYPE_LOG = 3;
        constexpr int STACK_TRACE_NONE = 0;
        vueApi.fixeStackTraceLog(LOG_TYPE_LOG, STACK_TRACE_NONE, nullptr);
        vueApi.fixeStackTraceLog(LOG_TYPE_WARNING, STACK_TRACE_NONE, nullptr);
        LogVerbose("runtime=log_stacktrace_disabled");
    }
    // Limit main-thread work during concurrent map loads (1 ms uploads, BelowNormal loading priority).
    static ULONGLONG dernierBudgetChargementMs = 0;
    if (dernierBudgetChargementMs == 0 || (maintenantMs - dernierBudgetChargementMs) >= 1000) {
        dernierBudgetChargementMs = maintenantMs;
        if (vueApi.fixeTrancheUpload) vueApi.fixeTrancheUpload(1, nullptr);
        if (vueApi.fixePrioriteChargement) vueApi.fixePrioriteChargement(1, nullptr);
    }
    // Quality changes can disable streaming again.
    static ULONGLONG dernierControleMipmapsMs = 0;
    static bool journaliseStreamingMipmaps = false;
    if (vueApi.litStreamingMipmapsActif && vueApi.fixeStreamingMipmapsActif
        && vueApi.fixeStreamingMipmapsBudget && vueApi.fixeStreamingMipmapsReductionMax
        && (dernierControleMipmapsMs == 0 || (maintenantMs - dernierControleMipmapsMs) >= 5000)) {
        dernierControleMipmapsMs = maintenantMs;
        const auto decision = SelectHighQualityMipmapStreaming(vueApi.litStreamingMipmapsActif(nullptr));
        if (decision.apply) {
            vueApi.fixeStreamingMipmapsActif(decision.active, nullptr);
            vueApi.fixeStreamingMipmapsReductionMax(decision.maxLevelReduction, nullptr);
            vueApi.fixeStreamingMipmapsBudget(decision.budgetMb, nullptr);
            if (!journaliseStreamingMipmaps) {
                journaliseStreamingMipmaps = true;
                LogVerbose("textures=mipmap_streaming_enabled budget_mb=512 max_reduction=1");
            }
        }
    }
    const int cadenceActuelle = vueApi.cadenceCible(nullptr);
    if (cadenceArrierePlanCible == 0) {
        policy.Observe(cadenceActuelle);
    }
    if (focus == 0) {
        if (cadenceArrierePlanCible != 0) {
            const int cible = cadenceActiveUnityConnue ? cadenceActiveUnity : policy.Initial().value_or(-1);
            cadenceArrierePlanCible = 0;
            if (cible != 0 && cible != cadenceActuelle) {
                vueApi.fixeCadenceCible(cible, nullptr);
            }
        } else if (FrameRatePolicy::CanLearn(cadenceActuelle)) {
            cadenceActiveUnity = cadenceActuelle;
            cadenceActiveUnityConnue = true;
        }
    } else if (EstSessionSecondaire(focus)) {
        auto& v = vues[focus];
        const bool switched = focus != dernierFocusCadence || cadenceArrierePlanCible != 0;
        cadenceArrierePlanCible = 0;
        const auto decision = policy.Select(cadenceActuelle, switched,
            v.cadenceActiveConnue ? std::optional<int>{v.cadenceActive} : std::nullopt,
            cadenceActiveUnityConnue ? std::optional<int>{cadenceActiveUnity} : std::nullopt);
        v.cadenceActive = decision.remembered;
        v.cadenceActiveConnue = true;
        if (decision.updateActive) {
            cadenceActiveUnity = decision.remembered;
            cadenceActiveUnityConnue = true;
        }
        if (decision.apply) {
            vueApi.fixeCadenceCible(decision.remembered, nullptr);
            if (!switched && !journaliseCadenceLeveeUnity) {
                journaliseCadenceLeveeUnity = true;
                LogVerbose("view=background_fps_cap_lifted");
            }
        }
    } else if (allowUnfocusedCap) {
        const auto activePreference = cadenceActiveUnityConnue
            ? std::optional<int>{cadenceActiveUnity} : policy.Initial();
        const auto bg = SelectUnfocusedFrameRate(
            cadenceActuelle, hasVisibleView, cadenceArrierePlanCible, activePreference);
        if (bg.apply) {
            vueApi.fixeCadenceCible(bg.target, nullptr);
            cadenceArrierePlanCible = bg.target;
        }
    }
    dernierFocusCadence = focus;
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
