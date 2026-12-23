#include "options_state.h"
#include "sequence_cleanup.h"
#include "session_state.h"
#include "ui_state.h"
#include "audio/audio_fmod.h"
#include "presentation/view_composition.h"
#include "presentation/view_state.h"
#include "world/map_state.h"
#include "world/world_state.h"
#include <client_symbols_generated.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <sddl.h>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

bool DistinctServices(void* first, void* second, void* klass) {
    void* firstRegistry = ReferenceField(first, klass, symbols::Compositor_RegistryField);
    void* firstBus = ReferenceField(first, klass, symbols::Compositor_BusField);
    void* registry = ReferenceField(second, klass, symbols::Compositor_RegistryField);
    void* bus = ReferenceField(second, klass, symbols::Compositor_BusField);
    return firstRegistry && firstBus && registry && bus
        && registry != firstRegistry && bus != firstBus;
}

bool RegisterSecondarySession(int s, void* compObj, void* hostDocument, void* secondaryDocument, void* link) {
    auto* opt = SessionOptionsFor(s);
    if (!opt || !ready || GetCurrentThreadId() != mainThread || !sessionApiReady || !uiApiReady
        || publishedSessions[s].load(std::memory_order_acquire)
        || !primaryHandle || hostDocument == secondaryDocument || !link || !compObj) {
        return false;
    }
    void* first = viewApi.target(primaryHandle);
    if (!first || first == compObj || !IsInstanceAlive(compObj, sessionApi.compositorClass)
        || !DistinctServices(first, compObj, sessionApi.compositorClass)
        || !IsInstanceAlive(hostDocument, sessionApi.documentClass) || !IsInstanceAlive(secondaryDocument, sessionApi.documentClass)
        || api.objectGetClass(link) != sessionApi.linkClass || !sessionApi.isLinkOpen(link, nullptr)) {
        return false;
    }
    void* hostLinkObj = nullptr;
    pointerApi.readStatic(sessionApi.staticPrimaryLink, &hostLinkObj);
    if (!hostLinkObj || hostLinkObj == link || !sessionApi.isLinkOpen(hostLinkObj, nullptr)) {
        return false;
    }
    void* workerA = ReferenceField(hostLinkObj, sessionApi.linkClass, "m_worker");
    void* workerB = ReferenceField(link, sessionApi.linkClass, "m_worker");
    void* rootNode = sessionApi.documentObject(secondaryDocument, nullptr);
    void* panelSettings = sessionApi.documentPanelSettings(secondaryDocument, nullptr);
    void* primaryPanelSettings = sessionApi.documentPanelSettings(hostDocument, nullptr);
    if (!workerA || !workerB || workerA == workerB
        || !rootNode || rootNode == sessionApi.documentObject(hostDocument, nullptr)
        || !IsInstanceAlive(primaryPanelSettings, viewApi.panelClass)) {
        return false;
    }
    void* bus = nullptr;
    api.fieldGetValue(compObj, sessionApi.compositorBusField, &bus);
    if (!bus || bus == ReferenceField(first, sessionApi.compositorClass, symbols::Compositor_BusField)) {
        return false;
    }
    for (int k = 1; k < MAX_SESSIONS; ++k) {
        const auto* otherSlot = publishedSessions[k].load(std::memory_order_acquire);
        if (otherSlot && (otherSlot->bus == bus || otherSlot->compObj == compObj || otherSlot->link == link)) {
            return false;
        }
    }
    SecondarySession newObj{compObj, bus, link, rootNode, hostDocument, secondaryDocument, {}};
    const std::array<void*, 6> objList{newObj.compObj, newObj.bus, newObj.link, newObj.rootNode, hostDocument, secondaryDocument};
    for (size_t i = 0; i < objList.size(); ++i) {
        newObj.references[i] = viewApi.keep(objList[i], true);
        if (!newObj.references[i]) {
            for (size_t j = 0; j < i; ++j) {
                viewApi.release(newObj.references[j]);
            }
            return false;
        }
    }
    if (!panelSettings || panelSettings == primaryPanelSettings) {
        void* copyVal = sessionApi.cloneObject(primaryPanelSettings, nullptr);
        if (!IsInstanceAlive(copyVal, viewApi.panelClass) || copyVal == primaryPanelSettings) {
            for (void* handle : newObj.references) {
                viewApi.release(handle);
            }
            return false;
        }
        sessionApi.setPanelSettings(secondaryDocument, copyVal, nullptr);
    }
    if (!PrepareSecondaryLayers(s)) {
        for (void* handle : newObj.references) viewApi.release(handle);
        return false;
    }
    secondarySessions[s] = newObj;
    // Clear any loaded-option flags left by a previous session in this slot before
    // publishing the new bus, so CachedDataService.SubscribeToChangesAfterLoad defers
    // callbacks until this session loads its own options.
    ResetSessionOptions(s);
    InterlockedExchangePointer(&opt->bus, bus);
    publishedSessions[s].store(&secondarySessions[s], std::memory_order_release);
    char msg[80]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "session=links_isolated session=%c", SessionLetter(s));
    LogVerbose(msg);
    return true;
}


bool IsSecondarySessionView(int s, void* compObj, void* hostPanel, void* secondaryPanel) {
    if (!IsSecondarySession(s)) return false;
    const auto* session = publishedSessions[s].load(std::memory_order_acquire);
    return session && session->compObj == compObj && hostPanel && secondaryPanel
        && hostPanel == sessionApi.documentPanelSettings(session->hostDocument, nullptr)
        && secondaryPanel == sessionApi.documentPanelSettings(session->secondaryDocument, nullptr);
}


bool OpenSecondaryViewsRoot(int s) {
    auto* opt = SessionOptionsFor(s);
    if (!opt) return false;
    void* objPtr = nullptr;
    if (!sharedCanvasType) sharedCanvasType = UnityType(bootstrapApi.canvasClass);
    if (!sharedDocumentType) sharedDocumentType = UnityType(sessionApi.documentClass);
    char objName[32]{};
    _snprintf_s(objName, sizeof(objName), _TRUNCATE, "Vues Dofus %c", SessionLetter(s));
    if (!sharedCanvasType || !sharedDocumentType
        || !ConstructObject(objPtr, bootstrapApi.objectClass, bootstrapApi.objectCtor, objName)) return false;
    const auto scene = sessionRenders[s].scene;
    worldApi.moveObjectToScene(objPtr, scene, nullptr);
    void* transform = viewInstancesApi.objectTransform(objPtr, nullptr);
    if (!transform || worldApi.objectScene(objPtr, nullptr) != scene) {
        viewApi.destroyObject(objPtr, nullptr);
        return false;
    }
    viewsParentHandle[s] = viewApi.keep(transform, true);
    if (!viewsParentHandle[s]) return false;
    InterlockedExchangePointer(&opt->viewsParent, transform);
    return true;
}


int AccountFromServiceRegistry(void* registry) {
    if (!registry || !entityFactoryApiReady) return -1;
    void* fieldPtr = entityFactoryApi.compositorRegistryField;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (bootstraps[s].compObj && bootstraps[s].stateObj != BootstrapState::Stopped) {
            void* regS = nullptr;
            api.fieldGetValue(bootstraps[s].compObj, fieldPtr, &regS);
            if (registry == regS) return s;
        }
        if (const auto* session = publishedSessions[s].load(std::memory_order_acquire); session && session->compObj) {
            void* regS = nullptr;
            api.fieldGetValue(session->compObj, fieldPtr, &regS);
            if (registry == regS) return s;
        }
    }
    if (primaryHandle) {
        void* compA = viewApi.target(primaryHandle);
        void* regA = nullptr;
        if (compA) api.fieldGetValue(compA, fieldPtr, &regA);
        if (registry == regA) return 0;
    }
    return -1;
}


std::uintptr_t HandleActorConverters(void* argument, std::uintptr_t next, void* progress,
                                          SessionCall call, const void* original, const void* methodInfo) {
    int destTarget = -1;
    const bool onUnityThread = GetCurrentThreadId() == mainThread && entityFactoryApiReady && argument;
    if (onUnityThread) {
        void* registry = nullptr;
        if (call == SessionCall::RegisterConverterRegistry) {
            registry = argument;
        } else if (api.objectGetClass(argument) == entityFactoryApi.evsClass) {
            api.fieldGetValue(argument, entityFactoryApi.evsRegistryField, &registry);
        }
        destTarget = AccountFromServiceRegistry(registry);
        if (IsSecondarySession(destTarget) && !actorConverters[destTarget]
            && bootstraps[destTarget].stateObj != BootstrapState::Stopped) {
            PrepareActorConverters(destTarget);
        }
    }
    const bool switched = onUnityThread && IsValidSession(destTarget)
        && actorConverters[0] != nullptr && actorConverters[destTarget] != nullptr;
    const int prevVal = activeActorConvertersSession;
    if (switched) SwitchActorConverters(destTarget);
    std::uintptr_t result = 0;
    __try {
        if (call == SessionCall::InitializeActorConverters
            || call == SessionCall::RegisterConverterRegistry) {
            reinterpret_cast<void (*)(void*, const void*)>(original)(argument, methodInfo);
            if (call == SessionCall::InitializeActorConverters && IsSecondarySession(destTarget)
                && !secondaryConvertersObserved) {
                secondaryConvertersObserved = true;
                LogVerbose("entities=actor_converters_isolated");
            }
        } else if (call == SessionCall::CreateTypedActorInfo) {
            result = reinterpret_cast<std::uintptr_t (*)(void*, std::int64_t, int, const void*)>(original)(
                argument, static_cast<std::int64_t>(next),
                static_cast<int>(reinterpret_cast<std::uintptr_t>(progress)), methodInfo);
        } else {
            result = reinterpret_cast<std::uintptr_t (*)(void*, void*, const void*)>(original)(
                argument, reinterpret_cast<void*>(next), methodInfo);
        }
    } __finally {
        if (switched) SwitchActorConverters(prevVal);
    }
    return result;
}


bool StartSecondaryLink(int s, void* parameters) {
    if (!IsSecondarySession(s)) return false;
    auto& bootstrap = bootstraps[s];
    if (!parameters || !ready.load(std::memory_order_acquire) || GetCurrentThreadId() != mainThread
        || !primaryHandle || !viewApi.target(primaryHandle) || !bootstrapApiReady || !viewApiReady || !worldApiReady
        || !uiApiReady || bootstrap.stateObj != BootstrapState::Available
        || publishedSessions[s].load(std::memory_order_acquire)
        || api.objectGetClass(parameters) != bootstrapApi.paramsClass || !DistinctParameters(parameters)) {
        return false;
    }
    if (!PrepareSecondaryNetwork()) return false;
    void* link = pointerApi.allocObject(sessionApi.linkClass);
    if (!link) {
        return false;
    }
    bootstrap.linkHandle = viewApi.keep(link, false);
    if (!bootstrap.linkHandle) {
        return false;
    }
    bootstrap.stateObj = BootstrapState::Stopping;
    void* arguments[]{parameters};
    void* exception = nullptr;
    pointerApi.invoke(bootstrapApi.linkCtor, link, arguments, &exception);
    if (exception) {
        return false;
    }
    bootstrap.link = link;
    sessionApi.openLink(&bootstrap.task, link, nullptr);
    if (bootstrap.task.source) {
        bootstrap.taskHandle = viewApi.keep(bootstrap.task.source, false);
        if (!bootstrap.taskHandle) {
            return false;
        }
    }
    bootstrap.stateObj = BootstrapState::Linking;
    bootstrap.deadlineMs = GetTickCount64() + LINK_DELAY_MS;
    char msg[80]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "session=connecting session=%c", SessionLetter(s));
    Log(msg);
    return true;
}


namespace {

PSECURITY_DESCRIPTOR CreateCurrentUserPipeSd() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return nullptr;
    DWORD byteSize = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &byteSize);
    std::vector<std::uint8_t> buf(byteSize);
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (byteSize > 0 && GetTokenInformation(token, TokenUser, buf.data(), byteSize, &byteSize)) {
        const auto* user = reinterpret_cast<const TOKEN_USER*>(buf.data());
        LPWSTR sidStr = nullptr;
        if (user && user->User.Sid && ConvertSidToStringSidW(user->User.Sid, &sidStr) && sidStr) {
            // Restrict access to the current user. Medium integrity lets a non-elevated launcher
            // connect to an elevated host.
            wchar_t sddl[256]{};
            _snwprintf_s(sddl, std::size(sddl), _TRUNCATE, L"D:(A;;GRGW;;;%s)S:(ML;;NW;;;ME)", sidStr);
            ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl, SDDL_REVISION_1, &sd, nullptr);
            LocalFree(sidStr);
        }
    }
    CloseHandle(token);
    return sd;
}

bool ReadTokenUser(HANDLE procHandle, TOKEN_USER* user, DWORD capCount) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(procHandle, TOKEN_QUERY, &token)) return false;
    DWORD byteSize = 0;
    const bool ok = GetTokenInformation(token, TokenUser, user, capCount, &byteSize) != FALSE;
    CloseHandle(token);
    return ok;
}

bool IsSameProcessUser(HANDLE procHandle) {
    constexpr DWORD capCount = sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE;
    alignas(TOKEN_USER) BYTE moi[capCount]{};
    alignas(TOKEN_USER) BYTE pair[capCount]{};
    auto* monUser = reinterpret_cast<TOKEN_USER*>(moi);
    auto* pairUser = reinterpret_cast<TOKEN_USER*>(pair);
    return ReadTokenUser(GetCurrentProcess(), monUser, capCount)
        && ReadTokenUser(procHandle, pairUser, capCount)
        && EqualSid(monUser->User.Sid, pairUser->User.Sid) != FALSE;
}

bool MinimalClientIntegrity(HANDLE procHandle) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(procHandle, TOKEN_QUERY, &token)) return false;
    constexpr DWORD capCount = sizeof(TOKEN_MANDATORY_LABEL) + SECURITY_MAX_SID_SIZE;
    alignas(TOKEN_MANDATORY_LABEL) BYTE buf[capCount]{};
    DWORD byteSize = 0;
    bool ok = false;
    if (GetTokenInformation(token, TokenIntegrityLevel, buf, capCount, &byteSize)) {
        const auto* label = reinterpret_cast<const TOKEN_MANDATORY_LABEL*>(buf);
        if (label->Label.Sid) {
            const PUCHAR count = GetSidSubAuthorityCount(label->Label.Sid);
            if (count && *count > 0) {
                const DWORD rid = *GetSidSubAuthority(label->Label.Sid, static_cast<DWORD>(*count - 1));
                ok = rid >= SECURITY_MANDATORY_MEDIUM_RID;
            }
        }
    }
    CloseHandle(token);
    return ok;
}

bool IdentifyFileNoReparse(const wchar_t* filePath, FILE_ID_INFO& identityObj) {
    HANDLE file = CreateFileW(filePath, FILE_READ_ATTRIBUTES,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                 OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    FILE_ATTRIBUTE_TAG_INFO attr{};
    const bool ok = GetFileInformationByHandleEx(file, FileAttributeTagInfo, &attr, sizeof(attr)) != FALSE
        && (attr.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0
        && (attr.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0
        && GetFileInformationByHandleEx(file, FileIdInfo, &identityObj, sizeof(identityObj)) != FALSE;
    CloseHandle(file);
    return ok;
}

bool IsSameLocalImage(const wchar_t* imageClient, DWORD clientLen, const wchar_t* expectedPath) {
    if (!imageClient || !clientLen || !expectedPath || !*expectedPath) return false;
    wchar_t canonicalPath[MAX_PATH]{};
    const DWORD expectedLen = GetFullPathNameW(expectedPath, MAX_PATH, canonicalPath, nullptr);
    if (expectedLen == 0 || expectedLen >= MAX_PATH) return false;
    if (CompareStringOrdinal(imageClient, static_cast<int>(clientLen),
                             canonicalPath, static_cast<int>(expectedLen), TRUE) != CSTR_EQUAL) {
        return false;
    }
    FILE_ID_INFO idClient{}, expectedId{};
    return IdentifyFileNoReparse(imageClient, idClient)
        && IdentifyFileNoReparse(canonicalPath, expectedId)
        && idClient.VolumeSerialNumber == expectedId.VolumeSerialNumber
        && std::memcmp(&idClient.FileId, &expectedId.FileId, sizeof(idClient.FileId)) == 0;
}

bool IsAllowedHotAttachClient(HANDLE pipe) {
    ULONG clientPid = 0;
    if (!GetNamedPipeClientProcessId(pipe, &clientPid) || clientPid == 0) return false;
    HANDLE proc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, clientPid);
    if (!proc) return false;
    wchar_t image[MAX_PATH]{};
    DWORD byteSize = MAX_PATH;
    const bool ok = IsSameProcessUser(proc)
        && MinimalClientIntegrity(proc)
        && QueryFullProcessImageNameW(proc, 0, image, &byteSize) != FALSE
        && byteSize > 0 && byteSize < MAX_PATH;
    CloseHandle(proc);
    if (!ok) return false;

    wchar_t hostImage[MAX_PATH]{};
    const DWORD hostLen = GetModuleFileNameW(nullptr, hostImage, MAX_PATH);
    if (hostLen == 0 || hostLen >= MAX_PATH) return false;

    if (IsSameLocalImage(image, byteSize, hostImage)) return true;

    const wchar_t* hostSep = std::wcsrchr(hostImage, L'\\');
    if (!hostSep) return false;
    const std::size_t dirLen = static_cast<std::size_t>(hostSep - hostImage + 1);
    wchar_t hostDir[MAX_PATH]{};
    if (dirLen >= MAX_PATH) return false;
    std::wmemcpy(hostDir, hostImage, dirLen);
    hostDir[dirLen] = L'\0';

    const auto checkInDirectory = [&](const wchar_t* exeName) {
        wchar_t candObj[MAX_PATH]{};
        if (_snwprintf_s(candObj, std::size(candObj), _TRUNCATE, L"%s%s", hostDir, exeName) < 0) return false;
        return IsSameLocalImage(image, byteSize, candObj);
    };
    return checkInDirectory(L"Dofus.exe")
        || checkInDirectory(L"Dofus.original.exe")
        || IsAuthorizedHotAttachClientExe(image, hostDir);
}

DWORD HandleHotAttachPipe(HANDLE pipe, void* buf, DWORD byteSize, bool writeBytes, DWORD timeoutMs) {
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!ov.hEvent) return 0;
    DWORD transferredCount = 0;
    BOOL ok = writeBytes ? WriteFile(pipe, buf, byteSize, &transferredCount, &ov)
                       : ReadFile(pipe, buf, byteSize, &transferredCount, &ov);
    if (!ok && GetLastError() == ERROR_IO_PENDING) {
        if (WaitForSingleObject(ov.hEvent, timeoutMs) != WAIT_OBJECT_0) {
            CancelIoEx(pipe, &ov);
        }
        ok = GetOverlappedResult(pipe, &ov, &transferredCount, TRUE);
    }
    CloseHandle(ov.hEvent);
    return ok ? transferredCount : 0;
}

bool IsStrictPositiveInt(const char* s, long minVal, long maxVal) {
    if (!s || !*s) return false;
    for (const char* p = s; *p; ++p) {
        if (*p < '0' || *p > '9') return false;
    }
    char* endPos = nullptr;
    const long v = std::strtol(s, &endPos, 10);
    return endPos && *endPos == '\0' && v >= minVal && v <= maxVal;
}

bool IsStrictAsciiToken(const char* s, std::size_t maxLen, bool allowBase64) {
    if (!s || !*s) return false;
    std::size_t len = 0;
    for (const char* p = s; *p; ++p, ++len) {
        if (len >= maxLen) return false;
        const unsigned char c = static_cast<unsigned char>(*p);
        const bool alnum = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        const bool isPunct = c == '.' || c == '_' || c == '-';
        const bool b64 = allowBase64 && (c == '+' || c == '/' || c == '=');
        if (!alnum && !isPunct && !b64) return false;
    }
    return len > 0;
}

using LauncherFields = decltype(SessionLauncherParams::valList);

bool DecodeLauncherFields(std::string_view request, LauncherFields& values) {
    if (request.find('\0') != std::string_view::npos) return false;
    for (auto& field : values) {
        const auto separator = request.find('\n');
        auto value = request.substr(0, separator);
        while (!value.empty() && value.back() == '\r') value.remove_suffix(1);
        if (value.empty() || value.size() >= field.size()) return false;
        std::memcpy(field.data(), value.data(), value.size());
        request.remove_prefix(separator == request.npos ? request.size() : separator + 1);
    }
    return IsStrictPositiveInt(values[0].data(), 1, 65535)
        && IsStrictAsciiToken(values[1].data(), 64, false)
        && IsStrictAsciiToken(values[2].data(), 64, false)
        && IsStrictPositiveInt(values[3].data(), 1, LONG_MAX)
        && IsStrictAsciiToken(values[4].data(), values[4].size() - 1, true);
}

bool FindAvailableSlot(int s) {
    return !sessionLauncherParams[s].isReady && !sessionLauncherParams[s].attempted
        && bootstraps[s].stateObj.load(std::memory_order_acquire) == BootstrapState::Available;
}

void PublishLauncherParameters(int s, const LauncherFields& values) {
    closedSessionErrors[s].store(nullptr, std::memory_order_release);
    sessionLauncherParams[s].valList = values;
    sessionLauncherParams[s].isReady = true;
    int destTarget = targetSessionCount.load(std::memory_order_acquire);
    while (s + 1 > destTarget
        && !targetSessionCount.compare_exchange_weak(destTarget, s + 1, std::memory_order_acq_rel)) {}
}

DWORD WINAPI HotAttachServerThread(LPVOID) {
    const wchar_t* kHotAttachPipeName = GetHostConfig().hotAttachPipeName;
    PSECURITY_DESCRIPTOR sd = CreateCurrentUserPipeSd();
    if (!sd) {
        Log("hot_attach=sddl_failed");
        return 0;
    }
    SECURITY_ATTRIBUTES sa{sizeof(SECURITY_ATTRIBUTES), sd, FALSE};
    // Require the first local pipe instance and reject remote clients.
    HANDLE pipe = CreateNamedPipeW(
        kHotAttachPipeName,
        PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
        PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
        1,
        256,
        2048,
        3000,
        &sa);
    LocalFree(sd);
    if (pipe == INVALID_HANDLE_VALUE) {
        Log("hot_attach=exclusive_pipe_failed");
        return 0;
    }

    HANDLE evtConnect = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!evtConnect) {
        CloseHandle(pipe);
        return 0;
    }

    for (;;) {
        ResetEvent(evtConnect);
        OVERLAPPED ovConnect{};
        ovConnect.hEvent = evtConnect;
        bool isConnected = ConnectNamedPipe(pipe, &ovConnect) != FALSE;
        if (!isConnected) {
            const DWORD err = GetLastError();
            if (err == ERROR_PIPE_CONNECTED) {
                isConnected = true;
            } else if (err == ERROR_IO_PENDING) {
                DWORD dummy = 0;
                isConnected = WaitForSingleObject(evtConnect, INFINITE) == WAIT_OBJECT_0
                    && GetOverlappedResult(pipe, &ovConnect, &dummy, FALSE) != FALSE;
            }
        }
        if (isConnected) {
            char scratchBuf[1600]{};
            ScopedZeroMemory zeroBuf(scratchBuf, sizeof(scratchBuf));
            LauncherFields valList{};
            ScopedZeroMemory zeroValGuard(valList.data(), sizeof(valList));
            char response[64] = "ERR\n";

            if (IsAllowedHotAttachClient(pipe)) {
                DWORD total = 0;
                const ULONGLONG deadlineMs = GetTickCount64() + 3000ULL;
                while (total + 1 < sizeof(scratchBuf)) {
                    const ULONGLONG nowTick = GetTickCount64();
                    if (nowTick >= deadlineMs) break;
                    const DWORD remainingBytes = static_cast<DWORD>(deadlineMs - nowTick);
                    const DWORD bytesRead = HandleHotAttachPipe(pipe, scratchBuf + total,
                        static_cast<DWORD>(sizeof(scratchBuf) - 1 - total), false, remainingBytes);
                    if (bytesRead == 0) break;
                    total += bytesRead;
                    int linesList = 0;
                    for (DWORD i = 0; i < total; ++i) {
                        if (scratchBuf[i] == '\n') ++linesList;
                    }
                    if (linesList >= 5) break;
                }
                if (DecodeLauncherFields({scratchBuf, total}, valList)) {
                    int chosenSlot = -1;
                    AcquireSRWLockExclusive(&hotAttachLock);
                    for (int s = 1; s < MAX_SESSIONS && hotAttachActive.load(std::memory_order_acquire); ++s) {
                        if (FindAvailableSlot(s)) {
                            PublishLauncherParameters(s, valList);
                            chosenSlot = s;
                            break;
                        }
                    }
                    ReleaseSRWLockExclusive(&hotAttachLock);
                    if (chosenSlot >= 1) {
                        _snprintf_s(response, sizeof(response), _TRUNCATE, "OK:%lu:%c\n",
                                    GetCurrentProcessId(), SessionLetter(chosenSlot));
                        char msg[96]{};
                        _snprintf_s(msg, sizeof(msg), _TRUNCATE, "hot_attach=received session=%c",
                                    SessionLetter(chosenSlot));
                        Log(msg);
                    } else {
                        _snprintf_s(response, sizeof(response), _TRUNCATE, "FULL\n");
                    }
                }
            } else {
                Log("hot_attach=client_rejected");
            }
            HandleHotAttachPipe(pipe, response, static_cast<DWORD>(std::strlen(response)), true, 2000);
        }
        DisconnectNamedPipe(pipe);
    }
}

} // namespace


bool StageFirstLauncherAccount(std::string_view request) {
    LauncherFields values{};
    ScopedZeroMemory zeroValues(values.data(), sizeof(values));
    if (!IsNeutralUnityHost() || !DecodeLauncherFields(request, values)) return false;

    // Reserve the first visible slot before the named pipe can admit later launches.
    constexpr int firstView = FIRST_SECONDARY_SESSION;
    AcquireSRWLockExclusive(&hotAttachLock);
    const bool staged = !hotAttachActive.load(std::memory_order_acquire) && FindAvailableSlot(firstView);
    if (staged) PublishLauncherParameters(firstView, values);
    ReleaseSRWLockExclusive(&hotAttachLock);
    return staged;
}

void StartHotAttachServer() {
    if (hotAttachActive.load(std::memory_order_acquire)) return;
    char fieldVal[16]{};
    const DWORD len = GetEnvironmentVariableA(GetHostConfig().hotAttachEnvVarA, fieldVal, static_cast<DWORD>(sizeof(fieldVal)));
    if (len == 0 || fieldVal[0] != '1') return;
    hotAttachActive.store(true, std::memory_order_release);
    HANDLE h = CreateThread(nullptr, 0, HotAttachServerThread, nullptr, 0, nullptr);
    if (h) {
        CloseHandle(h);
        Log("hot_attach=listening");
    } else {
        hotAttachActive.store(false, std::memory_order_release);
        Log("hot_attach=thread_start_failed");
    }
    OnHotAttachServerStarted();
}

static std::atomic<int> lastAccountsRevision{0};

bool HasPendingAccountRequest() {
    return ReadRequestedAccountRevision() > lastAccountsRevision.load(std::memory_order_acquire);
}

static void ImportRequestedAccounts(ULONGLONG now) {
    const int revision = ReadRequestedAccountRevision();
    const int handled = lastAccountsRevision.load(std::memory_order_acquire);
    if (revision <= handled) return;

    static ULONGLONG nextAttempt = 0;
    static ULONGLONG deadline = 0;
    if (now < nextAttempt) return;
    if (!deadline) deadline = now + LINK_DELAY_MS;
    nextAttempt = now + 250;

    std::array<AddedAccountLaunch, MAX_SECONDARY_SESSIONS> accounts{};
    ScopedZeroMemory zeroAccounts(accounts.data(), sizeof(accounts));
    std::uint16_t slotMask = 0;
    const bool received = ReadPendingAccounts(slotMask, accounts.data());
    if (received || now >= deadline) {
        if (received) {
            constexpr std::uint16_t validMask = static_cast<std::uint16_t>(((1u << MAX_SESSIONS) - 1u) & ~1u);
            if ((slotMask & ~validMask) == 0) {
                std::size_t index = 0;
                AcquireSRWLockExclusive(&hotAttachLock);
                for (int slot = FIRST_SECONDARY_SESSION; slot < MAX_SESSIONS; ++slot) {
                    if ((slotMask & (1u << slot)) == 0) continue;
                    const auto& account = accounts[index++];
                    const auto state = bootstraps[slot].stateObj.load(std::memory_order_acquire);
                    const bool reusable = (state == BootstrapState::Available || state == BootstrapState::Stopped)
                        && !sessionLauncherParams[slot].isReady;
                    if (!reusable) continue;

                    const bool valid = std::all_of(account.launchFields.begin(), account.launchFields.end(), [](const auto& field) {
                        return field[0] && std::memchr(field.data(), 0, field.size());
                    }) && LoadAddedAccountProfile(slot, account);
                    if (valid) {
                        closedSessionErrors[slot].store(nullptr, std::memory_order_release);
                        if (bootstraps[slot].errorHandle) {
                            viewApi.release(bootstraps[slot].errorHandle);
                            bootstraps[slot].errorHandle = nullptr;
                        }
                        sessionLauncherParams[slot].valList = account.launchFields;
                        sessionLauncherParams[slot].attempted = false;
                        sessionLauncherParams[slot].isReady = true;
                        bootstraps[slot].stateObj.store(BootstrapState::Available, std::memory_order_release);
                        int destTarget = targetSessionCount.load(std::memory_order_acquire);
                        while (slot + 1 > destTarget
                            && !targetSessionCount.compare_exchange_weak(destTarget, slot + 1, std::memory_order_acq_rel)) {}
                    } else {
                        bootstraps[slot].stateObj.store(BootstrapState::Stopping, std::memory_order_release);
                    }
                }
                ReleaseSRWLockExclusive(&hotAttachLock);
            }
        }
        lastAccountsRevision.store(revision, std::memory_order_release);
        deadline = 0;
        Log(received ? "host=account_batch_received" : "host=account_batch_unavailable");
    }
}

void StartFromLauncher() {
    static bool readVars = false;
    static ULONGLONG hostLinkDeadlineMs = 0;
    if (!bootstrapApiReady || !worldApiReady || !primaryHandle
        || (requestedAccountContexts && !accountsApiReady)) {
        return;
    }
    const auto nowTick = GetTickCount64();
    if (!hostLinkDeadlineMs) hostLinkDeadlineMs = nowTick + LINK_DELAY_MS;
    const bool hostLink = PrimaryLinkParameters() != nullptr;
    if (!hostLink && (hotAttachActive || nowTick < hostLinkDeadlineMs)) return;

    if (!readVars) {
        readVars = true;
        ReadHostSecondarySessionsFromEnv();
        if (!hostLink) {
            AcquireSRWLockExclusive(&hotAttachLock);
            for (int s = 1; s < MAX_SESSIONS; ++s) {
                SecureZeroMemory(sessionLauncherParams[s].valList.data(), sizeof(sessionLauncherParams[s].valList));
                sessionLauncherParams[s].isReady = false;
                if (IsNeutralUnityHost() && s < targetSessionCount) bootstraps[s].stateObj = BootstrapState::Stopping;
            }
            ReleaseSRWLockExclusive(&hotAttachLock);
            ReleasePrimaryParameters();
            Log("session=primary_link_unavailable");
            return;
        }
    }

    if (IsNeutralUnityHost()) ImportRequestedAccounts(nowTick);

    // Serialize startup so only one session binds or composes at a time.
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        const auto e = bootstraps[s].stateObj.load(std::memory_order_acquire);
        if (e == BootstrapState::Linking || e == BootstrapState::WaitingForUi
            || e == BootstrapState::Composing || e == BootstrapState::Stopping) {
            return;
        }
    }

    int nextObj = -1;
    std::array<std::array<char, 256>, 5> valuesCopy{};
    AcquireSRWLockExclusive(&hotAttachLock);
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        if (sessionLauncherParams[s].isReady && !sessionLauncherParams[s].attempted
            && bootstraps[s].stateObj == BootstrapState::Available) {
            nextObj = s;
            valuesCopy = sessionLauncherParams[s].valList;
            sessionLauncherParams[s].attempted = true;
            sessionLauncherParams[s].isReady = false;
            SecureZeroMemory(sessionLauncherParams[s].valList.data(), sizeof(sessionLauncherParams[s].valList));
            break;
        }
    }
    ReleaseSRWLockExclusive(&hotAttachLock);
    if (nextObj < 0) {
        if (!hotAttachActive && !IsNeutralUnityHost()) ReleasePrimaryParameters();
        return;
    }
    closedSessionErrors[nextObj].store(nullptr, std::memory_order_release);
    if (bootstraps[nextObj].errorHandle) {
        viewApi.release(bootstraps[nextObj].errorHandle);
        bootstraps[nextObj].errorHandle = nullptr;
    }

    const char* fieldsList[]{"port", "name", "release", "instanceId", "hash"};
    bool isComplete = true;
    void* reference = nullptr;
    bool launched = false;
    __try {
        void* parameters = pointerApi.allocObject(bootstrapApi.paramsClass);
        reference = parameters ? viewApi.keep(parameters, false) : nullptr;
        if (reference) {
            void* exception = nullptr;
            pointerApi.invoke(viewApi.method(bootstrapApi.paramsClass, ".ctor", 0), parameters, nullptr, &exception);
            for (size_t i = 0; i < 5 && isComplete && !exception; ++i) {
                void* fieldPtr = api.classGetFieldFromName(bootstrapApi.paramsClass, fieldsList[i]);
                if (!fieldPtr) {
                    isComplete = false;
                } else if (i == 0 || i == 3) {
                    char* endPos = nullptr;
                    const long itemCount = std::strtol(valuesCopy[i].data(), &endPos, 10);
                    isComplete = endPos && *endPos == '\0' && itemCount > 0 && (i != 0 || itemCount <= 65535);
                    if (isComplete) {
                        const int intVal = static_cast<int>(itemCount);
                        bootstrapApi.writeField(parameters, fieldPtr, const_cast<int*>(&intVal));
                    }
                } else {
                    bootstrapApi.writeRefField(parameters, fieldPtr, bootstrapApi.str(valuesCopy[i].data()));
                }
            }
            launched = isComplete && !exception && StartSecondaryLink(nextObj, parameters);
        }
    } __finally {
        SecureZeroMemory(valuesCopy.data(), sizeof(valuesCopy));
        if (reference) viewApi.release(reference);
    }
    char msg[96]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "session=%s session=%c",
                launched ? "launcher_auth_forwarded" : "launcher_auth_rejected",
                SessionLetter(nextObj));
    if (launched) LogVerbose(msg);
    else Log(msg);
    if (!launched && IsNeutralUnityHost()) bootstraps[nextObj].stateObj = BootstrapState::Stopping;
}


bool ConstructObject(void*& objPtr, void* clsPtr, const void* ctorMethod, const char* nameStr) {
    objPtr = pointerApi.allocObject(clsPtr);
    if (!objPtr) {
        return false;
    }
    void* arguments[]{bootstrapApi.str(nameStr)};
    void* exception = nullptr;
    pointerApi.invoke(ctorMethod, objPtr, arguments, &exception);
    return !exception;
}


void* UnityType(void* clsPtr) {
    return bootstrapApi.objectType(bootstrapApi.classType(clsPtr));
}


PreparingCompositor PrepareSecondaryCompositor(int s) {
    if (!IsSecondarySession(s)) return PreparingCompositor::Refused;
    auto& bootstrap = bootstraps[s];
    if (!entityFactoryApiReady) {
        bootstrap.step = "entity_renderer";
        return PreparingCompositor::Refused;
    }
    bootstrap.step = "find_primary_ui";
    const auto source = ReadViewSource();
    if (!source) return PreparingCompositor::Waiting;
    void* hostCamera = source->camera;
    bootstrap.hostDocument = source->document;
    bootstrap.step = "create_ui";
    void* exception = nullptr;
    if (!ConstructObject(exception, bootstrapApi.exceptionClass, bootstrapApi.exceptionCtor,
                        "La session secondaire a interrompu sa composition.")) {
        return PreparingCompositor::Refused;
    }
    bootstrap.errorHandle = viewApi.keep(exception, false);
    char uiName[32]{};
    char camName[32]{};
    char compName[32]{};
    _snprintf_s(uiName, sizeof(uiName), _TRUNCATE, "Interface Dofus %c", SessionLetter(s));
    _snprintf_s(camName, sizeof(camName), _TRUNCATE, "Camera Dofus %c", SessionLetter(s));
    _snprintf_s(compName, sizeof(compName), _TRUNCATE, "Compositeur Dofus %c", SessionLetter(s));
    if (!bootstrap.errorHandle
        || !ConstructObject(bootstrap.uiObject, bootstrapApi.objectClass, bootstrapApi.objectCtor, uiName)
        || !ConstructObject(bootstrap.secondaryCameraObject, bootstrapApi.objectClass, bootstrapApi.objectCtor, camName)) {
        return PreparingCompositor::Refused;
    }
    if (!PrepareViewGraphics(s, bootstrap, *source)) return PreparingCompositor::Refused;
    bootstrap.step = "create_physics_scene";
    if (!OpenSecondaryWorld(s, hostCamera)) {
        return PreparingCompositor::Refused;
    }
    worldApi.moveObjectToScene(bootstrap.uiObject, sessionRenders[s].scene, nullptr);
    worldApi.moveObjectToScene(bootstrap.secondaryCameraObject, sessionRenders[s].scene, nullptr);
    if (worldApi.objectScene(bootstrap.uiObject, nullptr) != sessionRenders[s].scene
        || worldApi.objectScene(bootstrap.secondaryCameraObject, nullptr) != sessionRenders[s].scene
        || !VerifyDisjointObjectMasks(s, hostCamera, bootstrap.uiObject)
        || !OpenSecondaryViewsRoot(s)) {
        Log("world=culling_masks_overlap");
        return PreparingCompositor::Refused;
    }
    LogVerbose("world=culling_masks_disjoint");
    bootstrap.step = "configure_document";
    ActivateViewGraphics(bootstrap);

    bootstrap.step = "create_compositor";
    if (!ConstructObject(bootstrap.compositorObject, bootstrapApi.objectClass, bootstrapApi.objectCtor, compName)) {
        return PreparingCompositor::Refused;
    }
    bootstrapApi.setObjectActive(bootstrap.compositorObject, false, nullptr);
    bootstrap.compObj = bootstrapApi.addComponent(bootstrap.compositorObject,
                                                     UnityType(sessionApi.compositorClass), nullptr);
    if (!IsInstanceAlive(bootstrap.compObj, sessionApi.compositorClass)) {
        return PreparingCompositor::Refused;
    }
    bootstrapApi.keepObject(bootstrap.compositorObject, nullptr);
    bootstrap.deadlineMs = GetTickCount64() + COMPOSITION_DELAY_MS;
    bootstrap.stateObj = BootstrapState::Composing;
    bootstrap.step = "activate_compositor";
    bootstrapApi.setObjectActive(bootstrap.compositorObject, true, nullptr);
    return bootstrap.stateObj == BootstrapState::Composing || bootstrap.stateObj == BootstrapState::Running
        ? PreparingCompositor::Started : PreparingCompositor::Refused;
}


bool ConnectSecondaryCompositor(int s, void* compObj, void* progress) {
    if (!IsSecondarySession(s)) return false;
    auto& bootstrap = bootstraps[s];
    if (bootstrap.stateObj != BootstrapState::Composing || !progress) {
        return false;
    }
    bootstrap.step = "attach_compositor";
    bootstrap.progress = ReferenceField(progress, api.objectGetClass(progress), symbols::Session_LoadingScreenProgressField);
    if (viewApi.isAlive(bootstrap.progress, nullptr)) {
        void* canvas = bootstrapApi.getComponent(bootstrap.progress, UnityType(bootstrapApi.canvasClass), nullptr);
        if (!IsInstanceAlive(canvas, bootstrapApi.canvasClass)) {
            return false;
        }
        bootstrapApi.canvasCamera(canvas, bootstrap.secondaryCamera, nullptr);
        bootstrapApi.canvasRenderMode(canvas, 1, nullptr); // ScreenSpaceCamera
        if (worlds[s].created && IsSceneAvailable(sessionRenders[s].scene)
            && worldApi.objectScene(bootstrap.progress, nullptr) != sessionRenders[s].scene) {
            worldApi.moveObjectToScene(bootstrap.progress, sessionRenders[s].scene, nullptr);
        }
    }
    if (!RegisterSecondarySession(s, compObj, bootstrap.hostDocument, bootstrap.secondaryDocument, bootstrap.link)) {
        return false;
    }
    bootstrap.step = "open_window";
    void* hostCamera = viewApi.target(sessionRenders[0].camera);
    return OpenView(s, compObj, hostCamera,
                    sessionApi.documentPanelSettings(bootstrap.hostDocument, nullptr), bootstrap.secondaryCamera, bootstrap.secondaryPanel);
}


void StopBootstrap(int s) {
    if (!IsSecondarySession(s)) return;
    // Flush account and character settings while the session services are still available.
    SaveClosedSessionOptions(s);
    for (auto& cont : sessionOptionContainers[s]) {
        if (cont.reference) {
            viewApi.release(cont.reference);
            cont.reference = nullptr;
        }
        for (auto& opt : cont.options) {
            if (opt.reference) viewApi.release(opt.reference);
        }
        cont.options.clear();
    }
    auto& bootstrap = bootstraps[s];
    bootstrap.stateObj = BootstrapState::Stopped;
    if (bootstrap.errorHandle) {
        closedSessionErrors[s].store(viewApi.target(bootstrap.errorHandle), std::memory_order_release);
    }
    // Remove only this panel's keys before detaching its UI. After WM_CLOSE, the view
    // handle may be gone, but PanelSettings still exposes the panel.
    void* closedPanel = CurrentSecondaryPanel(s);
    if (!closedPanel && pointerApiReady && viewApi.isAlive(bootstrap.secondaryPanel, nullptr)
        && IsInstanceAlive(bootstrap.secondaryPanel, viewApi.panelClass)) {
        void* candObj = pointerApi.panelObj(bootstrap.secondaryPanel, nullptr);
        if (candObj) {
            bool sharedWithOther = false;
            for (int k = 1; k < MAX_SESSIONS; ++k) {
                if (k != s && CurrentSecondaryPanel(k) == candObj) {
                    sharedWithOther = true;
                    break;
                }
            }
            if (!sharedWithOther) closedPanel = candObj;
        }
    }
    const std::uint32_t removedCount = closedPanel ? PurgePanelVisualElementDicts(closedPanel) : 0;
    {
        char msgPv[112]{};
        _snprintf_s(msgPv, sizeof(msgPv), _TRUNCATE,
                    "session=ui_cache_purged session=%c panel=%d removed=%u",
                    SessionLetter(s), closedPanel ? 1 : 0, removedCount);
        LogVerbose(msgPv);
    }
    if (views[s].textureHandle) {
        ReleaseView(s);
    }
    MuteClosedSessionAudio(s);
    ReleaseKeyboard(s);
    for (void* objPtr : {bootstrap.compositorObject, bootstrap.uiObject, bootstrap.secondaryCameraObject, bootstrap.progress}) {
        if (viewApi.isAlive(objPtr, nullptr)) {
            bootstrapApi.setObjectActive(objPtr, false, nullptr);
            viewApi.destroyObject(objPtr, nullptr);
        }
    }
    if (bootstrap.viewportHandle) {
        viewApi.release(bootstrap.viewportHandle);
        bootstrap.viewportHandle = nullptr;
    }
    if (secondaryEowServices[s]) {
        viewApi.release(secondaryEowServices[s]);
        secondaryEowServices[s] = nullptr;
    }
    ResetSequenceSweep(s);
    if (secondaryGphServices[s]) {
        viewApi.release(secondaryGphServices[s]);
        secondaryGphServices[s] = nullptr;
    }
    if (secondaryExuServices[s]) {
        viewApi.release(secondaryExuServices[s]);
        secondaryExuServices[s] = nullptr;
    }
    if (hhHealthRegenSessions[s]) {
        viewApi.release(hhHealthRegenSessions[s]);
        hhHealthRegenSessions[s] = nullptr;
    }
    if (tuGlobalsSnapshot[s]) {
        viewApi.release(tuGlobalsSnapshot[s]);
        tuGlobalsSnapshot[s] = nullptr;
    }
    tuRefractionFlag[s] = 0;
    ReleaseDeferredNetworkQueue(s);
    unifiedEowCamera[s] = false;
    CloseSecondaryWorld(s);
    ReleaseEntityFactories(s);
    for (void* asset : {bootstrap.secondaryPanel, bootstrap.texture}) {
        if (viewApi.isAlive(asset, nullptr)) {
            viewApi.destroyObject(asset, nullptr);
        }
    }
    if (bootstrap.link) {
        sessionApi.closeLink(bootstrap.link, nullptr);
    }
    if (IsNeutralUnityHost()) NotifyNeutralUnityHostClosing(s);
    OnSessionSlotClosed(s);
    for (void* handle : {bootstrap.linkHandle, bootstrap.taskHandle}) {
        if (handle) {
            viewApi.release(handle);
        }
    }
    bootstrap.linkHandle = nullptr;
    bootstrap.taskHandle = nullptr;

    // Unpublish the session before releasing its strong references.
    if (secondaryOptions) {
        InterlockedExchangePointer(&secondaryOptions[s - 1].bus, nullptr);
        InterlockedExchangePointer(&secondaryOptions[s - 1].viewsParent, nullptr);
        ResetSessionOptions(s);
    }
    // Pinned UI roots and layers keep the entire closed scene reachable.
    if (viewsParentHandle[s]) {
        viewApi.release(viewsParentHandle[s]);
        viewsParentHandle[s] = nullptr;
    }
    ReleaseSecondaryLayers(s);
    publishedSessions[s].store(nullptr, std::memory_order_release);
    for (void*& ref : secondarySessions[s].references) {
        if (ref) {
            viewApi.release(ref);
            ref = nullptr;
        }
    }
    secondarySessions[s].compObj = nullptr;
    secondarySessions[s].bus = nullptr;
    secondarySessions[s].link = nullptr;
    secondarySessions[s].rootNode = nullptr;
    secondarySessions[s].hostDocument = nullptr;
    secondarySessions[s].secondaryDocument = nullptr;

    // Boehm scans the DLL's data segment conservatively. Clear stale pointers even
    // outside hot attach so the compositor and its service registry can be collected.
    bootstrap.deadlineMs = 0;
    bootstrap.nextUiRetryMs = 0;
    bootstrap.link = nullptr;
    bootstrap.task = {};
    bootstrap.uiObject = nullptr;
    bootstrap.secondaryCameraObject = nullptr;
    bootstrap.compositorObject = nullptr;
    bootstrap.compObj = nullptr;
    bootstrap.hostDocument = nullptr;
    bootstrap.secondaryDocument = nullptr;
    bootstrap.secondaryCamera = nullptr;
    bootstrap.secondaryPanel = nullptr;
    bootstrap.texture = nullptr;
    bootstrap.progress = nullptr;
    bootstrap.step = nullptr;

    // A later launch can reuse the slot once its previous parameters are cleared.
    if (hotAttachActive.load(std::memory_order_acquire)) {
        AcquireSRWLockExclusive(&hotAttachLock);
        SecureZeroMemory(sessionLauncherParams[s].valList.data(), sizeof(sessionLauncherParams[s].valList));
        sessionLauncherParams[s].isReady = false;
        sessionLauncherParams[s].attempted = false;
        bootstrap.stateObj.store(BootstrapState::Available, std::memory_order_release);
        ReleaseSRWLockExclusive(&hotAttachLock);
    }

    char msg[80]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE, "session=closed session=%c", SessionLetter(s));
    Log(msg);
}


void AdvanceBootstrap(void* compObj) {
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        auto& bootstrap = bootstraps[s];
        if (compObj == bootstrap.compObj && bootstrap.stateObj == BootstrapState::Composing) {
            if (void* fieldPtr = api.classGetFieldFromName(sessionApi.compositorClass, "isRunning")) {
                bool enService = false;
                api.fieldGetValue(compObj, fieldPtr, &enService);
                if (enService && publishedSessions[s].load(std::memory_order_acquire) && views[s].window) {
                    bootstrap.stateObj = BootstrapState::Running;
                    char msg[96]{};
                    _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                                "session=ready session=%c", SessionLetter(s));
                    Log(msg);
                }
            }
            return;
        }
    }
    if (compObj != viewApi.target(primaryHandle)) {
        return;
    }
    const auto nowTick = GetTickCount64();
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        auto& bootstrap = bootstraps[s];
        if (bootstrap.stateObj == BootstrapState::Available || bootstrap.stateObj == BootstrapState::Stopped) {
            continue;
        }
        if (bootstrap.stateObj == BootstrapState::Linking) {
            bootstrap.step = "open_link";
            const int stateObj = bootstrapApi.taskState(&bootstrap.task, nullptr);
            if (stateObj == 0 && nowTick < bootstrap.deadlineMs) {
                continue;
            }
            if (stateObj != 0) {
                bootstrapApi.taskResult(&bootstrap.task, nullptr);
                if (bootstrap.taskHandle) {
                    viewApi.release(bootstrap.taskHandle);
                    bootstrap.taskHandle = nullptr;
                }
                if (sessionApi.isLinkOpen(bootstrap.link, nullptr)) {
                    LogVerbose("session=link_opened");
                    bootstrap.stateObj = BootstrapState::WaitingForUi;
                    bootstrap.deadlineMs = nowTick + COMPOSITION_DELAY_MS;
                }
            }
            if (bootstrap.stateObj == BootstrapState::Linking) {
                Log("session=link_failed");
                bootstrap.stateObj = BootstrapState::Stopping;
            }
        }
        if (bootstrap.stateObj == BootstrapState::WaitingForUi) {
            if (nowTick >= bootstrap.deadlineMs) {
                Log("session=primary_ui_unavailable");
            } else {
                if (nowTick < bootstrap.nextUiRetryMs) continue;
                bootstrap.nextUiRetryMs = nowTick + 100;
                if (PrepareSecondaryCompositor(s) != PreparingCompositor::Refused) continue;
                Log("session=composition_rejected");
            }
            bootstrap.stateObj = BootstrapState::Stopping;
        }
        if (bootstrap.stateObj == BootstrapState::Stopping
            || (bootstrap.stateObj == BootstrapState::Composing && nowTick >= bootstrap.deadlineMs)
            || ((bootstrap.stateObj == BootstrapState::Composing || bootstrap.stateObj == BootstrapState::Running)
                && publishedSessions[s].load(std::memory_order_acquire) && !views[s].textureHandle)) {
            StopBootstrap(s);
        }
    }
}


void BindChatProvider(void* provider, int s) {
    if (!IsSecondarySession(s) || !provider || api.objectGetClass(provider) != sessionApi.chatProviderClass) {
        return;
    }
    AcquireSRWLockExclusive(&chatLock);
    SessionChatProvider* availSlot = nullptr;
    for (auto& entryItem : chatProviders) {
        void* objPtr = entryItem.reference ? viewApi.target(entryItem.reference) : nullptr;
        if (objPtr == provider) {
            entryItem.session = s;
            ReleaseSRWLockExclusive(&chatLock);
            return;
        }
        if (!objPtr && !availSlot) {
            availSlot = &entryItem;
        }
    }
    bool registered = false;
    if (availSlot) {
        if (availSlot->reference) {
            viewApi.release(availSlot->reference);
        }
        availSlot->reference = viewApi.keepWeak(provider, false);
        availSlot->session = s;
        registered = availSlot->reference != nullptr;
    }
    if (!registered) {
        unownedChatCount.store(true, std::memory_order_release);
    }
    ReleaseSRWLockExclusive(&chatLock);
}


int SessionFromChatProvider(void* provider) {
    int session = 0;
    AcquireSRWLockShared(&chatLock);
    for (const auto& entryItem : chatProviders) {
        if (entryItem.reference && viewApi.target(entryItem.reference) == provider) {
            session = entryItem.session;
            break;
        }
    }
    ReleaseSRWLockShared(&chatLock);
    return session;
}


void* ScreenWithRoot(void* (*original)(const void*), const void* methodInfo, void* rootNode) {
    void* prevValue = currentLoadingRoot;
    currentLoadingRoot = rootNode;
    void* result = nullptr;
    __try {
        result = original(methodInfo);
    } __finally {
        currentLoadingRoot = prevValue;
    }
    return result;
}


std::uintptr_t HandleUiCall(SessionCall call, void* argument, void* owner,
                             const void* original, const void* methodInfo) {
    if (call == SessionCall::ViewRootLayer) {
        void* layerObj = reinterpret_cast<void* (*)(void*, const void*)>(original)(argument, methodInfo);
        if (layerObj && owner && uiApiReady && secondaryOptions) {
            void* ownerBus = ReferenceField(owner, api.objectGetClass(owner), symbols::Ui_ViewHubBusField);
            if (ownerBus) {
                for (int s = 1; s < MAX_SESSIONS; ++s) {
                    auto* opt = &secondaryOptions[s - 1];
                    void* bus = InterlockedCompareExchangePointer(&opt->bus, nullptr, nullptr);
                    if (!bus || bus != ownerBus) continue;
                    const auto* layout = static_cast<const UiLayout*>(
                        InterlockedCompareExchangePointer(&opt->layout, nullptr, nullptr));
                    if (!layout) break;
                    for (size_t i = 0; i < layout->originalLayers.size(); ++i) {
                        if (layout->originalLayers[i] == layerObj) {
                            if (!secondaryDefaultLayerObserved.exchange(true, std::memory_order_relaxed)) {
                                LogVerbose("ui=default_layer_attached");
                            }
                            return reinterpret_cast<std::uintptr_t>(layout->visualLayers[i]);
                        }
                    }
                    break;
                }
            }
        }
        return reinterpret_cast<std::uintptr_t>(layerObj);
    }
    const bool onUnityThread = uiApiReady && owner && GetCurrentThreadId() == mainThread;
    const unsigned serviceIdx = static_cast<unsigned>(call) - static_cast<unsigned>(SessionCall::LayersRoot);
    if (onUnityThread && serviceIdx < uiApi.services.size()) {
        const auto& service = uiApi.services[serviceIdx];
        void* bus = nullptr;
        if (api.objectGetClass(owner) == service.clsPtr) api.fieldGetValue(owner, service.busField, &bus);
        if (bus) {
            for (int s = 1; s < MAX_SESSIONS; ++s) {
                const auto* session = publishedSessions[s].load(std::memory_order_acquire);
                if (session && bus == session->bus) {
                    if (call == SessionCall::TooltipsDocument && uiApi.viewportCameraField
                        && uiApi.viewportApplyRect && uiApi.viewportLayoutBars) {
                        // This callback runs before the controller assigns its camera and creates the masks.
                        // Defer all layout work until the view update on the Unity thread.
                        auto& handle = bootstraps[s].viewportHandle;
                        if (handle) viewApi.release(handle);
                        handle = viewApi.keepWeak(owner, false);
                        views[s].viewportPending = handle != nullptr;
                    }
                    if (call != SessionCall::LayersRoot) return reinterpret_cast<std::uintptr_t>(session->secondaryDocument);
                    if (!secondaryLayersRootObserved) {
                        secondaryLayersRootObserved = true;
                        LogVerbose("ui=layer_root_attached");
                    }
                    return reinterpret_cast<std::uintptr_t>(session->rootNode);
                }
            }
        }
    }
    if (call == SessionCall::LayersRoot) {
        return reinterpret_cast<std::uintptr_t (*)(void*, const void*)>(original)(argument, methodInfo);
    }
    return reinterpret_cast<std::uintptr_t (*)(const void*)>(original)(methodInfo);
}


static bool IsShopOrBakConfirmation(void* loader, void* loaderClass, void* hubClass) {
    if (!hubClass || std::strcmp(api.classGetName(hubClass), symbols::Ui_ViewHubClass) != 0) return false;
    void* viewIdField = api.classGetFieldFromName(loaderClass, symbols::Ui_ViewLoaderIdField);
    if (!viewIdField) return false;

    constexpr std::int32_t shopConfirmPurchase = 2;
    constexpr std::int32_t webBakPopup = 8;
    std::int32_t viewId = -1; // frk.TradeUi on the gmg hub.
    api.fieldGetValue(loader, viewIdField, &viewId);
    return viewId == shopConfirmPurchase || viewId == webBakPopup;
}


void LoadViewWithLayer(void* loaderObj, void* asset, const void* original, const void* methodInfo) {
    void* hub = nullptr;
    void* popupLayerField = nullptr;
    const UiLayout* layout = nullptr;
    int session = UNKNOWN_SESSION;
    if (uiApiReady && loaderObj && GetCurrentThreadId() == mainThread) {
        void* clsPtr = api.objectGetClass(loaderObj);
        hub = ReferenceField(loaderObj, clsPtr, symbols::Ui_ViewLoaderHubField);
        void* hubClass = hub ? api.objectGetClass(hub) : nullptr;
        void* bus = hub ? ReferenceField(hub, hubClass, symbols::Ui_ViewHubBusField) : nullptr;
        session = SessionFromVisualBus(bus);
        if (IsValidSession(session) && IsShopOrBakConfirmation(loaderObj, clsPtr, hubClass)) {
            popupLayerField = api.classGetFieldFromName(clsPtr, symbols::Ui_ViewLoaderPopupLayerField);
        }
        if (IsSecondarySession(session)) {
            auto* opt = SessionOptionsFor(session);
            layout = opt ? static_cast<const UiLayout*>(
                InterlockedCompareExchangePointer(&opt->layout, nullptr, nullptr)) : nullptr;
            void* layerField = api.classGetFieldFromName(clsPtr, symbols::Ui_ViewLoaderPopupLayerField);
            void* layerObj = nullptr;
            if (layerField) api.fieldGetValue(loaderObj, layerField, &layerObj);
            if (layerObj && layout) {
                const auto foundObj = std::find(layout->originalLayers.begin(), layout->originalLayers.end(), layerObj);
                if (foundObj != layout->originalLayers.end()) {
                    const size_t index = static_cast<size_t>(foundObj - layout->originalLayers.begin());
                    bootstrapApi.writeRefField(loaderObj, layerField, layout->visualLayers[index]);
                    if (!secondaryExplicitLayerObserved) {
                        secondaryExplicitLayerObserved = true;
                        LogVerbose("ui=explicit_view_layer_attached");
                    }
                }
            }
        }
    }
    static thread_local int uiLoadDepth = 0;
    const bool onUnityThread = GetCurrentThreadId() == mainThread;
    const bool uiLoadSlot = onUnityThread && uiLoadDepth == 0;
    const std::uint64_t tUiLoad = (uiLoadSlot || (onUnityThread && IsPerfEnabled())) ? PerfClock() : 0;
    if (onUnityThread) ++uiLoadDepth;
    const auto prevVal = EnterVisualContext(session);
    __try {
        if (popupLayerField) {
            // WebBase opens on RootPopup before character options load. Its dialogs would
            // appear behind it on RootMedium. Set the layer before the loader caches the view.
            constexpr std::size_t rootPopupIndex = 6;
            void* popupLayer = layout ? layout->visualLayers[rootPopupIndex] : nullptr;
            if (session == 0 && ActiveLayerSlot() == 0) {
                pointerApi.readStatic(uiApi.layerFields[rootPopupIndex], &popupLayer);
            }
            if (popupLayer) bootstrapApi.writeRefField(loaderObj, popupLayerField, popupLayer);
        }
        reinterpret_cast<void (*)(void*, void*, const void*)>(original)(loaderObj, asset, methodInfo);
    } __finally {
        LeaveVisualContext(prevVal);
        if (GetCurrentThreadId() == mainThread && uiLoadDepth > 0) --uiLoadDepth;
        if (uiLoadSlot) AddPerfSection(PerfSection::UiLoad, tUiLoad);
        if (tUiLoad && IsPerfEnabled() && GetCurrentThreadId() == mainThread) {
            char detail[96]{};
            const char* hubName = hub ? api.classGetName(api.objectGetClass(hub)) : "?";
            std::int32_t viewId = -1;
            if (loaderObj) {
                void* cls = api.objectGetClass(loaderObj);
                if (void* idField = api.classGetFieldFromName(cls, symbols::Ui_ViewLoaderIdField)) {
                    api.fieldGetValue(loaderObj, idField, &viewId);
                }
            }
            _snprintf_s(detail, sizeof(detail), _TRUNCATE, "%s:%d", hubName ? hubName : "?", viewId);
            RecordSlowPerfOperation("ui_load", session, detail, tUiLoad, 10);
        }
    }
    if (IsSecondarySession(session) && !secondaryWidgetsManagerObserved && uiApi.widgetsManagerField
        && uiApi.visualElementPanel && api.objectGetClass(hub) == uiApi.widgetsManagerClass) {
        void* widgets = nullptr;
        api.fieldGetValue(hub, uiApi.widgetsManagerField, &widgets);
        void* element = widgets ? ReferenceField(widgets, api.objectGetClass(widgets), symbols::Ui_WidgetsRootElementField) : nullptr;
        void* panelObj = element ? uiApi.visualElementPanel(element, nullptr) : nullptr;
        if (panelObj) {
            secondaryWidgetsManagerObserved = true;
            LogVerbose(panelObj == CurrentSecondaryPanel(session) ? "ui=widgets_in_session_panel"
                                                                    : "ui=widgets_in_other_panel");
        }
    }
}


int SessionFromViewParent(void* viewUi, void** outParent) {
    if (outParent) *outParent = nullptr;
    if (!viewInstancesApiReady || !viewUi || !secondaryOptions) return UNKNOWN_SESSION;
    void* clsPtr = api.objectGetClass(viewUi);
    if (void* layerObj = ReferenceField(viewUi, clsPtr, symbols::Ui_ViewLayerBackingField)) {
        for (int s = 1; s < MAX_SESSIONS; ++s) {
            auto* opt = &secondaryOptions[s - 1];
            const auto* layout = static_cast<const UiLayout*>(
                InterlockedCompareExchangePointer(&opt->layout, nullptr, nullptr));
            if (!layout) continue;
            for (void* hasFlag : layout->visualLayers) {
                if (layerObj == hasFlag) {
                    if (outParent) *outParent = InterlockedCompareExchangePointer(&opt->viewsParent, nullptr, nullptr);
                    return s;
                }
            }
            for (void* orig : layout->originalLayers) {
                if (layerObj == orig) return 0;
            }
        }
        return UNKNOWN_SESSION;
    }
    const void* readBus = viewApi.method(clsPtr, symbols::Ui_ViewBusGetterMethod, 0);
    void* exception = nullptr;
    void* bus = readBus ? pointerApi.invoke(readBus, viewUi, nullptr, &exception) : nullptr;
    if (!bus || exception) return UNKNOWN_SESSION;
    for (int s = 1; s < MAX_SESSIONS; ++s) {
        auto* opt = &secondaryOptions[s - 1];
        if (bus == InterlockedCompareExchangePointer(&opt->bus, nullptr, nullptr)) {
            if (outParent) *outParent = InterlockedCompareExchangePointer(&opt->viewsParent, nullptr, nullptr);
            return s;
        }
    }
    return 0;
}


void ActivateViewWithParent(void* instance, const void* original, const void* methodInfo) {
    void* prevItem = parentDuringActivation;
    void* parent = nullptr;
    int session = SessionFromViewParent(instance, &parent);
    parentDuringActivation = parent;
    if (parentDuringActivation && !secondaryPrefabActivationObserved.exchange(true, std::memory_order_relaxed)) {
        LogVerbose("ui=view_activated_with_parent");
    }
    if (!IsSecondaryWorldActive() || GetCurrentThreadId() != mainThread) {
        session = UNKNOWN_SESSION;
    }
    const bool onUnityThread = GetCurrentThreadId() == mainThread;
    static thread_local int activateViewDepth = 0;
    const bool uiSlot = onUnityThread && activateViewDepth == 0;
    const std::uint64_t tUi = (uiSlot || (onUnityThread && IsPerfEnabled())) ? PerfClock() : 0;
    if (onUnityThread) ++activateViewDepth;
    const auto prevVal = EnterVisualContext(session);
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(instance, methodInfo);
    } __finally {
        LeaveVisualContext(prevVal);
        parentDuringActivation = prevItem;
        if (onUnityThread && activateViewDepth > 0) --activateViewDepth;
        if (uiSlot) AddPerfSection(PerfSection::UiLoad, tUi);
        if (tUi && onUnityThread && IsPerfEnabled()) {
            const char* viewName = instance ? api.classGetName(api.objectGetClass(instance)) : "?";
            RecordSlowPerfOperation("ui_activate", session, viewName, tUi, 10);
        }
    }
}


void* PrefabParent(void* explicitLayer) {
    if (explicitLayer) return explicitLayer;
    if (parentDuringActivation && !secondaryPrefabParentObserved.exchange(true, std::memory_order_relaxed)) {
        LogVerbose("ui=parent_forwarded_to_ctor");
    }
    return parentDuringActivation;
}


std::uintptr_t CreateViewPrefab(InstanceParameters* parameters, void* source, const void* original, const void* methodInfo) {
    void* parent = parameters ? parameters->parent : nullptr;
    int secondaryViewSession = 0;
    if (viewInstancesApiReady && parent && secondaryOptions && GetCurrentThreadId() == mainThread) {
        for (int s = 1; s < MAX_SESSIONS; ++s) {
            void* rootNode = InterlockedCompareExchangePointer(&secondaryOptions[s - 1].viewsParent, nullptr, nullptr);
            if (!rootNode) continue;
            if (parent == rootNode) {
                if (!worlds[s].created || !viewApi.isAlive(parent, nullptr) || !viewApi.isAlive(bootstraps[s].secondaryCamera, nullptr)) {
                    bootstrapApi.throwException(viewApi.target(bootstraps[s].errorHandle));
                    return 0;
                }
                secondaryViewSession = s;
                break;
            }
        }
        if (!secondaryViewSession && IsSecondaryWorldActive() && viewApi.isAlive(parent, nullptr)) {
            void* parentObj = worldApi.componentGameObject(parent, nullptr);
            if (parentObj) {
                secondaryViewSession = SessionFromScene(worldApi.objectScene(parentObj, nullptr));
            }
        }
    }
    const std::uint64_t tPrefab = (GetCurrentThreadId() == mainThread && IsPerfEnabled()) ? PerfClock() : 0;
    void* result = reinterpret_cast<void* (*)(InstanceParameters*, void*, const void*)>(original)(parameters, source, methodInfo);
    if (tPrefab) {
        const char* srcName = source ? api.classGetName(api.objectGetClass(source)) : "?";
        RecordSlowPerfOperation("prefab_inst", secondaryViewSession, srcName, tPrefab, 15);
    }
    if (secondaryViewSession >= 1 && result) ConnectViewInstance(secondaryViewSession, result);
    return reinterpret_cast<std::uintptr_t>(result);
}


int IntParameter(void* parameters, const char* nameStr) {
    int fieldVal = 0;
    if (void* fieldPtr = api.classGetFieldFromName(bootstrapApi.paramsClass, nameStr)) {
        api.fieldGetValue(parameters, fieldPtr, &fieldVal);
    }
    return fieldVal;
}


void ReleasePrimaryParameters() {
    AcquireSRWLockExclusive(&primaryParamsLock);
    if (primaryParameters.worker) viewApi.release(primaryParameters.worker);
    if (primaryParameters.parameters) viewApi.release(primaryParameters.parameters);
    primaryParameters = {};
    ReleaseSRWLockExclusive(&primaryParamsLock);
}


std::uintptr_t HandleLinkParameters(void* argument, void* worker, SessionCall call,
                                     const void* original, const void* methodInfo) {
    if (call == SessionCall::ValidateLinkParameters) {
        const bool isValid = reinterpret_cast<bool (*)(void*, const void*)>(original)(argument, methodInfo);
        if (isValid && currentLinkParameters && !*currentLinkParameters) {
            *currentLinkParameters = viewApi.keep(argument, false);
        }
        return isValid;
    }

    const auto connObj = reinterpret_cast<void* (*)(int, const void*)>(original);
    const int source = static_cast<int>(reinterpret_cast<std::uintptr_t>(argument));
    const bool observeHost = IsNeutralEngineValidation();
    const bool aHotAttach = hotAttachActive || GetEnvironmentVariableA(GetHostConfig().hotAttachEnvVarA, nullptr, 0) != 0;
    const bool hasSecondary = observeHost || aHotAttach || HasExtraSecondarySessionEnv();
    if (!ready.load(std::memory_order_acquire) || !bootstrapApiReady || !worker || !hasSecondary) {
        return reinterpret_cast<std::uintptr_t>(connObj(source, methodInfo));
    }

    // The source constructor leaves m_parameters empty. Read the value validated
    // by Connect on the thread opening this connection.
    void* capture = nullptr;
    void** prevObj = currentLinkParameters;
    currentLinkParameters = &capture;
    void* client = nullptr;
    __try {
        client = connObj(source, methodInfo);
        if (client && capture) {
            AcquireSRWLockExclusive(&primaryParamsLock);
            void* link = nullptr;
            pointerApi.readStatic(sessionApi.staticPrimaryLink, &link);
            const bool alwaysSecondary = observeHost || hotAttachActive
                || GetEnvironmentVariableA(GetHostConfig().hotAttachEnvVarA, nullptr, 0) != 0
                || HasExtraSecondarySessionEnv();
            if (link && ReferenceField(link, sessionApi.linkClass, "m_worker") == worker
                && !primaryParameters.worker && alwaysSecondary) {
                if (void* reference = viewApi.keepWeak(worker, false)) {
                    primaryParameters = {reference, capture};
                    capture = nullptr;
                    LogVerbose("session=primary_params_received");
                }
            }
            ReleaseSRWLockExclusive(&primaryParamsLock);
        }
    } __finally {
        currentLinkParameters = prevObj;
        if (capture) viewApi.release(capture);
    }
    return reinterpret_cast<std::uintptr_t>(client);
}


void* PrimaryLinkParameters() {
    void* hostLinkObj = nullptr;
    pointerApi.readStatic(sessionApi.staticPrimaryLink, &hostLinkObj);
    if (!hostLinkObj || !sessionApi.isLinkOpen(hostLinkObj, nullptr)) {
        return nullptr;
    }
    void* workerA = ReferenceField(hostLinkObj, sessionApi.linkClass, "m_worker");
    if (!workerA) return nullptr;
    if (void* explicitList = ReferenceField(workerA, api.objectGetClass(workerA), "m_parameters")) return explicitList;

    AcquireSRWLockShared(&primaryParamsLock);
    void* observedCount = primaryParameters.worker && viewApi.target(primaryParameters.worker) == workerA
        ? viewApi.target(primaryParameters.parameters) : nullptr;
    ReleaseSRWLockShared(&primaryParamsLock);
    return observedCount;
}


bool DistinctParameters(void* parameters) {
    void* hostParams = PrimaryLinkParameters();
    void* clsPtr = bootstrapApi.paramsClass;
    if (!hostParams || parameters == hostParams || !bootstrapApi.paramsValid(parameters, nullptr)) {
        return false;
    }
    const int portA = IntParameter(hostParams, "port");
    const int portB = IntParameter(parameters, "port");
    const int idA = IntParameter(hostParams, "instanceId");
    const int idB = IntParameter(parameters, "instanceId");
    if (portB <= 0 || portB > 65535 || (portB == portA && idB == idA)) {
        return false;
    }
    for (const char* fieldPtr : {"name", "release"}) {
        void* first = ReferenceField(hostParams, clsPtr, fieldPtr);
        void* second = ReferenceField(parameters, clsPtr, fieldPtr);
        if (!first || !second || !bootstrapApi.stringsEqual(first, second, nullptr)) {
            return false;
        }
    }
    void* first = ReferenceField(hostParams, clsPtr, "hash");
    void* second = ReferenceField(parameters, clsPtr, "hash");
    return first && second && !bootstrapApi.stringsEqual(first, second, nullptr);
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
