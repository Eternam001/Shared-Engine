#pragma once

#include "runtime/runtime_state.h"
#include "engine_types.h"
#include "host/host_hooks.h"
#include "frame_sample.h"
#include "view_api.h"
#include "view_target.h"
#include "window_visibility.h"
#include "renderers/dib_buffers.h"
#include "session_abi.h"
#include "session_slots.h"
#include <array>
#include <bitset>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

struct PointerApi {
    void* dataClass;
    const void* dataCtor;
    void* mouseTypeField;
    void* pointerCountField;
    const void* (*nestedTypes)(void*, void**);
    void* (*allocObject)(const void*);
    void* (*invoke)(const void*, void*, void**, void**);
    void (*readStatic)(void*, void*);
    void (*initClass)(void*);
    void* mouseTypeClass;
    void* pointerIdClass;
    void* textElementClass;
    bool (*isTextReadOnly)(void*, const void*);
    void* (*panelObj)(void*, const void*);
    void* (*nativeRaycastPanel)(void*, const void*);
    void* (*panelFromPointer)(int, int, const void*);
    Vec3 (*screenToPanel)(void*, Vec2, const void*);
    void (*leavePanel)(void*, int, const void*);
    void (*sendEvent)(void*, void*, int, const void*);
    void* (*focusController)(void*, const void*);
    void* (*leafFocusedElement)(void*, const void*);
    void (*eventTarget)(void*, void*, const void*);
    bool (*isPropagationStopped)(void*, const void*);
    void (*pressButton)(int, int, const void*);
    void (*releaseButton)(int, int, const void*);
    void (*releaseAllButtons)(int, const void*);
    void (*type)(void*, void*, const void*);
    void (*identVal)(void*, int, const void*);
    void (*primaryMouseId)(void*, bool, const void*);
    void (*mouseBtn)(void*, int, const void*);
    void (*buttons)(void*, int, const void*);
    void (*clicks)(void*, int, const void*);
    void (*modifiers)(void*, int, const void*);
    void (*position)(void*, Vec3, const void*);
    void (*localPosition)(void*, Vec3, const void*);
    void (*moveEvent)(void*, Vec3, const void*);
    std::array<UnityEvent, 4> events;
    UnityEvent keyDownEvent;
    UnityEvent keyUpEvent;
    void* (*createWheelEvent)(const Vec3*, void*, const void*);
    const void* releaseWheelEvent;
};

constexpr size_t MAX_READBACKS = 3;

struct SecondaryView {
    HWND window;
    HWND primaryWindow;
    void* compositorHandle;
    void* textureHandle;
    void* panelHandle;
    void* primaryPanelHandle;
    void* pointerDataHandle;
    void* cameraHandle;
    ViewTarget renderTarget;
    int pointerId;
    int win32Buttons;
    int unityButtons;
    bool trackingLeave;
    Vec2 lastWin32Position;
    POINT lastWin32ClientPoint;
    bool lastClientPointKnown;
    ULONGLONG lastLeftReleaseMs;
    POINT leftReleasePoint;
    int lastLeftClickCount;
    Vec3 lastUnityPosition;
    bool unityPositionKnown;
    std::array<WindowEvent, 32> inputEvents;
    size_t inputEventCount;
    std::uint64_t nextInputSequence;
    std::array<UiKeyEvent, 64> uiKeyEvents;
    size_t uiKeyEventCount;
    bool textFieldActive;
    bool loggedTextInput;
    BITMAPINFO bitmap;
    DibBuffers dibBuffers;
    size_t displayedBuffer;
    size_t bytes;
    bool hasFrame;
    bool readbackFailed;
    std::array<Readback, MAX_READBACKS> readbacks;
    size_t readbackHead;
    size_t readbackCount;
    LONGLONG counterFrequency;
    FrameSample frameSample;
    FrameSample foregroundSample;
    int activeFrameRate;
    bool activeFrameRateKnown;
    ULONGLONG openCount;
    bool loggedUiOnMap;
    bool d3d12InitDeferred;
    unsigned d3d12InitAttempts;
    unsigned d3d12Recoveries;
    ULONGLONG nextD3D12RetryMs;
    std::uint32_t targetClientWidth;
    std::uint32_t targetClientHeight;
    ULONGLONG lastClientResizeMs;
    ULONGLONG nextResizeRetryMs;
    unsigned textureResizeRetries;
    bool viewportPending;
    unsigned viewportRetries;
    bool viewportAfterLayout;
    unsigned viewportLayoutRetries;
    void* replacedTextureHandle;
    ULONGLONG releaseReplacedTextureMs;
    bool loggedD3D12Failure;
    bool loggedSkippedReadback;
    bool shouldRenderFrame;
    std::uint64_t lastPresentedImages;
    HCURSOR lastCursor;
};

inline PointerApi pointerApi{};
inline std::array<SecondaryView, MAX_SESSIONS> views{};
inline std::uint64_t renderedFrameCount = 0;
inline HWND unityPrimaryWindow = nullptr;
inline int unityActiveFrameRate = -1;
inline bool unityActiveFrameRateKnown = false;
inline int lastFrameRateFocus = UNKNOWN_SESSION;

inline void* primaryHandle = nullptr;
inline bool viewApiReady = false;
inline bool pointerApiReady = false;
inline const wchar_t* WindowClassName() { return GetHostConfig().secondaryWindowClass; }
constexpr int BGRA32 = 0x0e;
inline void* const* unityCursorManagerSlot = nullptr;

template <class Fn>
bool BindMethod(void* klass, const char* name, int arguments, Fn& function) {
    return klass && BindMethod(viewApi.method(klass, name, arguments), function);
}

bool BindPointerApi(HMODULE gameModule);
bool BindViewApi(HMODULE game);

void RecordWindowInput(int s, const WindowEvent& entryItem);
void RecordPointerEvent(int s, HWND window, UINT message, WPARAM keys, LPARAM coords);
LRESULT CALLBACK ViewWndProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
void* CurrentSecondaryPanel(int s);
int SessionFromPanel(void* panelObj);
bool SkipNativePanelRaycast(void* receiver);
bool DispatchPointer(int s, void* panelObj, void* dataBuf, const WindowEvent& entryItem);
void UpdateClicks(int s);
void ReleaseView(int s, bool dispatchingCancel = true);
BOOL CALLBACK FindUnityWindow(HWND wnd, LPARAM result);
void ResumeWindowIcons(HWND hostWindow, HWND secondaryWindow);
HWND CreateSecondaryWindow(int s, int widthPx, int heightPx);
bool OpenView(int s, void* compObj, void* hostCamera, void* hostPanel, void* secondaryCamera, void* secondaryPanel);
void FinishViewRender(int s);
void StopViewOnException(int s);

void HandleDofusCursorGuard(std::uintptr_t arg0, std::uintptr_t arg1, SessionCall call,
                            const void* original, const void* methodInfo);

std::uintptr_t HandleSessionWindowHwnd(const void* original, const void* methodInfo);
void HandleWindowTitleEyb(void* service, void* title, const void* original, const void* methodInfo);
void HandleWindowIconStateMachineEyb(void* stateMachine, const void* original, const void* methodInfo);

void RecordUiKeyEvent(int s, HWND window, UINT message, WPARAM wParam, LPARAM lParam);
void UpdateUiKeyboardInput(int s);
bool IsUiTextElement(void* destTarget);

void InitializeUnityCursor();
HCURSOR CurrentUnityCursor();

void HandleCompositorAppFocus(void* compObj, bool hasFocus, const void* original, const void* methodInfo);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
