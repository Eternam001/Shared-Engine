#pragma once

#include "runtime/runtime_state.h"

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

struct AudioApi {
    void* audioManagerClass;
    void* eznClass;
    void* eznBusField;
    void* eznAmbienceField;      // Active ambience instance (8 bytes)
    void* eznMusicField;       // Active music instance (8 bytes)
    void* eznPlaylistField;      // Current PlaylistSet
    void* eznDguoField;          // Service mute flag
    void* eyoIsMasterField;      // Audio master flag
    void* eznMusicGuidField;   // Music GUID string
    void* eznAmbienceGuidField;  // Ambience GUID string
    void* playlistMusicField;  // PlaylistSet.musicPlaylist
    void* playlistAmbienceField; // PlaylistSet.ambiantPlaylist
    void* playlistSnapshotField; // PlaylistSet.snapshot
    void* playlistGuidField;     // Playlist.fmodEventGuid
    int (*getStatus)(const void*);
    bool (*getAutoMute)(const void*);
    bool (*mute)(bool, const void*);
    void (*pause)(bool, const void*);
    bool (*tryGetMute)(std::uint8_t*, const void*);
    void (*releaseMusicInstance)(std::uint64_t, const void*);
    void (*applyEznVolumes)(void*, const void*);
    void (*applyEznPlaylist)(void*, void*, bool, const void*);
    void (*stopEznPositionalSounds)(void*, const void*);
    void* (*arrayGetEnumerator)(void*, const void*);
    void* emptyArrayHandle;
};

inline AudioApi audioApi{};
inline bool audioApiReady = false;

bool BindAudioApi(HMODULE gameModule);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
