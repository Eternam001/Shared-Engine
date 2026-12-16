#include "audio_playback.h"
#include "audio_fmod.h"
#include "audio_bindings.h"
#include "presentation/view_api.h"
#include "sessions/session_state.h"
#include "world/world_state.h"
#include <cstdio>
#include <utility>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

namespace {

const void* fnPlayMusicInnerEzn = nullptr;
const void* playMusicInnerEznMethod = nullptr;
const void* fnPlayAmbInnerEzn = nullptr;
const void* playAmbInnerEznMethod = nullptr;
const void* fnReleaseMusicInstanceOrig = nullptr;
const void* origReleaseMusicInstanceMethod = nullptr;
std::uint64_t fmodActiveMusicInst = 0;
void* fmodActiveMusicGuid = nullptr;
std::uint64_t fmodActiveAmbienceInst = 0;
void* fmodActiveAmbienceGuid = nullptr;
bool audioAllowInternalRelease = false;
int audioTrackLogCount = 0;

void ExtractAudioGuidPrefix(void* str, char* out, size_t cap) {
    if (!out || cap == 0) return;
    out[0] = '\0';
    if (!str) {
        _snprintf_s(out, cap, _TRUNCATE, "null");
        return;
    }
    if (!worldApiReady || !worldApi.getStringLength || !il2cppStringChars) {
        _snprintf_s(out, cap, _TRUNCATE, "?");
        return;
    }
    const int len = worldApi.getStringLength(str);
    if (len <= 0 || len > 128) {
        _snprintf_s(out, cap, _TRUNCATE, "len=%d", len);
        return;
    }
    const wchar_t* chars = il2cppStringChars(str);
    if (!chars) return;
    size_t n = 0;
    for (int i = 0; i < len && n + 1 < cap && n < 12; ++i) {
        const wchar_t c = chars[i];
        out[n++] = (c >= 32 && c < 127) ? static_cast<char>(c) : '?';
    }
    out[n] = '\0';
}

void ReleaseDirectFmodInstance(std::uint64_t inst) {
    if (inst == 0) return;
    const bool prev = audioAllowInternalRelease;
    audioAllowInternalRelease = true;
    __try {
        if (fnReleaseMusicInstanceOrig) {
            reinterpret_cast<void (*)(std::uint64_t, const void*)>(fnReleaseMusicInstanceOrig)(
                inst, origReleaseMusicInstanceMethod);
        } else if (audioApi.releaseMusicInstance) {
            audioApi.releaseMusicInstance(inst, nullptr);
        }
    } __finally {
        audioAllowInternalRelease = prev;
    }
}

} // namespace

namespace audio {

void* AudioHandleTarget(void* handle) {
    return handle ? viewApi.target(handle) : nullptr;
}

void ReleaseAudioHandle(void*& handle) {
    if (handle) viewApi.release(std::exchange(handle, nullptr));
}

int SessionFromEzn(void* service) {
    if (!service || !audioApiReady || !audioApi.eznBusField) return UNKNOWN_SESSION;
    void* bus = nullptr;
    api.fieldGetValue(service, audioApi.eznBusField, &bus);
    if (!bus) return UNKNOWN_SESSION;
    return SessionFromVisualBus(bus);
}

bool AudioStringsEqual(void* a, void* b) {
    if (a == b) return true;
    if (!a || !b) return false;
    return bootstrapApiReady && bootstrapApi.stringsEqual
        && bootstrapApi.stringsEqual(a, b, nullptr);
}

bool IsNonEmptyAudioString(void* s) {
    if (!s) return false;
    if (worldApiReady && worldApi.getStringLength) {
        return worldApi.getStringLength(s) > 0;
    }
    return true;
}

void UpdateActiveFmodGuid(void*& handle, void* guid) {
    if (AudioHandleTarget(handle) == guid) return;
    ReleaseAudioHandle(handle);
    if (guid) {
        handle = viewApi.keep(guid, false);
    }
}

void RememberTrackPlayer(bool ambience, const void* original, const void* method) {
    auto& player = ambience ? fnPlayAmbInnerEzn : fnPlayMusicInnerEzn;
    auto& metadata = ambience ? playAmbInnerEznMethod : playMusicInnerEznMethod;
    if (!player) {
        player = original;
        metadata = method;
    }
}

bool HasTrackPlayer() { return fnPlayMusicInnerEzn || fnPlayAmbInnerEzn; }
bool MusicPlaying() { return fmodActiveMusicInst != 0; }
bool AmbiencePlaying() { return fmodActiveAmbienceInst != 0; }
void* ActiveMusicGuid() { return AudioHandleTarget(fmodActiveMusicGuid); }

// Each FMOD track is shared. Reusing its handle avoids restarting playback.
// Return true only when playback changes.
bool ApplyActiveFmodTrack(void* ezn, void* guid, bool isAmbience) {
    std::uint64_t& activeInst = isAmbience ? fmodActiveAmbienceInst : fmodActiveMusicInst;
    void*& activeGuidHandle = isAmbience ? fmodActiveAmbienceGuid : fmodActiveMusicGuid;
    void* instField = isAmbience ? audioApi.eznAmbienceField : audioApi.eznMusicField;
    void* guidField = isAmbience ? audioApi.eznAmbienceGuidField : audioApi.eznMusicGuidField;
    const void* fnPlay = isAmbience ? fnPlayAmbInnerEzn : fnPlayMusicInnerEzn;
    const void* playMethod = isAmbience ? playAmbInnerEznMethod : playMusicInnerEznMethod;

    void* activeGuid = activeGuidHandle ? viewApi.target(activeGuidHandle) : nullptr;
    const bool hasGuid = IsNonEmptyAudioString(guid);
    if (hasGuid && activeInst != 0 && AudioStringsEqual(activeGuid, guid)) {
        if (ezn && instField) {
            std::uint64_t copyVal = activeInst;
            bootstrapApi.writeField(ezn, instField, &copyVal);
        }
        if (ezn && guidField) {
            bootstrapApi.writeRefField(ezn, guidField, activeGuid);
        }
        return false;
    }

    const std::uint64_t oldInst = activeInst;
    if (!hasGuid) {
        activeInst = 0;
        UpdateActiveFmodGuid(activeGuidHandle, nullptr);
        if (oldInst != 0) ReleaseDirectFmodInstance(oldInst);
        if (ezn && instField) {
            std::uint64_t zero = 0;
            bootstrapApi.writeField(ezn, instField, &zero);
        }
        if (ezn && guidField) {
            bootstrapApi.writeRefField(ezn, guidField, nullptr);
        }
        return oldInst != 0;
    }

    if (!ezn || !fnPlay) return false;
    if (guidField) {
        bootstrapApi.writeRefField(ezn, guidField, guid);
    }
    // Retaining the new track may release the last reference to the old GUID.
    const bool logMusic = !isAmbience && audioTrackLogCount < 16;
    char gOld[20]{};
    if (logMusic) ExtractAudioGuidPrefix(activeGuid, gOld, sizeof(gOld));
    reinterpret_cast<void (*)(void*, void*, const void*)>(fnPlay)(ezn, guid, playMethod);
    std::uint64_t newInst = 0;
    if (instField) {
        api.fieldGetValue(ezn, instField, &newInst);
    }
    if (newInst != 0) {
        activeInst = newInst;
        UpdateActiveFmodGuid(activeGuidHandle, guid);
        if (oldInst != 0 && oldInst != newInst) {
            ReleaseDirectFmodInstance(oldInst);
        }
    }
    if (logMusic) {
        ++audioTrackLogCount;
        char gNew[20]{};
        ExtractAudioGuidPrefix(guid, gNew, sizeof(gNew));
        const int sLog = SessionFromEzn(ezn);
        char msg[192]{};
        _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                    "audio=music_track session=%c old=%s(%llu) new=%s(%llu)",
                    IsValidSession(sLog) ? SessionLetter(sLog) : '?',
                    gOld, static_cast<unsigned long long>(oldInst),
                    gNew, static_cast<unsigned long long>(newInst));
        LogVerbose(msg);
    }
    return newInst != 0;
}

void StopActiveTracks() {
    if (fmodActiveMusicInst != 0) {
        const std::uint64_t inst = fmodActiveMusicInst;
        fmodActiveMusicInst = 0;
        UpdateActiveFmodGuid(fmodActiveMusicGuid, nullptr);
        ReleaseDirectFmodInstance(inst);
    }
    if (fmodActiveAmbienceInst != 0) {
        const std::uint64_t inst = fmodActiveAmbienceInst;
        fmodActiveAmbienceInst = 0;
        UpdateActiveFmodGuid(fmodActiveAmbienceGuid, nullptr);
        ReleaseDirectFmodInstance(inst);
    }
}

} // namespace audio

std::uintptr_t HandleReleaseAudioMusic(std::uint64_t instance, const void* original, const void* methodInfo) {
    if (GetCurrentThreadId() == mainThread) {
        if (!fnReleaseMusicInstanceOrig) {
            fnReleaseMusicInstanceOrig = original;
            origReleaseMusicInstanceMethod = methodInfo;
        }
        if (instance == 0) return 0;
        if (!audioAllowInternalRelease
            && (instance == fmodActiveMusicInst || instance == fmodActiveAmbienceInst)) {
            return 1;
        }
    }
    return reinterpret_cast<std::uint8_t (*)(std::uint64_t, const void*)>(original)(instance, methodInfo);
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
