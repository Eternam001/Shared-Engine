#pragma once

#include "runtime/runtime_state.h"
#include "engine_types.h"
#include "session_abi.h"
#include "session_slots.h"
#include <array>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

// InputSystem value type layouts verified against 3.7.14.18.
using InputUser = std::uint32_t;
struct DeviceList { void* arrObj; int start; int lenVal; };
struct FilterDevices { bool present; DeviceList listPtr; };
struct MatchesDevice { bool presented; void* patterns; };
struct UnityStateHeader {
    std::uint32_t type{0x53544154}; // STAT
    std::uint16_t byteSize;
    std::uint16_t device;
    double timeSec;
    std::int32_t evt;
    std::uint32_t format;
};

struct UnityKeyboardEvent {
    UnityStateHeader header{0x53544154, 40, 0, 0.0, 0, 0x4b455953}; // KEYS
    std::array<std::uint8_t, 16> stateObj;
};

struct UnityMouseState {
    Vec2 position;
    Vec2 delta;
    Vec2 wheel;
    std::uint16_t buttons;
    std::uint16_t display;
    std::uint16_t clicks;
};

struct UnityMouseEvent {
    UnityStateHeader header{0x53544154, 0, 0, 0.0, 0, 0x4d4f5553}; // MOUS
    UnityMouseState stateObj;
};

static_assert(sizeof(DeviceList) == 16 && sizeof(FilterDevices) == 24
    && sizeof(MatchesDevice) == 16 && sizeof(UnityKeyboardEvent) == 40
    && sizeof(UnityStateHeader) == 24 && offsetof(UnityKeyboardEvent, stateObj) == 24
    && offsetof(UnityMouseEvent, stateObj) == 24 && sizeof(UnityMouseState) == 32
    && offsetof(UnityMouseState, buttons) == 24 && offsetof(UnityMouseState, clicks) == 28);

struct KeyboardApi {
    void* keyboardClass;
    void* readerClass;
    void* busField;
    void* userField;
    void* (*actions)(void*, const void*);
    void (*autoSwitch)(void*, bool, const void*);
    InputUser (*user)(void*, const void*);
    FilterDevices (*previousDevices)(void*, const void*);
    bool (*userValid)(InputUser*, const void*);
    InputUser (*pairDevice)(void*, InputUser, int, const void*);
    void (*associateActions)(InputUser*, void*, const void*);
    void (*registerLayout)(void*, void*, MatchesDevice, const void*);
    void* (*addDevice)(void*, void*, void*, const void*);
    void (*removeDevice)(void*, const void*);
    int (*deviceId)(void*, const void*);
    bool (*activeDevice)(void*, const void*);
    bool (*stayActiveWithoutUnityFocus)(void*, const void*);
    void (*enableDevice)(void*, const void*);
    void* (*currentKeyboard)(const void*);
    void (*makeCurrent)(void*, const void*);
    void (*applyState)(void*, void*, int, const void*);
    void (*keyState)(void*, int, bool, const void*);
    void* (*keyControl)(void*, int, const void*);
    bool (*keyDown)(void*, const void*);
    void (*eventTime)(void*, double, const void*);
    double (*inputTime)(const void*);
    void* inputCustomEventClass;
    void* textInputFocusField;
    bool (*textFocusActive)(const void*);
};

struct WindowKey { std::uint8_t keyValCode; bool pressed; std::uint64_t sequence{}; };
struct SecondaryKeyboard {
    void* hostReader;
    void* secondaryReader;
    void* device;
    void* hostKeyboard;
    void* secondaryService;
    void* mouse;
    std::array<WindowKey, 64> keyBuffer;
    size_t keyCount;
    UnityKeyboardEvent evt;
    bool clearFn;
    bool restoreCurrent;
    bool pairingRejected;
    ULONGLONG nextPairingRetryMs;
    bool loggedKey;
    bool loggedReaders;
    bool loggedInactive;
    bool loggedInventory;
};

struct MouseApi {
    void* clsPtr;
    void* (*current)(const void*);
    void (*setCurrent)(void*, const void*);
    void* (*currentPointer)(const void*);
    void (*setCurrentPointer)(void*, const void*);
    std::uint16_t eventSize;
};

struct CurrentDevices {
    void* mouse;
    void* pointer;
};

struct SecondaryMouse {
    UnityMouseEvent evt;
    bool positionKnown;
    bool loggedWheel;
    bool loggedRead;
};

inline KeyboardApi keyboardApi{};
inline void* hostInputReader = nullptr;
inline void* hostPhysicalKeyboard = nullptr;
inline std::array<SecondaryKeyboard, MAX_SESSIONS> secondaryKeyboards{};
inline MouseApi mouseApi{};
inline std::array<SecondaryMouse, MAX_SESSIONS> secondaryMice{};
inline bool keyboardApiReady = false;
inline bool mouseApiReady = false;
inline bool secondaryKeyboardLayoutRegistered = false;
inline bool secondaryMouseLayoutRegistered = false;
inline thread_local int processSessionKey = 0;
inline thread_local bool addingPrivateDeviceInProgress = false;
inline thread_local CurrentDevices outOfContextDevices{};

bool BindKeyboardApi(HMODULE gameModule);
bool BindMouseApi(HMODULE gameModule);
void CancelKeyboard(int s);
std::uint8_t UnityKey(WPARAM keyValCode, LPARAM details);
void RecordKeyboardEvent(int s, HWND window, UINT message, WPARAM keyValCode, LPARAM details);
void** DeviceElements(FilterDevices filter);
CurrentDevices ReadCurrentDevices();
void SetCurrentDevices(CurrentDevices previousDevices);

bool PairKeyboard(int s);
void ApplyKeyboardState(int s, void* keyboard, UnityKeyboardEvent& evt);
void UpdateKeyboard(int s);
bool HasPendingMapClick(int s);
void UpdateWindowInput(int s);
void SyncSharedKeyboardFocus();
void ReleaseKeyboard(int s, bool readerGuards = false);

bool SessionWindowPosition(int s, Vec3& position);
bool ApplyTemporaryMousePosition(int s, Vec2 position, UnityMouseState& prevItem);
bool ApplyTemporaryMouseState(int s, Vec2 position, std::uint16_t buttons, UnityMouseState& prevItem);
void RestoreMouseState(int s, const UnityMouseState& prevItem);

void UpdateMouse(int s);
void InvokeMouseReader(void* service, std::uintptr_t next, SessionCall call, const void* original,
                         const void* methodInfo);
void HandleMapMouse(void* service, std::uintptr_t next, SessionCall call, const void* original,
                     const void* methodInfo);

void HandleMouseDispatch(void* evt, void* panelObj, int pointerId, std::uintptr_t position,
                             SessionCall call, const void* original, const void* methodInfo);
void HandleInputDeviceChangeNotification(void* device, int change, const void* original,
                                             const void* methodInfo);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
