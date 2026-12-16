#include "audio_bindings.h"
#include "audio_playback.h"
#include "audio_event_history.h"
#include "audio_fmod.h"
#include "audio_focus_policy.h"
#include "sessions/options_state.h"
#include "sessions/session_state.h"
#include "sessions/ui_state.h"
#include "host/host_hooks.h"
#include "presentation/view_api.h"
#include "presentation/window_visibility.h"
#include "world/world_state.h"
#include <cstdio>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

using namespace audio;

namespace {

struct AudioTrackRequest {
    void* guidHandle = nullptr;
    bool known = false;
};

struct AudioSessionState {
    void* serviceHandle = nullptr;
    AudioTrackRequest music;
    AudioTrackRequest ambience;
};

// Audio callbacks and retained references are owned by the Unity main thread.
constexpr int audioManagerInitialized = 2;
std::array<AudioSessionState, MAX_SESSIONS> audioSessions{};
AudioFocusPolicy audioFocus;
AudioEventHistory audioEvents;
std::atomic<bool> audioAutoMutePreferenceChanged{false};
void* observedMenuMusicGuid = nullptr;
bool inAudioMenuStateMachine = false;
bool audioSecondaryInitObserved = false;
bool audioFocusSwitchObserve = false;
bool audioContinuousSwitchObserved = false;
bool audioFocusStateObserved = false;
bool audioVolumeGlobalObserve = false;
bool audioMasterSnapshotNeutralized = false;
bool audioAnimatedSoundRerouteObserved = false;
bool audioEngineShutdownActive = false;

void ResetAudioSession(AudioSessionState& session) {
    ReleaseAudioHandle(session.serviceHandle);
    ReleaseAudioHandle(session.music.guidHandle);
    ReleaseAudioHandle(session.ambience.guidHandle);
    session = {};
}

bool AudioManagerReady() {
    return audioApiReady && audioApi.getStatus && audioApi.getStatus(nullptr) == audioManagerInitialized;
}

void RestoreMixer() {
    if (audioApi.mute) audioApi.mute(false, nullptr);
    if (audioApi.pause) audioApi.pause(false, nullptr);
}

void RegisterEznSession(void* service, int s) {
    if (audioEngineShutdownActive || !service || !IsValidSession(s)) return;
    auto& handle = audioSessions[s].serviceHandle;
    if (AudioHandleTarget(handle) == service) return;
    ReleaseAudioHandle(handle);
    handle = viewApi.keepWeak(service, false);
}

void* ReadPlaylistGuid(void* playlistSet, void* subPlaylistField) {
    if (!playlistSet || !subPlaylistField || !audioApi.playlistGuidField) return nullptr;
    void* pl = nullptr;
    api.fieldGetValue(playlistSet, subPlaylistField, &pl);
    if (!pl) return nullptr;
    void* guid = nullptr;
    api.fieldGetValue(pl, audioApi.playlistGuidField, &guid);
    return guid;
}

void RecordDesiredAudioGuid(int s, void* guid, bool isAmbience) {
    if (!IsValidSession(s) || !IsNonEmptyAudioString(guid)) return;
    auto& requested = isAmbience ? audioSessions[s].ambience : audioSessions[s].music;
    requested.known = true;
    if (AudioHandleTarget(requested.guidHandle) == guid) return;
    ReleaseAudioHandle(requested.guidHandle);
    requested.guidHandle = viewApi.keep(guid, false);
}

bool IsEznSessionInGame(void* ezn, int s = UNKNOWN_SESSION) {
    if (IsSecondarySession(s) && (worlds[s].created || worlds[s].show)) return true;
    if (!ezn || !audioApi.eznPlaylistField) return false;
    void* playlist = nullptr;
    api.fieldGetValue(ezn, audioApi.eznPlaylistField, &playlist);
    return playlist != nullptr;
}

int SessionAudioActive() {
    const int focus = ForegroundWindowSession();
    const bool neutralHost = IsNeutralUnityHost();
    if (IsSecondarySession(focus) || (focus == 0 && !neutralHost)) return focus;
    const int prevItem = audioFocus.PlaylistSession().value_or(UNKNOWN_SESSION);
    if (IsSecondarySession(prevItem)) return prevItem;
    return neutralHost ? UNKNOWN_SESSION : 0;
}


bool IsAudioSessionActive(int s) {
    if (IsNeutralUnityHost() && s == 0) return false;
    if (!IsSecondaryWorldActive()) return true;
    const int active = SessionAudioActive();
    return IsValidSession(active) && s == active;
}

} // namespace


void SyncAudioFocus(int focus, std::uint64_t nowMs) {
    if (GetCurrentThreadId() != mainThread || audioEngineShutdownActive || !audioApi.mute || !AudioManagerReady()) return;

    const bool internalFocus = IsSecondarySession(focus) || (focus == 0 && !IsNeutralUnityHost());
    if (audioAutoMutePreferenceChanged.load(std::memory_order_acquire)
        && audioAutoMutePreferenceChanged.exchange(false, std::memory_order_acq_rel)) {
        audioFocus.InvalidateInactivePreference();
    }
    const auto action = audioFocus.UpdateMixer(internalFocus ? std::optional{focus} : std::nullopt, nowMs);
    if (action == MixerFocusAction::RestoreForeground) {
        RestoreMixer();
    } else if (action == MixerFocusAction::ApplyInactivePreference) {
        audioApi.mute(audioApi.getAutoMute && audioApi.getAutoMute(nullptr), nullptr);
    }

    // Menu music can outlive character selection when the focused session enters the game.
    if (internalFocus && MusicPlaying() && observedMenuMusicGuid) {
        auto& music = audioSessions[focus].music;
        void* activeEzn = AudioHandleTarget(audioSessions[focus].serviceHandle);
        void* activeGuid = ActiveMusicGuid();
        void* guidMenu = viewApi.target(observedMenuMusicGuid);
        if (activeEzn && activeGuid && guidMenu && AudioStringsEqual(activeGuid, guidMenu)
            && IsEznSessionInGame(activeEzn, focus)) {
            const auto prevVal = EnterVisualContext(focus);
            __try {
                void* activePlaylist = nullptr;
                if (audioApi.eznPlaylistField) {
                    api.fieldGetValue(activeEzn, audioApi.eznPlaylistField, &activePlaylist);
                }
                void* guidPl = ReadPlaylistGuid(activePlaylist, audioApi.playlistMusicField);
                void* targetGuid = IsNonEmptyAudioString(guidPl) ? guidPl : nullptr;
                if (AudioStringsEqual(AudioHandleTarget(music.guidHandle), guidMenu)) {
                    ReleaseAudioHandle(music.guidHandle);
                    music.known = false;
                }
                if (targetGuid) RecordDesiredAudioGuid(focus, targetGuid, false);
                ApplyActiveFmodTrack(activeEzn, targetGuid, false);
            } __finally {
                LeaveVisualContext(prevVal);
            }
        }
    }

    if (internalFocus && audioFocus.SelectPlaylist(focus, nowMs)) {
        auto& session = audioSessions[focus];
        void* newEzn = AudioHandleTarget(session.serviceHandle);

        if (newEzn) {
            const auto prevVal = EnterVisualContext(focus);
            __try {
                if (audioApi.applyEznVolumes) {
                    audioApi.applyEznVolumes(newEzn, nullptr);
                }

                void* newPlaylist = nullptr;
                if (audioApi.eznPlaylistField) {
                    api.fieldGetValue(newEzn, audioApi.eznPlaylistField, &newPlaylist);
                }

                const bool newInGame = IsEznSessionInGame(newEzn, focus);
                void* guidMenu = observedMenuMusicGuid ? viewApi.target(observedMenuMusicGuid) : nullptr;
                void* activeGuid = ActiveMusicGuid();
                void* targetMusicGuid = session.music.known
                    ? AudioHandleTarget(session.music.guidHandle)
                    : ReadPlaylistGuid(newPlaylist, audioApi.playlistMusicField);

                // A cached menu GUID may survive the transition into the game.
                if (newInGame && guidMenu != nullptr && AudioStringsEqual(targetMusicGuid, guidMenu)) {
                    if (AudioStringsEqual(AudioHandleTarget(session.music.guidHandle), guidMenu)) {
                        ReleaseAudioHandle(session.music.guidHandle);
                        session.music.known = false;
                    }
                    void* guidPl = ReadPlaylistGuid(newPlaylist, audioApi.playlistMusicField);
                    targetMusicGuid = IsNonEmptyAudioString(guidPl) ? guidPl : nullptr;
                    if (targetMusicGuid) RecordDesiredAudioGuid(focus, targetMusicGuid, false);
                }

                void* targetAmbGuid = session.ambience.known
                    ? AudioHandleTarget(session.ambience.guidHandle)
                    : ReadPlaylistGuid(newPlaylist, audioApi.playlistAmbienceField);

                bool changedTrack = false;
                bool keptTrack = false;

                if (HasTrackPlayer()) {
                    // Keep the current track while the new session waits for its own music GUID.
                    const bool activeIsMenu = (MusicPlaying() && guidMenu != nullptr
                        && AudioStringsEqual(activeGuid, guidMenu));
                    if (IsNonEmptyAudioString(targetMusicGuid)) {
                        if (ApplyActiveFmodTrack(newEzn, targetMusicGuid, false)) changedTrack = true;
                        else if (MusicPlaying()) keptTrack = true;
                    } else if (newInGame && activeIsMenu) {
                        if (ApplyActiveFmodTrack(newEzn, nullptr, false)) changedTrack = true;
                    } else if (MusicPlaying()) {
                        keptTrack = true;
                    }

                    if (IsNonEmptyAudioString(targetAmbGuid)) {
                        if (ApplyActiveFmodTrack(newEzn, targetAmbGuid, true)) changedTrack = true;
                        else if (AmbiencePlaying()) keptTrack = true;
                    } else if (AmbiencePlaying()) {
                        keptTrack = true;
                    }
                } else if (newPlaylist && audioApi.applyEznPlaylist) {
                    // isFight is false for exploration.
                    audioApi.applyEznPlaylist(newEzn, newPlaylist, false, nullptr);
                    changedTrack = true;
                }

                if (changedTrack && !audioFocusSwitchObserve) {
                    audioFocusSwitchObserve = true;
                    LogVerbose("audio=focus_music_switch");
                } else if (!changedTrack && keptTrack && !audioContinuousSwitchObserved) {
                    audioContinuousSwitchObserved = true;
                    LogVerbose("audio=focus_music_continued");
                }

                if (!audioFocusStateObserved) {
                    audioFocusStateObserved = true;
                    std::uint8_t fmodMute = 0;
                    const bool readMute = audioApi.tryGetMute && audioApi.tryGetMute(&fmodMute, nullptr);
                    std::uint8_t dguo = 0;
                    if (audioApi.eznDguoField) {
                        api.fieldGetValue(newEzn, audioApi.eznDguoField, &dguo);
                    }
                    char msg[160]{};
                    _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                                "audio=focus_state session=%c status=%d fmod_mute=%d active=%u",
                                SessionLetter(focus), audioApi.getStatus(nullptr),
                                readMute ? static_cast<int>(fmodMute != 0) : -1,
                                static_cast<unsigned>(dguo));
                    LogVerbose(msg);
                }
            } __finally {
                LeaveVisualContext(prevVal);
            }
        }
    }
}


void ReapplySessionAudioVolumes(int s) {
    if (GetCurrentThreadId() != mainThread || audioEngineShutdownActive || !IsValidSession(s)
        || !AudioManagerReady() || !BringSecondaryWindowToFront()) {
        return;
    }
    RestoreMixer();
    if (!audioApi.applyEznVolumes) return;
    if (void* service = AudioHandleTarget(audioSessions[s].serviceHandle)) {
        const auto prevVal = EnterVisualContext(s);
        __try {
            audioApi.applyEznVolumes(service, nullptr);
        } __finally {
            LeaveVisualContext(prevVal);
        }
    }
}


void MuteClosedSessionAudio(int s) {
    if (GetCurrentThreadId() != mainThread || !IsValidSession(s)) return;
    auto& session = audioSessions[s];
    if (audioApiReady) {
        if (void* targetEzn = AudioHandleTarget(session.serviceHandle)) {
            const auto prevVal = EnterVisualContext(s);
            __try {
                if (audioApi.eznAmbienceField) {
                    std::uint64_t zero = 0;
                    bootstrapApi.writeField(targetEzn, audioApi.eznAmbienceField, &zero);
                }
                if (audioApi.eznMusicField) {
                    std::uint64_t zero = 0;
                    bootstrapApi.writeField(targetEzn, audioApi.eznMusicField, &zero);
                }
                if (audioApi.eznMusicGuidField) {
                    bootstrapApi.writeRefField(targetEzn, audioApi.eznMusicGuidField, nullptr);
                }
                if (audioApi.eznAmbienceGuidField) {
                    bootstrapApi.writeRefField(targetEzn, audioApi.eznAmbienceGuidField, nullptr);
                }
                if (audioApi.stopEznPositionalSounds) {
                    audioApi.stopEznPositionalSounds(targetEzn, nullptr);
                }
            } __finally {
                LeaveVisualContext(prevVal);
            }
        }
    }
    ResetAudioSession(session);
    audioEvents.ForgetSession(s, viewApi.release);
    audioFocus.ForgetSession(s);
}


void ReleaseSessionAudioService(int s) {
    if (GetCurrentThreadId() == mainThread && IsValidSession(s)) {
        ReleaseAudioHandle(audioSessions[s].serviceHandle);
    }
}


void MuteEngineShutdownAudio() {
    if (GetCurrentThreadId() != mainThread || audioEngineShutdownActive) return;
    audioEngineShutdownActive = true;
    StopActiveTracks();
    ReleaseAudioHandle(observedMenuMusicGuid);
    audioEvents.Clear(viewApi.release);
    for (auto& session : audioSessions) ResetAudioSession(session);
    if (AudioManagerReady()) {
        if (audioApi.mute) audioApi.mute(true, nullptr);
        if (audioApi.pause) audioApi.pause(true, nullptr);
    }
}


std::uintptr_t HandleInitAudioManager(void* settings, void* runtimeSettings,
                                     const void* original, const void* methodInfo) {
    // AudioManager initializes once per process. A second call throws and aborts the
    // session's coroutine. An empty enumerator lets it complete without reinitializing FMOD.
    if (GetCurrentThreadId() == mainThread && audioApiReady && audioApi.getStatus
        && audioApi.getStatus(nullptr) != 0) {
        void* emptyArray = audioApi.emptyArrayHandle ? viewApi.target(audioApi.emptyArrayHandle) : nullptr;
        if (emptyArray && audioApi.arrayGetEnumerator) {
            void* enumerator = audioApi.arrayGetEnumerator(emptyArray, nullptr);
            if (enumerator) {
                if (!audioSecondaryInitObserved) {
                    audioSecondaryInitObserved = true;
                    LogVerbose("audio=manager_shared");
                }
                return reinterpret_cast<std::uintptr_t>(enumerator);
            }
        }
    }
    return reinterpret_cast<std::uintptr_t (*)(void*, void*, const void*)>(original)(settings, runtimeSettings, methodInfo);
}


void HandleAudioInitStateMachineEzn(void* stateMachine, const void* original, const void* methodInfo) {
    int s = UNKNOWN_SESSION;
    if (GetCurrentThreadId() == mainThread && stateMachine) {
        void* service = nullptr;
        std::memcpy(&service, static_cast<const char*>(stateMachine) + 0x18, sizeof(service));
        s = SessionFromEzn(service);
        RegisterEznSession(service, s);
    }
    const auto prevVal = EnterVisualContext(s);
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(stateMachine, methodInfo);
    } __finally {
        LeaveVisualContext(prevVal);
    }
}


void HandleAudioMenuStateMachineEzn(void* stateMachine, const void* original, const void* methodInfo) {
    int s = UNKNOWN_SESSION;
    void* service = nullptr;
    if (GetCurrentThreadId() == mainThread && stateMachine) {
        std::memcpy(&service, static_cast<const char*>(stateMachine) + 0x10, sizeof(service));
        s = SessionFromEzn(service);
        RegisterEznSession(service, s);
        if (IsNeutralUnityHost() && s == 0) return;
        // PlayMenuWhenDoneInit can finish after the session has entered the game.
        if (IsEznSessionInGame(service, s)) return;
    }
    const auto prevVal = EnterVisualContext(s);
    const bool prevMenu = inAudioMenuStateMachine;
    inAudioMenuStateMachine = true;
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(stateMachine, methodInfo);
    } __finally {
        inAudioMenuStateMachine = prevMenu;
        LeaveVisualContext(prevVal);
    }
}


void HandleAudioInitStateMachineEzn10(void* stateMachine, const void* original, const void* methodInfo) {
    int s = UNKNOWN_SESSION;
    if (GetCurrentThreadId() == mainThread && stateMachine) {
        void* service = nullptr;
        std::memcpy(&service, static_cast<const char*>(stateMachine) + 0x10, sizeof(service));
        s = SessionFromEzn(service);
        RegisterEznSession(service, s);
    }
    const auto prevVal = EnterVisualContext(s);
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(stateMachine, methodInfo);
    } __finally {
        LeaveVisualContext(prevVal);
    }
}


void HandleAudioAppPause(void* source, bool isPaused, const void* original, const void* methodInfo) {
    if (GetCurrentThreadId() == mainThread && isPaused && (IsNeutralUnityHost() || IsSecondaryWorldActive() || BringSecondaryWindowToFront())) {
        return;
    }
    reinterpret_cast<void (*)(void*, bool, const void*)>(original)(source, isPaused, methodInfo);
}


void HandleAudioAppFocus(void* source, bool hasFocus, const void* original, const void* methodInfo) {
    if (GetCurrentThreadId() == mainThread && !hasFocus && (IsNeutralUnityHost() || IsSecondaryWorldActive() || BringSecondaryWindowToFront())) {
        static bool log = false;
        if (!log) {
            log = true;
            LogVerbose("audio=focus_mute_ignored");
        }
        return;
    }
    reinterpret_cast<void (*)(void*, bool, const void*)>(original)(source, hasFocus, methodInfo);
}


void HandleAudioAutoMuteInactive(bool fieldVal, const void* original, const void* methodInfo) {
    // The hidden host never has focus, so Unity's auto-mute setter would mute every view.
    reinterpret_cast<void (*)(bool, const void*)>(original)(fieldVal, methodInfo);
    audioAutoMutePreferenceChanged.store(true, std::memory_order_release);
    if (GetCurrentThreadId() == mainThread && fieldVal && AudioManagerReady() && audioApi.mute
        && BringSecondaryWindowToFront()) {
        audioApi.mute(false, nullptr);
    }
}


void HandleAudioGlobalVolumeEzn(void* service, void* message, const void* original, const void* methodInfo) {
    int s = UNKNOWN_SESSION;
    if (GetCurrentThreadId() == mainThread && service) {
        s = SessionFromEzn(service);
        RegisterEznSession(service, s);
        if (IsNeutralUnityHost() && s == 0) return;
    }
    const auto prevVal = EnterVisualContext(s);
    __try {
        reinterpret_cast<void (*)(void*, void*, const void*)>(original)(service, message, methodInfo);
        if (GetCurrentThreadId() == mainThread && IsSecondarySession(s) && !audioVolumeGlobalObserve) {
            audioVolumeGlobalObserve = true;
            int muteVal = -1;
            int volVal = -1;
            if (message && optionsStateApiReady && optionsStateApi.sliderMuteField && optionsStateApi.sliderValueField) {
                void* slider = nullptr;
                std::memcpy(&slider, static_cast<const char*>(message) + 0x18, sizeof(slider));
                if (slider) {
                    std::uint8_t m = 0;
                    std::int32_t v = 0;
                    api.fieldGetValue(slider, optionsStateApi.sliderMuteField, &m);
                    api.fieldGetValue(slider, optionsStateApi.sliderValueField, &v);
                    muteVal = m ? 1 : 0;
                    volVal = v;
                }
            }
            std::uint8_t fmodMute = 0;
            const bool readMute = audioApiReady && audioApi.tryGetMute && audioApi.tryGetMute(&fmodMute, nullptr);
            char msg[160]{};
            _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                        "audio=global_volume_applied session=%c mute=%d val=%d fmod_mute=%d",
                        SessionLetter(s), muteVal, volVal,
                        readMute ? static_cast<int>(fmodMute != 0) : -1);
            LogVerbose(msg);
        }
    } __finally {
        LeaveVisualContext(prevVal);
    }
}


void HandleAudioMasterEyo(void* service, const void* original, const void* methodInfo) {
    // FMOD's master snapshot affects the entire process. Losing the local audio
    // election to the hidden host would silence every session.
    if (GetCurrentThreadId() == mainThread && service && (IsNeutralUnityHost() || IsSecondaryWorldActive())) {
        const std::uint8_t trueVal = 1;
        if (audioApiReady && audioApi.eyoIsMasterField && bootstrapApiReady) {
            bootstrapApi.writeField(service, audioApi.eyoIsMasterField, const_cast<std::uint8_t*>(&trueVal));
        } else {
            std::memcpy(static_cast<char*>(service) + 0x50, &trueVal, sizeof(trueVal));
        }
        if (!audioMasterSnapshotNeutralized) {
            audioMasterSnapshotNeutralized = true;
            LogVerbose("audio=master_snapshot_neutralized");
        }
        return;
    }
    reinterpret_cast<void (*)(void*, const void*)>(original)(service, methodInfo);
}


void HandleApplyAudioVolumesEzn(void* service, const void* original, const void* methodInfo) {
    int s = UNKNOWN_SESSION;
    if (GetCurrentThreadId() == mainThread && service) {
        s = SessionFromEzn(service);
        RegisterEznSession(service, s);
        if (IsNeutralUnityHost() && s == 0) return;
    }
    const auto prevVal = EnterVisualContext(s);
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(service, methodInfo);
    } __finally {
        LeaveVisualContext(prevVal);
    }
}


void HandlePlayAudioMusicEzn(void* service, void* guid, bool isAmbience, const void* original, const void* methodInfo) {
    if (GetCurrentThreadId() == mainThread) {
        if (audioEngineShutdownActive) return;
        if (service) {
            const int s = SessionFromEzn(service);
            RegisterEznSession(service, s);
            if (IsValidSession(s)) {
                if (IsNonEmptyAudioString(guid)) {
                    RecordDesiredAudioGuid(s, guid, isAmbience);
                }
                if (!IsAudioSessionActive(s)) {
                    void* guidField = isAmbience ? audioApi.eznAmbienceGuidField : audioApi.eznMusicGuidField;
                    if (IsNonEmptyAudioString(guid) && guidField) {
                        bootstrapApi.writeRefField(service, guidField, guid);
                    }
                    return;
                }
            }
        }
    }
    reinterpret_cast<void (*)(void*, void*, const void*)>(original)(service, guid, methodInfo);
}


void HandlePlayAudioTrackEzn(void* service, void* guid, bool isAmbience, const void* original, const void* methodInfo) {
    if (GetCurrentThreadId() == mainThread) {
        if (audioEngineShutdownActive) return;
        RememberTrackPlayer(isAmbience, original, methodInfo);
        if (service) {
            const int s = SessionFromEzn(service);
            RegisterEznSession(service, s);
            const bool inGame = IsEznSessionInGame(service, s);
            // Learn the menu GUID before gameplay or during PlayMenuWhenDoneInit.
            if (!isAmbience && IsNonEmptyAudioString(guid) && (inAudioMenuStateMachine || !inGame)) {
                UpdateActiveFmodGuid(observedMenuMusicGuid, guid);
            }
            if (inAudioMenuStateMachine && !isAmbience && inGame) {
                return;
            }
            if (IsValidSession(s)) {
                if (IsNonEmptyAudioString(guid)) {
                    RecordDesiredAudioGuid(s, guid, isAmbience);
                }
                if (!IsAudioSessionActive(s)) return;
            }
            ApplyActiveFmodTrack(service, guid, isAmbience);
            return;
        }
    }
    reinterpret_cast<void (*)(void*, void*, const void*)>(original)(service, guid, methodInfo);
}


void HandleAudioMapSoundsEzn(void* service, void* arg, const void* original, const void* methodInfo) {
    if (GetCurrentThreadId() == mainThread && service) {
        const int s = SessionFromEzn(service);
        RegisterEznSession(service, s);
        if (IsValidSession(s) && !IsAudioSessionActive(s)) return;
    }
    reinterpret_cast<void (*)(void*, void*, const void*)>(original)(service, arg, methodInfo);
}


void HandleAudioPositionalSoundsEzn(void* service, void* guid, void* position,
                               const void* original, const void* methodInfo) {
    if (GetCurrentThreadId() == mainThread && service) {
        const int s = SessionFromEzn(service);
        RegisterEznSession(service, s);
        if (IsValidSession(s) && !IsAudioSessionActive(s)) return;
    }
    reinterpret_cast<void (*)(void*, void*, void*, const void*)>(original)(service, guid, position, methodInfo);
}


void HandleSoundEventStateMachineEzn(void* stateMachine, const void* original, const void* methodInfo) {
    int s = UNKNOWN_SESSION;
    if (GetCurrentThreadId() == mainThread && stateMachine) {
        void* service = nullptr;
        std::memcpy(&service, static_cast<const char*>(stateMachine) + 0x20, sizeof(service));
        s = SessionFromEzn(service);
        RegisterEznSession(service, s);
    }
    const auto prevVal = EnterVisualContext(s);
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(stateMachine, methodInfo);
    } __finally {
        LeaveVisualContext(prevVal);
    }
}


void HandleAnimatedSoundStateMachineEzn(void* stateMachine, const void* original, const void* methodInfo) {
    // Animator2D invokes a static delegate outside the view context. Resolve the session
    // from the emitter's scene (+0x38) before assigning the coroutine receiver (+0x20).
    int s = UNKNOWN_SESSION;
    if (GetCurrentThreadId() == mainThread && stateMachine) {
        void* service = nullptr;
        void* emitter = nullptr;
        std::memcpy(&service, static_cast<const char*>(stateMachine) + 0x20, sizeof(service));
        std::memcpy(&emitter, static_cast<const char*>(stateMachine) + 0x38, sizeof(emitter));
        if (emitter && worldApiReady) {
            void* obj = worldApi.componentGameObject(emitter, nullptr);
            if (viewApi.isAlive(obj, nullptr)) {
                const int sEmitter = SessionFromScene(worldApi.objectScene(obj, nullptr));
                if (IsSecondarySession(sEmitter)) {
                    if (void* targetEzn = AudioHandleTarget(audioSessions[sEmitter].serviceHandle)) {
                        if (targetEzn != service) {
                            if (viewCompositionApiReady && viewCompositionApi.writeArrayElement) {
                                viewCompositionApi.writeArrayElement(
                                    stateMachine,
                                    reinterpret_cast<void**>(static_cast<char*>(stateMachine) + 0x20),
                                    targetEzn);
                            } else {
                                std::memcpy(static_cast<char*>(stateMachine) + 0x20, &targetEzn, sizeof(targetEzn));
                            }
                            if (!audioAnimatedSoundRerouteObserved) {
                                audioAnimatedSoundRerouteObserved = true;
                                LogVerbose("audio=animated_sound_rerouted");
                            }
                        }
                        s = sEmitter;
                    }
                } else if (sEmitter == 0) {
                    s = 0;
                }
            }
        }
        if (!IsValidSession(s)) {
            s = SessionFromEzn(service);
            RegisterEznSession(service, s);
        }
    }
    const auto prevVal = EnterVisualContext(s);
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(stateMachine, methodInfo);
    } __finally {
        LeaveVisualContext(prevVal);
    }
}


std::uintptr_t HandlePlaySoundEventBbsz(void* guid, void* transform, void* outEvent, void* stateMachine,
                                     const void* original, const void* methodInfo) {
    if (GetCurrentThreadId() == mainThread && stateMachine) {
        void* service = nullptr;
        // PlaySoundEventInstance stores the source at +0x28 (1 for PlaySound, 0 for
        // RequestAnimatedSound) and the independent playWhenUnfocused flag at +0x29.
        std::uint8_t playWhenUnfocused = 0;
        std::memcpy(&service, static_cast<const char*>(stateMachine) + 0x20, sizeof(service));
        std::memcpy(&playWhenUnfocused, static_cast<const char*>(stateMachine) + 0x29, sizeof(playWhenUnfocused));
        int s = SessionFromEzn(service);
        if (!IsValidSession(s)) s = visualSession;
        const bool isActive = IsAudioSessionActive(s);
        const bool sharedFlag = IsSecondaryWorldActive() && IsValidSession(s);
        const bool blocked = audioEngineShutdownActive || (IsNeutralUnityHost() && s == 0)
            || (sharedFlag && !isActive && playWhenUnfocused == 0);
        if (blocked) {
            if (outEvent) {
                std::uint64_t zero = 0;
                std::memcpy(outEvent, &zero, sizeof(zero));
            }
            return 0;
        }

        // A focus switch can replay alerts already heard in another window.
        if (sharedFlag && IsNonEmptyAudioString(guid)) {
            const ULONGLONG nowTick = GetTickCount64();
            const auto windowMs = audioFocus.DuplicateWindowMs(isActive, nowTick);
            if (windowMs != 0 && audioEvents.SuppressDuplicate(s, nowTick, windowMs, [guid](void* handle) {
                    return AudioStringsEqual(viewApi.target(handle), guid);
                })) {
                static bool duplicateFilterObserved = false;
                if (!duplicateFilterObserved) {
                    duplicateFilterObserved = true;
                    LogVerbose("audio=duplicate_sound_filtered");
                }
                if (outEvent) {
                    std::uint64_t zero = 0;
                    std::memcpy(outEvent, &zero, sizeof(zero));
                }
                return 0;
            }
            if (void* evicted = audioEvents.Remember(s, nowTick, viewApi.keep(guid, false))) {
                viewApi.release(evicted);
            }
        }
    }
    return reinterpret_cast<bool (*)(void*, void*, void*, const void*)>(original)(guid, transform, outEvent, methodInfo);
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
