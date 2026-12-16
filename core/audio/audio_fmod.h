#pragma once

#include <cstdint>

namespace shared_engine {

void SyncAudioFocus(int focus, std::uint64_t nowMs);
void ReapplySessionAudioVolumes(int session);
void MuteClosedSessionAudio(int session);
void ReleaseSessionAudioService(int session);
void MuteEngineShutdownAudio();

void HandleAudioAppFocus(void* source, bool hasFocus, const void* original, const void* methodInfo);
void HandleAudioAppPause(void* source, bool isPaused, const void* original, const void* methodInfo);
void HandleAudioAutoMuteInactive(bool fieldVal, const void* original, const void* methodInfo);
std::uintptr_t HandleInitAudioManager(void* settings, void* runtimeSettings, const void* original, const void* methodInfo);
void HandleAudioInitStateMachineEzn(void* stateMachine, const void* original, const void* methodInfo);
void HandleAudioInitStateMachineEzn10(void* stateMachine, const void* original, const void* methodInfo);
void HandleAudioMenuStateMachineEzn(void* stateMachine, const void* original, const void* methodInfo);
void HandleAudioGlobalVolumeEzn(void* service, void* message, const void* original, const void* methodInfo);
void HandleAudioMasterEyo(void* service, const void* original, const void* methodInfo);
void HandleApplyAudioVolumesEzn(void* service, const void* original, const void* methodInfo);
void HandlePlayAudioMusicEzn(void* service, void* guid, bool isAmbience, const void* original, const void* methodInfo);
void HandlePlayAudioTrackEzn(void* service, void* guid, bool isAmbience, const void* original, const void* methodInfo);
std::uintptr_t HandleReleaseAudioMusic(std::uint64_t instance, const void* original, const void* methodInfo);
void HandleAudioMapSoundsEzn(void* service, void* arg, const void* original, const void* methodInfo);
void HandleAudioPositionalSoundsEzn(void* service, void* guid, void* position, const void* original, const void* methodInfo);
void HandleSoundEventStateMachineEzn(void* stateMachine, const void* original, const void* methodInfo);
void HandleAnimatedSoundStateMachineEzn(void* stateMachine, const void* original, const void* methodInfo);
std::uintptr_t HandlePlaySoundEventBbsz(void* guid, void* transform, void* outEvent, void* stateMachine,
                                    const void* original, const void* methodInfo);

} // namespace shared_engine
