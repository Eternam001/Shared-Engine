#pragma once

#include <cstdint>

namespace shared_engine {

// Layout verified against 3.7.14.18 metadata. MSVC x64 returns this struct by address.
struct Readback {
    void* pointer;
    std::int32_t version;
};
static_assert(sizeof(Readback) == 16);

struct ViewApi {
    const void* (*method)(void*, const char*, int);
    const void* (*methods)(void*, void**);
    const char* (*methodName)(const void*);
    std::uint32_t (*paramCount)(const void*);
    const void* (*parameter)(const void*, std::uint32_t);
    void* (*classFromType)(const void*);
    void* (*keep)(void*, bool);
    void* (*keepWeak)(void*, bool);
    void* (*rawTarget)(void*);
    void* (*target)(void*);
    void (*release)(void*);
    void* cameraClass;
    void* panelClass;
    void* renderTextureClass;
    bool (*isAlive)(void*, const void*);
    void* (*cameraTexture)(void*, const void*);
    void* (*panelTexture)(void*, const void*);
    int (*width)(void*, const void*);
    int (*height)(void*, const void*);
    int (*graphicsDeviceType)(const void*);
    int (*screenMode)(const void*);
    int (*targetFrameRate)(const void*);
    void (*setTargetFrameRate)(int, const void*);
    int (*currentVsync)(const void*);
    void (*setAsyncUploadTimeSlice)(int, const void*);
    void (*setBackgroundLoadingPriority)(int, const void*);
    void (*setStackTraceLogType)(int, int, const void*);
    void (*setDotweenCapacity)(int, int, const void*);
    bool (*getMipmapStreamingActive)(const void*);
    void (*setMipmapStreamingActive)(bool, const void*);
    float (*getMipmapStreamingBudget)(const void*);
    void (*setMipmapStreamingBudget)(float, const void*);
    int (*getMipmapStreamingMaxReduction)(const void*);
    void (*setMipmapStreamingMaxReduction)(int, const void*);
    int (*cameraWidth)(void*, const void*);
    int (*cameraHeight)(void*, const void*);
    void (*setCameraTarget)(void*, void*, const void*);
    void (*setPanelTarget)(void*, void*, const void*);
    bool (*setClearColor)(void*, const void*);
    bool (*clearDepth)(void*, const void*);
    void (*setClearFlags)(void*, bool, const void*);
    void (*setDepthClear)(void*, bool, const void*);
    bool (*activeCameraGetter)(void*, const void*);
    void (*activeCamera)(void*, bool, const void*);
    void (*renderPanel)(void*, bool, const void*);
    void (*constructTexture)(void*, int, int, int, const void*);
    bool (*createTexture)(void*, const void*);
    void (*destroyObject)(void*, const void*);
    void* (*resolveIcall)(const char*);
    void* (*nativeTexturePtrIcall)(void*);
    void (*glPluginEventIcall)(void*, int);
    Readback (*request)(void*, int, int, void*, const void*);
    void (*waitForReadback)(Readback*, const void*);
    bool (*done)(Readback*, const void*);
    bool (*hasError)(Readback*, const void*);
    int (*layers)(Readback*, const void*);
    int (*layerBytes)(Readback*, const void*);
    void* (*pixels)(Readback*, int, const void*);
};

#ifdef DOFUS_SHARED_ENGINE
inline ViewApi viewApi{};
#endif

} // namespace shared_engine
