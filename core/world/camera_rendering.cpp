#include "map_state.h"
#include "world_state.h"
#include "presentation/view_state.h"
#include "sessions/layer_state.h"
#include "sessions/session_state.h"
#include <cmath>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

void IsolateHostCameraVolume(void* hostCamera) {
    if (!mapApiReady || !bootstrapApiReady || !worldApiReady || !mapApi.urpCameraDataType
        || !IsInstanceAlive(hostCamera, viewApi.cameraClass)) {
        return;
    }
    void* objA = worldApi.componentGameObject(hostCamera, nullptr);
    if (!viewApi.isAlive(objA, nullptr)) return;
    void* dataA = bootstrapApi.getComponent(objA, mapApi.urpCameraDataType, nullptr);
    if (!viewApi.isAlive(dataA, nullptr)) return;
    std::int32_t volumeMask = 0;
    api.fieldGetValue(dataA, mapApi.urp.volumeLayerMask, &volumeMask);
    if ((volumeMask & ALL_SECONDARY_LAYERS_MASK) != 0) {
        volumeMask &= ~ALL_SECONDARY_LAYERS_MASK;
        bootstrapApi.writeField(dataA, mapApi.urp.volumeLayerMask, &volumeMask);
        if (!hostCameraVolumeIsolated) {
            hostCameraVolumeIsolated = true;
            LogVerbose("world=primary_camera_volume_isolated");
        }
    }
}


void SyncUrpCameraData(void* cameraSrc, void* cameraDst, int s) {
    if (!IsSecondarySession(s) || !mapApiReady || !bootstrapApiReady || !worldApiReady || !mapApi.urpCameraDataType
        || !IsInstanceAlive(cameraDst, viewApi.cameraClass)) {
        return;
    }
    void* objDst = worldApi.componentGameObject(cameraDst, nullptr);
    if (!viewApi.isAlive(objDst, nullptr)) return;
    void* dstData = bootstrapApi.getComponent(objDst, mapApi.urpCameraDataType, nullptr);
    if (!viewApi.isAlive(dstData, nullptr)) {
        dstData = bootstrapApi.addComponent(objDst, mapApi.urpCameraDataType, nullptr);
    }
    if (!viewApi.isAlive(dstData, nullptr)) return;

    void* srcData = nullptr;
    if (IsInstanceAlive(cameraSrc, viewApi.cameraClass)) {
        if (void* objSrc = worldApi.componentGameObject(cameraSrc, nullptr); viewApi.isAlive(objSrc, nullptr)) {
            srcData = bootstrapApi.getComponent(objSrc, mapApi.urpCameraDataType, nullptr);
        }
    }
    if (viewApi.isAlive(srcData, nullptr)) {
        auto copyFlag = [&](void* fieldPtr) {
            std::uint8_t val = 0;
            api.fieldGetValue(srcData, fieldPtr, &val);
            bootstrapApi.writeField(dstData, fieldPtr, &val);
        };
        for (void* field : mapApi.urp.flags) copyFlag(field);
        copyFlag(mapApi.urp.requiresColorTexture);
        auto copyMode = [&](void* fieldPtr) {
            std::int32_t val = 0;
            api.fieldGetValue(srcData, fieldPtr, &val);
            bootstrapApi.writeField(dstData, fieldPtr, &val);
        };
        copyMode(mapApi.urp.depthTextureOption);
        copyMode(mapApi.urp.opaqueTextureOption);
        for (void* field : mapApi.urp.modes) copyMode(field);
        if (!secondaryUrpCameraCopied) {
            secondaryUrpCameraCopied = true;
            LogVerbose("world=urp_camera_data_copied");
        }
    }
    std::int32_t opaqueOn = 1;
    bootstrapApi.writeField(dstData, mapApi.urp.opaqueTextureOption, &opaqueOn);
    std::uint8_t reqColor = 1;
    bootstrapApi.writeField(dstData, mapApi.urp.requiresColorTexture, &reqColor);
    std::int32_t volumeMaskS = SessionLayerMask(s);
    bootstrapApi.writeField(dstData, mapApi.urp.volumeLayerMask, &volumeMaskS);
    if (cameraSrc && cameraSrc != cameraDst) {
        IsolateHostCameraVolume(cameraSrc);
    }
}


void ReplaySessionShaderGlobals(void* camera, int s) {
    if (!IsValidSession(s) || !mapApiReady || !pointerApiReady || !mapApi.applyUeGlobalsMethod
        || !mapApi.getOrthoSize || !mapApi.setOrthoSize
        || !IsInstanceAlive(camera, viewApi.cameraClass)) {
        return;
    }
    void* ue = sessionRenders[s].mapOwner ? viewApi.target(sessionRenders[s].mapOwner) : nullptr;
    if (!ue) return;

    // Restore ShaderConstants.SynchronisationTime before each camera renders.
    // A map change in another view resets this global and restarts shader animations.
    if (mapApi.shaderSetGlobalFloat && mapApi.syncTimeShaderIdField) {
        std::int32_t idSync = 0;
        pointerApi.readStatic(mapApi.syncTimeShaderIdField, &idSync);
        if (idSync != 0) {
            void* staging = nullptr;
            api.fieldGetValue(ue, mapApi.ueStagingField, &staging);
            if (staging && api.objectGetClass(staging) == mapApi.eozStagingClass) {
                void* mgr = nullptr;
                api.fieldGetValue(staging, mapApi.eozStagingManagerField, &mgr);
                void* freq = nullptr;
                if (mgr) api.fieldGetValue(mgr, mapApi.stagingFreqManagerField, &freq);
                if (freq) {
                    float syncOffset = 0.0f;
                    api.fieldGetValue(freq, mapApi.freqSyncOffsetField, &syncOffset);
                    if (std::isfinite(syncOffset)) {
                        mapApi.shaderSetGlobalFloat(idSync, syncOffset, nullptr);
                        static bool loggedSyncTime = false;
                        if (!loggedSyncTime) {
                            loggedSyncTime = true;
                            LogVerbose("world=shader_sync_time_per_camera_active");
                        }
                    }
                }
            }
        }
    }

    if (lastShaderGlobalsSession == s) return;

    auto tuUsable = [](void* candObj) -> bool {
        if (!candObj) return false;
        void* windDict = nullptr;
        void* wavesDict = nullptr;
        void* postProc = nullptr;
        api.fieldGetValue(candObj, mapApi.tuWindDictField, &windDict);
        api.fieldGetValue(candObj, mapApi.tuWavesDictField, &wavesDict);
        api.fieldGetValue(candObj, mapApi.tuPostProcessField, &postProc);
        if (!windDict || !wavesDict || !postProc) return false;
        std::int32_t windCount = 0, wavesCount = 0;
        api.fieldGetValue(windDict, mapApi.tuTexDictCountField, &windCount);
        api.fieldGetValue(wavesDict, mapApi.tuTexDictCountField, &wavesCount);
        return windCount > 0 && wavesCount > 0;
    };

    void* prevTu = nullptr;
    api.fieldGetValue(ue, mapApi.ueRenderedTuField, &prevTu);
    void* targetTu = tuUsable(prevTu) ? prevTu : nullptr;
    if (!targetTu) {
        void* snap = tuGlobalsSnapshot[s] ? viewApi.target(tuGlobalsSnapshot[s]) : nullptr;
        if (tuUsable(snap)) targetTu = snap;
    }
    if (!targetTu) return;

    const float prevOrtho = mapApi.getOrthoSize(camera, nullptr);
    const bool replacedTu = targetTu != prevTu;
    if (replacedTu) bootstrapApi.writeRefField(ue, mapApi.ueRenderedTuField, targetTu);
    replayingShaderGlobals = true;
    void* exception = nullptr;
    __try {
        pointerApi.invoke(mapApi.applyUeGlobalsMethod, ue, nullptr, &exception);
    } __finally {
        replayingShaderGlobals = false;
        if (replacedTu) bootstrapApi.writeRefField(ue, mapApi.ueRenderedTuField, prevTu);
        mapApi.setOrthoSize(camera, prevOrtho, nullptr);
    }
    lastShaderGlobalsSession = s;
    if (!exception && !isolatedShaderGlobalsObserved) {
        isolatedShaderGlobalsObserved = true;
        LogVerbose("world=shader_globals_per_camera_active");
    }
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
