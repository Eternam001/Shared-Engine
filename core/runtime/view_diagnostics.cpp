#include "runtime_state.h"
#include "presentation/window_visibility.h"
#include "sessions/ui_state.h"
#include "world/world_state.h"
#include <cstdio>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

void HandleUnityExceptionProbe(void* receiver, void* exception, void* context, const void* original, const void* methodInfo) {
    if (IsSecondaryWorldActive() && exception && GetCurrentThreadId() == mainThread) {
        void* clsPtr = api.objectGetClass(exception);
        const char* clsName = clsPtr ? api.classGetName(clsPtr) : "inconnue";
        const char sessionTag = IsValidSession(visualSession) ? SessionLetter(visualSession) : '?';
        const int focusS = ForegroundWindowSession();
        const char focusTag = IsValidSession(focusS) ? SessionLetter(focusS) : 'A';
        struct ProbeKey { void* clsPtr; char session; };
        static std::array<ProbeKey, 32> seenSet{};
        static size_t viewCount = 0;
        bool alreadySeen = false;
        for (size_t i = 0; i < viewCount; ++i) {
            if (seenSet[i].clsPtr == clsPtr && seenSet[i].session == sessionTag) {
                alreadySeen = true;
                break;
            }
        }
        if (!alreadySeen && viewCount < seenSet.size()) {
            seenSet[viewCount++] = {clsPtr, sessionTag};
            char message[192]{};
            _snprintf_s(message, sizeof(message), _TRUNCATE,
                        "exception_probe=%s session=%c focus=%c",
                        clsName ? clsName : "unknown", sessionTag, focusTag);
            Log(message);
        }
    }
    reinterpret_cast<void (*)(void*, void*, void*, const void*)>(original)(receiver, exception, context, methodInfo);
}


void ReportOutOfContextCall(const char* tag, bool& alreadyLogged) {
    if (!alreadyLogged && IsSecondaryWorldActive() && BringSecondaryWindowToFront()
        && visualSession == UNKNOWN_SESSION && GetCurrentThreadId() == mainThread) {
        alreadyLogged = true;
        char message[128]{};
        _snprintf_s(message, sizeof(message), _TRUNCATE, "out_of_context_probe=%s", tag);
        LogVerbose(message);
    }
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
