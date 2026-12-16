#pragma once

namespace shared_engine::audio {

void* AudioHandleTarget(void* handle);
void ReleaseAudioHandle(void*& handle);
int SessionFromEzn(void* service);
bool AudioStringsEqual(void* a, void* b);
bool IsNonEmptyAudioString(void* s);
void UpdateActiveFmodGuid(void*& handle, void* guid);

void RememberTrackPlayer(bool ambience, const void* original, const void* method);
bool HasTrackPlayer();
bool MusicPlaying();
bool AmbiencePlaying();
void* ActiveMusicGuid();
bool ApplyActiveFmodTrack(void* service, void* guid, bool ambience);
void StopActiveTracks();

} // namespace shared_engine::audio
