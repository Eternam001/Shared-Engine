#include "audio/audio_fmod.h"
#include "audio/audio_bindings.h"
#include "sessions/ui_state.h"
#include "host/host_hooks.h"
#include "presentation/view_api.h"
#include "presentation/window_visibility.h"
#include "world/world_state.h"
#include "test_check.h"

#include <thread>

namespace {

struct FakeMixer {
    int status = 0;
    bool autoMute = false;
    bool muted = false;
    bool paused = false;
    unsigned preferenceReads = 0;
    unsigned muteCalls = 0;
    unsigned pauseCalls = 0;
} mixer;

struct FakeAudioService {
    int slot;
    unsigned retains = 0;
    unsigned releases = 0;
    unsigned volumeUpdates = 0;
    unsigned stoppedSounds = 0;
    unsigned mapSounds = 0;
};

int foreground = shared_engine::UNKNOWN_SESSION;
int busField = 0;

int GetStatus(const void*) { return mixer.status; }
bool GetAutoMute(const void*) { ++mixer.preferenceReads; return mixer.autoMute; }
void SetAutoMute(bool mute, const void*) { mixer.autoMute = mute; }
bool Mute(bool mute, const void*) { ++mixer.muteCalls; mixer.muted = mute; return true; }
void Pause(bool pause, const void*) { ++mixer.pauseCalls; mixer.paused = pause; }

void ReadServiceBus(void* service, void* field, void* value) {
    CHECK(field == &busField);
    *static_cast<void**>(value) = service;
}

void* RetainService(void* service, bool) {
    ++static_cast<FakeAudioService*>(service)->retains;
    return service;
}

void ReleaseService(void* service) {
    ++static_cast<FakeAudioService*>(service)->releases;
}

void UpdateVolumes(void* service, const void*) {
    auto& audioService = *static_cast<FakeAudioService*>(service);
    CHECK(shared_engine::visualSession == audioService.slot);
    ++audioService.volumeUpdates;
}

void StopMapSounds(void* service, const void*) {
    auto& audioService = *static_cast<FakeAudioService*>(service);
    CHECK(shared_engine::visualSession == audioService.slot);
    ++audioService.stoppedSounds;
}

void PlayMapSound(void* service, void*, const void*) {
    ++static_cast<FakeAudioService*>(service)->mapSounds;
}

} // namespace

namespace shared_engine {

// Test doubles for the presentation and runtime services used by the audio module.
void Log(const char*) {}
bool IsNeutralUnityHost() { return true; }
int ForegroundWindowSession() { return foreground; }
bool BringSecondaryWindowToFront() { return IsSecondarySession(foreground); }
int SessionFromVisualBus(void* bus) { return static_cast<FakeAudioService*>(bus)->slot; }
int SessionFromScene(UnityScene) { return UNKNOWN_SESSION; }

PreviousVisualContext EnterVisualContext(int requested, SwitchOrigin) {
    PreviousVisualContext previous{};
    previous.session = visualSession;
    visualSession = requested;
    return previous;
}

void LeaveVisualContext(const PreviousVisualContext& previous) {
    visualSession = previous.session;
}

} // namespace shared_engine

int main() {
    using namespace shared_engine;
    mainThread = GetCurrentThreadId();
    audioApi.getStatus = GetStatus;
    audioApi.getAutoMute = GetAutoMute;
    audioApi.mute = Mute;
    audioApi.pause = Pause;

    SyncAudioFocus(1, 0);
    CHECK(mixer.muteCalls == 0);
    audioApiReady = true;
    mixer.status = 1;
    SyncAudioFocus(1, 0);
    CHECK(mixer.muteCalls == 0);

    // The hidden host's focus starts the same grace period as any inactive window.
    mixer.status = 2;
    SyncAudioFocus(0, 0);
    SyncAudioFocus(UNKNOWN_SESSION, 249);
    CHECK(mixer.muteCalls == 0);
    for (std::uint64_t tick = 250; tick < 6250; ++tick) {
        SyncAudioFocus(UNKNOWN_SESSION, tick);
    }
    CHECK(mixer.preferenceReads == 1 && mixer.muteCalls == 1 && !mixer.muted);

    HandleAudioAutoMuteInactive(true, reinterpret_cast<const void*>(&SetAutoMute), nullptr);
    SyncAudioFocus(UNKNOWN_SESSION, 6250);
    SyncAudioFocus(UNKNOWN_SESSION, 6251);
    CHECK(mixer.preferenceReads == 2 && mixer.muteCalls == 2 && mixer.muted);

    std::thread settingsChange([] {
        HandleAudioAutoMuteInactive(false, reinterpret_cast<const void*>(&SetAutoMute), nullptr);
    });
    settingsChange.join();
    SyncAudioFocus(UNKNOWN_SESSION, 6252);
    CHECK(mixer.preferenceReads == 3 && mixer.muteCalls == 3 && !mixer.muted);

    foreground = 1;
    SyncAudioFocus(foreground, 6253);
    CHECK(mixer.muteCalls == 4 && mixer.pauseCalls == 1 && !mixer.paused);

    api.fieldGetValue = ReadServiceBus;
    audioApi.eznBusField = &busField;
    viewApi.keepWeak = RetainService;
    viewApi.release = ReleaseService;
    viewApi.target = [](void* handle) { return handle; };
    audioApi.applyEznVolumes = UpdateVolumes;
    audioApi.stopEznPositionalSounds = StopMapSounds;
    auto playMapSound = reinterpret_cast<const void*>(&PlayMapSound);
    worlds[1].created = true;
    FakeAudioService first{1};
    FakeAudioService second{2};
    HandleAudioMapSoundsEzn(&first, nullptr, playMapSound, nullptr);
    HandleAudioMapSoundsEzn(&first, nullptr, playMapSound, nullptr);
    HandleAudioMapSoundsEzn(&second, nullptr, playMapSound, nullptr);
    CHECK(first.retains == 1 && first.mapSounds == 2);
    CHECK(second.retains == 1 && second.mapSounds == 0);

    ReapplySessionAudioVolumes(1);
    CHECK(first.volumeUpdates == 1 && second.volumeUpdates == 0);
    CHECK(visualSession == UNKNOWN_SESSION);
    MuteClosedSessionAudio(1);
    ReleaseSessionAudioService(1);
    MuteClosedSessionAudio(1);
    CHECK(first.stoppedSounds == 1 && first.releases == 1 && second.releases == 0);

    MuteEngineShutdownAudio();
    CHECK(mixer.muted && mixer.paused);
    CHECK(second.releases == 1);
    const unsigned callsAtShutdown = mixer.muteCalls;
    MuteEngineShutdownAudio();
    SyncAudioFocus(2, 6503);
    CHECK(mixer.muteCalls == callsAtShutdown && second.releases == 1);
}
