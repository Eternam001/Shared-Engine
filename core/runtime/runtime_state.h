#pragma once

#include "journal.h"
#include "windows_api.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace shared_engine {

struct SecondaryOptions;

struct Api {
    void* (*domainGet)();
    const void** (*domainGetAssemblies)(const void*, size_t*);
    const void* (*assemblyGetImage)(const void*);
    void* (*classFromName)(const void*, const char*, const char*);
    void* (*classGetFieldFromName)(void*, const char*);
    const char* (*classGetName)(void*);
    void* (*classGetParent)(void*);
    void* (*objectGetClass)(void*);
    void (*fieldGetValue)(void*, void*, void*);
    const wchar_t* (*stringChars)(void*);
    std::int32_t (*stringLength)(void*);
};

inline HMODULE moduleHandle = nullptr;
inline Api api{};
inline std::atomic<bool> ready{false};
inline bool reportedRunning = false;
inline std::uintptr_t lastCompositor = 0;
struct ScopedBoolFlag {
    bool& flag;
    explicit ScopedBoolFlag(bool& f) : flag(f) { flag = true; }
    ~ScopedBoolFlag() { flag = false; }
    ScopedBoolFlag(const ScopedBoolFlag&) = delete;
    ScopedBoolFlag& operator=(const ScopedBoolFlag&) = delete;
};

struct ScopedCounter {
    int& counter;
    explicit ScopedCounter(int& c) : counter(c) { ++counter; }
    ~ScopedCounter() { if (counter > 0) --counter; }
    ScopedCounter(const ScopedCounter&) = delete;
    ScopedCounter& operator=(const ScopedCounter&) = delete;
};

struct ScopedZeroMemory {
    void* ptr;
    std::size_t size;
    ScopedZeroMemory(void* p, std::size_t s) : ptr(p), size(s) {}
    ~ScopedZeroMemory() { if (ptr && size) SecureZeroMemory(ptr, size); }
    ScopedZeroMemory(const ScopedZeroMemory&) = delete;
    ScopedZeroMemory& operator=(const ScopedZeroMemory&) = delete;
};
inline std::atomic<DWORD> mainThread{0};

template <typename T>
bool Resolve(HMODULE module, const char* name, T& function) {
    const FARPROC symbol = GetProcAddress(module, name);
    static_assert(sizeof(symbol) == sizeof(function));
    std::memcpy(&function, &symbol, sizeof(function));
    return symbol != nullptr;
}

bool BindApi(HMODULE game);
void ConfigureBoehmMaxHeapExpansion(HMODULE game) noexcept;
void* FindClass(const char* space, const char* name);
void* ReferenceField(void* object, void* klass, const char* name);
void Start(HMODULE game, SecondaryOptions* options);
void Tick(void* compositor);

#ifdef DOFUS_SHARED_ENGINE

template <class Fn>
bool BindMethod(const void* method, Fn& function) {
    if (!method) {
        return false;
    }
    // MethodInfo starts with methodPointer in this build. These non-generic methods need no rgctx.
    std::memcpy(&function, method, sizeof(function));
    return function != nullptr;
}

inline const wchar_t* (*il2cppStringChars)(void*) = nullptr;

inline PVOID vehHandle = nullptr;

void* NestedType(void* parent, const char* nameStr);

bool IsInstanceAlive(void* object, void* klass);

const void* MethodWithParameter(void* clsPtr, const char* nameStr, void* paramVal);

void HandleUnityExceptionProbe(void* receiver, void* exception, void* context, const void* original, const void* methodInfo);
void ReportOutOfContextCall(const char* tag, bool& alreadyLogged);

void* UnityNativePointer(void* objPtr);

bool ConstructObject(void*& objPtr, void* clsPtr, const void* ctorMethod, const char* nameStr);
void* UnityType(void* clsPtr);

void* InvokeRegistryMember(void* objPtr, const void* member, void** arguments = nullptr);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
