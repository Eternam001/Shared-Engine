#include "world/animator_pool.h"
#include "runtime/runtime_state.h"
#include "presentation/view_state.h"
#include "sessions/layer_state.h"
#include "world/world_state.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

namespace {

constexpr int IL2CPP_FIELD_ATTR_STATIC = 0x10;
constexpr int IL2CPP_FIELD_ATTR_LITERAL = 0x40;

struct BufferRequestIl2Cpp {
    void* target;
    void* animation;
    std::int32_t id;
    std::int32_t pad;
};
static_assert(sizeof(BufferRequestIl2Cpp) == 24);

struct ApiPoolAnimator2D {
    const char* (*imageGetName)(const void*);
    size_t (*imageGetClassCount)(const void*);
    void* (*imageGetClass)(const void*, size_t);
    void* (*classGetFields)(void*, void**);
    int (*fieldGetFlags)(const void*);
    const void* (*fieldGetType)(const void*);
    size_t (*fieldGetOffset)(void*);
    void (*fieldStaticGetValue)(void*, void*);
    void (*fieldSetValue)(void*, void*, void*);
    void* (*classGetStaticFieldData)(void*);
    bool (*classIsValueType)(const void*);
    std::int32_t (*classValueSize)(void*, std::uint32_t*);
    std::uint32_t (*arrayLength)(void*);
    std::uint32_t (*arrayHeaderSize)();
    void* (*threadAttach)(void*);
    void (*threadDetach)(void*);

    void* classeGestionnaire;
    void* champThread;
    void* champCts;
    void* champFile;
    void* champSpinLock;
    size_t offsetSpinLock;

    void* champQueueArray;
    void* champQueueHead;
    void* champQueueSize;
    void* champQueueVersion;
    std::uint32_t enteteTableau;

    bool (*threadVivant)(void*, const void*);
    bool (*ctsAnnule)(void*, const void*);
    void (*spinLockEnter)(void*, bool*, const void*);
    void (*spinLockExit)(void*, bool, const void*);
    void (*calculeBuffer)(void*, std::int32_t, void*, const void*);
};

struct ApiPacingAnimator2D {
    const char* (*fieldGetName)(const void*);
    bool (*classIsSubclassOf)(void*, void*, bool);
    float (*timeGetTime)(const void*);

    void* classeAnimator2D;
    void* classeAnimator2DRenderer;
    void* champListeAnimators;

    size_t offListItems;
    size_t offListSize;

    size_t offDefFrameRate;
    size_t offAnimInstance;
    size_t offInstanceFrameCount;

    size_t offRendererBufferState;
    size_t offRendererStoredFrame;

    size_t offAnimDefinition;
    size_t offAnimRenderer;
    size_t offAnimInitialized;
    size_t offAnimForceRefresh;
    size_t offAnimPaused;
    size_t offAnimCurrentFrame;
    size_t offAnimCurrent;
    size_t offAnimLastFrameTime;
    size_t offAnimPending;
    size_t offAnimLoop;
    size_t offAnimFreezeAtZero;
    size_t offAnimActive;
    size_t offAnimSuspended;
};

struct WorkerElastiqueAnimator {
    unsigned index;
    int seuilSommeil;
    HANDLE thread;
    HANDLE eventWake;
    HANDLE eventArret;
    void* ctsInitial;
    std::atomic<bool> actif{false};
};

ApiPoolAnimator2D apiPoolAnimator{};
ApiPacingAnimator2D apiPacingAnimator{};
bool apiPoolAnimatorPrete = false;
bool apiPacingAnimatorPrete = false;
bool pacingJournalise = false;
void* dernierCtsAnimator = nullptr;
std::uint64_t dernierControleDemarrageMs = 0;
unsigned nbWorkersElastiques = 0;
bool arretWorkersEnCours = false;
bool arretWorkersRetardeJournalise = false;
HANDLE eventArretWorkers = nullptr;
std::array<WorkerElastiqueAnimator, MaxOverrideAnimatorWorkers> workersElastiques{};

bool PacingAnimatorDesactiveParEnv() {
    char buf[16]{};
    const DWORD n = GetEnvironmentVariableA("SHARED_ANIMATOR2D_PACING", buf, sizeof(buf));
    return n == 1 && buf[0] == '0';
}

template <typename T>
T ReadFieldRaw(const void* obj, size_t offset) noexcept {
    T value{};
    std::memcpy(&value, static_cast<const std::uint8_t*>(obj) + offset, sizeof(T));
    return value;
}

template <typename T>
void WriteFieldRaw(void* obj, size_t offset, T value) noexcept {
    std::memcpy(static_cast<std::uint8_t*>(obj) + offset, &value, sizeof(T));
}

bool EstClasseListeGenerique(void* klass) {
    if (!klass) return false;
    const char* name = api.classGetName(klass);
    return name && std::strncmp(name, "List`1", 6) == 0;
}

bool EstBackingField(const char* name) {
    return name && std::strstr(name, "k__BackingField") != nullptr;
}

std::optional<unsigned> LitSurchargeWorkersAnimator() {
    char buf[32]{};
    const DWORD n = GetEnvironmentVariableA("SHARED_ANIMATOR2D_WORKERS", buf, sizeof(buf));
    if (n == 0 || n >= sizeof(buf)) return std::nullopt;
    char* end = nullptr;
    const unsigned long val = std::strtoul(buf, &end, 10);
    if (!end || end == buf || *end != '\0') return std::nullopt;
    return static_cast<unsigned>(val);
}

unsigned NombreCoeursLogiques() {
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwNumberOfProcessors > 0 ? static_cast<unsigned>(info.dwNumberOfProcessors) : 1u;
}

bool EstClasseQueueGenerique(void* klass) {
    if (!klass) return false;
    const char* name = api.classGetName(klass);
    return name && std::strncmp(name, "Queue`1", 7) == 0;
}

void NommeThreadCourant(unsigned indexUnBase) {
    using FnSetThreadDescription = HRESULT(WINAPI*)(HANDLE, PCWSTR);
    HMODULE k32 = GetModuleHandleW(L"kernel32.dll");
    if (!k32) return;
    FnSetThreadDescription setDesc = nullptr;
    if (!Resolve(k32, "SetThreadDescription", setDesc) || !setDesc) return;
    wchar_t nom[48]{};
    _snwprintf_s(nom, sizeof(nom) / sizeof(nom[0]), _TRUNCATE, L"SharedAnimator2D Worker %u", indexUnBase);
    setDesc(GetCurrentThread(), nom);
}

std::int32_t LitTailleFileBuffer(void* queue) {
    if (!queue || !apiPoolAnimator.champQueueSize) return 0;
    std::int32_t size = 0;
    api.fieldGetValue(queue, apiPoolAnimator.champQueueSize, &size);
    return size;
}

bool DepileBufferSousSpinLock(void* queue, void* spinLockPtr, int seuilSommeil, BufferRequestIl2Cpp& outReq) {
    outReq = {};
    bool lockTaken = false;
    bool hasItem = false;
    __try {
        apiPoolAnimator.spinLockEnter(spinLockPtr, &lockTaken, nullptr);
        std::int32_t size = 0;
        api.fieldGetValue(queue, apiPoolAnimator.champQueueSize, &size);
        if (size > seuilSommeil) {
            void* arr = nullptr;
            api.fieldGetValue(queue, apiPoolAnimator.champQueueArray, &arr);
            std::int32_t head = 0;
            api.fieldGetValue(queue, apiPoolAnimator.champQueueHead, &head);
            const std::uint32_t cap = arr ? apiPoolAnimator.arrayLength(arr) : 0;
            if (arr && cap > 0 && head >= 0 && static_cast<std::uint32_t>(head) < cap) {
                auto* elem = reinterpret_cast<BufferRequestIl2Cpp*>(
                    static_cast<std::uint8_t*>(arr) + apiPoolAnimator.enteteTableau
                    + static_cast<std::size_t>(head) * sizeof(BufferRequestIl2Cpp));
                outReq = *elem;
                *elem = {};
                std::int32_t nextHead = head + 1;
                if (static_cast<std::uint32_t>(nextHead) >= cap) nextHead = 0;
                --size;
                std::int32_t version = 0;
                api.fieldGetValue(queue, apiPoolAnimator.champQueueVersion, &version);
                ++version;
                apiPoolAnimator.fieldSetValue(queue, apiPoolAnimator.champQueueHead, &nextHead);
                apiPoolAnimator.fieldSetValue(queue, apiPoolAnimator.champQueueSize, &size);
                apiPoolAnimator.fieldSetValue(queue, apiPoolAnimator.champQueueVersion, &version);
                hasItem = true;
            }
        }
    } __finally {
        if (lockTaken) {
            apiPoolAnimator.spinLockExit(spinLockPtr, false, nullptr);
        }
    }
    return hasItem;
}

void ExecuteBufferSecurise(const BufferRequestIl2Cpp& req) {
    if (!req.target) return;
    __try {
        apiPoolAnimator.calculeBuffer(req.target, req.id, req.animation, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

bool CtsActif(void* ctsAttendu) {
    if (!ctsAttendu || !apiPoolAnimator.champCts) return false;
    void* ctsCourant = nullptr;
    apiPoolAnimator.fieldStaticGetValue(apiPoolAnimator.champCts, &ctsCourant);
    if (!ctsCourant || ctsCourant != ctsAttendu) return false;
    return !apiPoolAnimator.ctsAnnule(ctsCourant, nullptr);
}

DWORD WINAPI BoucleWorkerElastiqueAnimator(LPVOID param) {
    auto* worker = static_cast<WorkerElastiqueAnimator*>(param);
    NommeThreadCourant(worker->index + 1u);
    void* domain = api.domainGet();
    if (!domain) return 0;
    void* il2cppThread = apiPoolAnimator.threadAttach(domain);
    if (!il2cppThread) return 0;

    void* const ctsInitial = worker->ctsInitial;
    HANDLE const eventArret = worker->eventArret;
    HANDLE waits[2]{eventArret, worker->eventWake};
    for (;;) {
        const DWORD r = WaitForMultipleObjects(2, waits, FALSE, 2000);
        if (r == WAIT_OBJECT_0 || r == WAIT_FAILED) break;
        if (!CtsActif(ctsInitial)) break;
        if (r == WAIT_TIMEOUT) continue;

        worker->actif.store(true, std::memory_order_release);
        for (;;) {
            if (WaitForSingleObject(eventArret, 0) == WAIT_OBJECT_0) break;
            if (!CtsActif(ctsInitial)) break;
            void* queue = nullptr;
            apiPoolAnimator.fieldStaticGetValue(apiPoolAnimator.champFile, &queue);
            if (!queue) break;
            if (LitTailleFileBuffer(queue) <= worker->seuilSommeil) break;
            auto* staticData = static_cast<std::uint8_t*>(
                apiPoolAnimator.classGetStaticFieldData(apiPoolAnimator.classeGestionnaire));
            if (!staticData) break;
            void* spinLockPtr = staticData + apiPoolAnimator.offsetSpinLock;

            BufferRequestIl2Cpp req{};
            if (!DepileBufferSousSpinLock(queue, spinLockPtr, worker->seuilSommeil, req)) break;
            ExecuteBufferSecurise(req);
            req = {};
        }
        worker->actif.store(false, std::memory_order_release);
    }

    worker->actif.store(false, std::memory_order_release);
    apiPoolAnimator.threadDetach(il2cppThread);
    return 0;
}

bool ArreteWorkersElastiques(DWORD timeoutTotalMs = 2000) {
    if (nbWorkersElastiques == 0 && !eventArretWorkers) {
        arretWorkersEnCours = false;
        arretWorkersRetardeJournalise = false;
        return true;
    }
    arretWorkersEnCours = true;
    if (eventArretWorkers) SetEvent(eventArretWorkers);

    const ULONGLONG debutMs = timeoutTotalMs > 0 ? GetTickCount64() : 0;
    unsigned vivants = 0;
    for (unsigned i = 0; i < nbWorkersElastiques; ++i) {
        auto& w = workersElastiques[i];
        if (w.thread) {
            DWORD attente = 0;
            if (timeoutTotalMs > 0) {
                const ULONGLONG ecoule = GetTickCount64() - debutMs;
                attente = ecoule < timeoutTotalMs ? static_cast<DWORD>(timeoutTotalMs - ecoule) : 0;
            }
            if (WaitForSingleObject(w.thread, attente) != WAIT_OBJECT_0) {
                // Keep thread, wake event and stop event alive until this worker exits.
                ++vivants;
                continue;
            }
            CloseHandle(w.thread);
            w.thread = nullptr;
        }
        if (w.eventWake) {
            CloseHandle(w.eventWake);
            w.eventWake = nullptr;
        }
        w.eventArret = nullptr;
        w.ctsInitial = nullptr;
        w.actif.store(false, std::memory_order_release);
    }
    if (vivants > 0) {
        if (!arretWorkersRetardeJournalise) {
            arretWorkersRetardeJournalise = true;
            Log("animator2d_pool=shutdown_pending");
        }
        return false;
    }
    if (eventArretWorkers) {
        CloseHandle(eventArretWorkers);
        eventArretWorkers = nullptr;
    }
    nbWorkersElastiques = 0;
    arretWorkersEnCours = false;
    arretWorkersRetardeJournalise = false;
    return true;
}

bool DemarreWorkersElastiques(void* cts, unsigned maxExtra, unsigned coeurs, DWORD timeoutArretMs = 2000) {
    if (!ArreteWorkersElastiques(timeoutArretMs)) {
        return false;
    }
    dernierCtsAnimator = cts;
    if (maxExtra == 0) return true;

    eventArretWorkers = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!eventArretWorkers) return false;

    unsigned demarres = 0;
    for (unsigned i = 0; i < maxExtra; ++i) {
        auto& w = workersElastiques[i];
        w.index = i;
        w.seuilSommeil = AnimatorWorkerSleepThreshold(i);
        w.eventArret = eventArretWorkers;
        w.ctsInitial = cts;
        w.actif.store(false, std::memory_order_release);
        w.eventWake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        if (!w.eventWake) {
            w.eventArret = nullptr;
            w.ctsInitial = nullptr;
            break;
        }
        w.thread = CreateThread(nullptr, 0, &BoucleWorkerElastiqueAnimator, &w, 0, nullptr);
        if (!w.thread) {
            CloseHandle(w.eventWake);
            w.eventWake = nullptr;
            w.eventArret = nullptr;
            w.ctsInitial = nullptr;
            break;
        }
        ++demarres;
    }
    nbWorkersElastiques = demarres;
    if (demarres == 0) {
        ArreteWorkersElastiques(0);
        return false;
    }
    char msg[128]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                "animator2d_pool=active max_extra=%u total_max=%u cores=%u",
                demarres, demarres + 1u, coeurs);
    Log(msg);
    return true;
}

const void* TrouveMethodeComputeBuffer(void* classeAnimator, void* classeInt32, void* classeAnimData) {
    if (!classeAnimator || !classeInt32 || !classeAnimData) return nullptr;
    const void* trouve = nullptr;
    void* iter = nullptr;
    while (const void* m = vueApi.methods(classeAnimator, &iter)) {
        if (vueApi.paramCount(m) != 2) continue;
        if (vueApi.classFromType(vueApi.parameter(m, 0)) == classeInt32
            && vueApi.classFromType(vueApi.parameter(m, 1)) == classeAnimData) {
            if (trouve) return nullptr; // Reject ambiguous structural matches.
            trouve = m;
        }
    }
    return trouve;
}

bool LiePacingAnimator2D(HMODULE jeu, void* classeGestionnaire, void* classeAnimator, void* classeInt32) {
    apiPacingAnimator = {};
    apiPacingAnimatorPrete = false;
    pacingJournalise = false;

    if (PacingAnimatorDesactiveParEnv()) {
        Log("animator2d_pacing=disabled");
        return false;
    }

    if (!Resolve(jeu, "il2cpp_field_get_name", apiPacingAnimator.fieldGetName)
        || !Resolve(jeu, "il2cpp_class_is_subclass_of", apiPacingAnimator.classIsSubclassOf)) {
        return false;
    }

    void* classeTime = FindClass("UnityEngine", "Time");
    void* classeDef = FindClass("Ankama.Animations", "AnimatedObjectDefinition");
    void* classeAnimation = FindClass("Ankama.Animations", "Animation");
    void* classeRenderer = FindClass("Ankama.Animations.Rendering", "Animator2DRenderer");
    void* classeIRenderer = FindClass("Ankama.Animations.Rendering", "IAnimator2DRenderer");
    void* classeBoolean = FindClass("System", "Boolean");
    void* classeSingle = FindClass("System", "Single");
    void* classeUInt16 = FindClass("System", "UInt16");
    if (!classeTime || !classeDef || !classeAnimation || !classeRenderer || !classeIRenderer
        || !classeBoolean || !classeSingle || !classeUInt16) {
        return false;
    }
    if (!BindMethod(classeTime, "get_time", 0, apiPacingAnimator.timeGetTime)) {
        return false;
    }

    // Bind non-obfuscated fields on AnimatedObjectDefinition, Animation, Animator2DRenderer.
    void* fDefFrameRate = api.classGetFieldFromName(classeDef, "defaultFrameRate");
    void* fAnimInstance = api.classGetFieldFromName(classeAnimation, "instance");
    void* fAnimDef = api.classGetFieldFromName(classeAnimator, "definition");
    void* fBufState = api.classGetFieldFromName(classeRenderer, "m_bufferState");
    void* fStoredFrame = api.classGetFieldFromName(classeRenderer, "m_storedFrameIndex");
    if (!fDefFrameRate || !fAnimInstance || !fAnimDef || !fBufState || !fStoredFrame) {
        return false;
    }

    // First UInt16 instance field on Animation.instance holds the animation frame count.
    void* classeInstance = vueApi.classFromType(apiPoolAnimator.fieldGetType(fAnimInstance));
    if (!classeInstance) return false;
    bool hasFrameCount = false;
    size_t offFrameCount = 0;
    {
        void* iter = nullptr;
        while (void* field = apiPoolAnimator.classGetFields(classeInstance, &iter)) {
            const int flags = apiPoolAnimator.fieldGetFlags(field);
            if ((flags & IL2CPP_FIELD_ATTR_STATIC) != 0) continue;
            void* fclass = vueApi.classFromType(apiPoolAnimator.fieldGetType(field));
            if (fclass != classeUInt16) continue;
            const size_t off = apiPoolAnimator.fieldGetOffset(field);
            if (!hasFrameCount || off < offFrameCount) {
                offFrameCount = off;
                hasFrameCount = true;
            }
        }
    }
    if (!hasFrameCount) return false;

    // Locate the master active-animator List<Animator2D> on the manager (the lower-offset of the two static lists).
    void* champListeMaitre = nullptr;
    void* classeListeMaitre = nullptr;
    size_t offListeMaitre = 0;
    unsigned nbListes = 0;
    {
        void* iter = nullptr;
        while (void* field = apiPoolAnimator.classGetFields(classeGestionnaire, &iter)) {
            const int flags = apiPoolAnimator.fieldGetFlags(field);
            if ((flags & IL2CPP_FIELD_ATTR_STATIC) == 0 || (flags & IL2CPP_FIELD_ATTR_LITERAL) != 0) continue;
            void* fclass = vueApi.classFromType(apiPoolAnimator.fieldGetType(field));
            if (!EstClasseListeGenerique(fclass)) continue;
            const size_t off = apiPoolAnimator.fieldGetOffset(field);
            ++nbListes;
            if (!champListeMaitre || off < offListeMaitre) {
                champListeMaitre = field;
                classeListeMaitre = fclass;
                offListeMaitre = off;
            }
        }
    }
    if (nbListes != 2 || !champListeMaitre || !classeListeMaitre) return false;
    void* fListItems = api.classGetFieldFromName(classeListeMaitre, "_items");
    void* fListSize = api.classGetFieldFromName(classeListeMaitre, "_size");
    if (!fListItems || !fListSize) return false;

    // Structurally identify the Animator2D runtime state fields (reject ambiguous matches).
    struct FieldInfo {
        size_t offset;
        const char* name;
        void* klass;
    };
    std::vector<FieldInfo> fields;
    {
        void* iter = nullptr;
        while (void* field = apiPoolAnimator.classGetFields(classeAnimator, &iter)) {
            const int flags = apiPoolAnimator.fieldGetFlags(field);
            if ((flags & IL2CPP_FIELD_ATTR_STATIC) != 0) continue;
            const void* ftype = apiPoolAnimator.fieldGetType(field);
            void* fclass = ftype ? vueApi.classFromType(ftype) : nullptr;
            const char* fname = apiPacingAnimator.fieldGetName(field);
            fields.push_back({apiPoolAnimator.fieldGetOffset(field), fname ? fname : "", fclass});
        }
    }
    std::sort(fields.begin(), fields.end(),
              [](const FieldInfo& a, const FieldInfo& b) { return a.offset < b.offset; });

    size_t offRenderer = 0;
    unsigned nRenderer = 0;
    for (const auto& f : fields) {
        if (f.klass == classeIRenderer) {
            offRenderer = f.offset;
            ++nRenderer;
        }
    }
    if (nRenderer != 1) return false;

    size_t offBool5 = 0;
    unsigned nBool5 = 0;
    for (size_t i = 0; i + 5 <= fields.size(); ++i) {
        bool ok = true;
        for (size_t k = 0; k < 5; ++k) {
            if (fields[i + k].klass != classeBoolean || fields[i + k].offset != fields[i].offset + k) {
                ok = false;
                break;
            }
        }
        if (ok) {
            offBool5 = fields[i].offset;
            ++nBool5;
        }
    }
    if (nBool5 != 1) return false;

    size_t offCurrentFrame = 0;
    size_t offCurrentAnim = 0;
    size_t offLastFrameTime = 0;
    size_t offPendingAnim = 0;
    unsigned nAnimPair = 0;
    for (size_t i = 2; i + 2 < fields.size(); ++i) {
        if (fields[i].klass == classeAnimation
            && fields[i + 1].klass == classeSingle
            && fields[i + 2].klass == classeAnimation
            && fields[i - 2].klass == classeInt32) {
            offCurrentFrame = fields[i - 2].offset;
            offCurrentAnim = fields[i].offset;
            offLastFrameTime = fields[i + 1].offset;
            offPendingAnim = fields[i + 2].offset;
            ++nAnimPair;
        }
    }
    if (nAnimPair != 1) return false;

    size_t offBool4 = 0;
    unsigned nBool4 = 0;
    for (size_t i = 0; i + 5 < fields.size(); ++i) {
        bool ok = true;
        for (size_t k = 0; k < 4; ++k) {
            if (fields[i + k].klass != classeBoolean
                || fields[i + k].offset != fields[i].offset + k
                || !EstBackingField(fields[i + k].name)) {
                ok = false;
                break;
            }
        }
        if (ok && fields[i + 4].klass == classeSingle
            && fields[i + 5].klass == classeSingle
            && std::strcmp(fields[i + 5].name, "filtersQuality") == 0) {
            offBool4 = fields[i].offset;
            ++nBool4;
        }
    }
    if (nBool4 != 1) return false;

    apiPacingAnimator.classeAnimator2D = classeAnimator;
    apiPacingAnimator.classeAnimator2DRenderer = classeRenderer;
    apiPacingAnimator.champListeAnimators = champListeMaitre;
    apiPacingAnimator.offListItems = apiPoolAnimator.fieldGetOffset(fListItems);
    apiPacingAnimator.offListSize = apiPoolAnimator.fieldGetOffset(fListSize);
    apiPacingAnimator.offDefFrameRate = apiPoolAnimator.fieldGetOffset(fDefFrameRate);
    apiPacingAnimator.offAnimInstance = apiPoolAnimator.fieldGetOffset(fAnimInstance);
    apiPacingAnimator.offInstanceFrameCount = offFrameCount;
    apiPacingAnimator.offRendererBufferState = apiPoolAnimator.fieldGetOffset(fBufState);
    apiPacingAnimator.offRendererStoredFrame = apiPoolAnimator.fieldGetOffset(fStoredFrame);
    apiPacingAnimator.offAnimDefinition = apiPoolAnimator.fieldGetOffset(fAnimDef);
    apiPacingAnimator.offAnimRenderer = offRenderer;
    apiPacingAnimator.offAnimInitialized = offBool5 + 1;
    apiPacingAnimator.offAnimForceRefresh = offBool5 + 2;
    apiPacingAnimator.offAnimPaused = offBool5 + 3;
    apiPacingAnimator.offAnimCurrentFrame = offCurrentFrame;
    apiPacingAnimator.offAnimCurrent = offCurrentAnim;
    apiPacingAnimator.offAnimLastFrameTime = offLastFrameTime;
    apiPacingAnimator.offAnimPending = offPendingAnim;
    apiPacingAnimator.offAnimLoop = offBool4;
    apiPacingAnimator.offAnimFreezeAtZero = offBool4 + 1;
    apiPacingAnimator.offAnimActive = offBool4 + 2;
    apiPacingAnimator.offAnimSuspended = offBool4 + 3;
    apiPacingAnimatorPrete = true;
    return true;
}

} // namespace

bool LieApiPoolAnimator2D(void* jeuBrut) {
    auto jeu = static_cast<HMODULE>(jeuBrut);
    apiPoolAnimator = {};
    apiPacingAnimator = {};
    apiPoolAnimatorPrete = false;
    apiPacingAnimatorPrete = false;
    pacingJournalise = false;
    dernierCtsAnimator = nullptr;
    dernierControleDemarrageMs = 0;

    if (!jeu || !vueApi.classFromType || !vueApi.methods || !vueApi.methodName
        || !vueApi.paramCount || !vueApi.parameter) {
        return false;
    }
    if (!Resolve(jeu, "il2cpp_image_get_name", apiPoolAnimator.imageGetName)
        || !Resolve(jeu, "il2cpp_image_get_class_count", apiPoolAnimator.imageGetClassCount)
        || !Resolve(jeu, "il2cpp_image_get_class", apiPoolAnimator.imageGetClass)
        || !Resolve(jeu, "il2cpp_class_get_fields", apiPoolAnimator.classGetFields)
        || !Resolve(jeu, "il2cpp_field_get_flags", apiPoolAnimator.fieldGetFlags)
        || !Resolve(jeu, "il2cpp_field_get_type", apiPoolAnimator.fieldGetType)
        || !Resolve(jeu, "il2cpp_field_get_offset", apiPoolAnimator.fieldGetOffset)
        || !Resolve(jeu, "il2cpp_field_static_get_value", apiPoolAnimator.fieldStaticGetValue)
        || !Resolve(jeu, "il2cpp_field_set_value", apiPoolAnimator.fieldSetValue)
        || !Resolve(jeu, "il2cpp_class_get_static_field_data", apiPoolAnimator.classGetStaticFieldData)
        || !Resolve(jeu, "il2cpp_class_is_valuetype", apiPoolAnimator.classIsValueType)
        || !Resolve(jeu, "il2cpp_class_value_size", apiPoolAnimator.classValueSize)
        || !Resolve(jeu, "il2cpp_array_length", apiPoolAnimator.arrayLength)
        || !Resolve(jeu, "il2cpp_array_object_header_size", apiPoolAnimator.arrayHeaderSize)
        || !Resolve(jeu, "il2cpp_thread_attach", apiPoolAnimator.threadAttach)
        || !Resolve(jeu, "il2cpp_thread_detach", apiPoolAnimator.threadDetach)) {
        return false;
    }
    apiPoolAnimator.enteteTableau = apiPoolAnimator.arrayHeaderSize();
    if (apiPoolAnimator.enteteTableau < 16u) return false;

    void* classeThread = FindClass("System.Threading", "Thread");
    void* classeCts = FindClass("System.Threading", "CancellationTokenSource");
    void* classeSpinLock = FindClass("System.Threading", "SpinLock");
    void* classeAutoResetEvent = FindClass("System.Threading", "AutoResetEvent");
    void* classeBufferRequest = FindClass("Ankama.Animations.Rendering", "BufferRequest");
    void* classeAnimator = FindClass("Ankama.Animations", "Animator2D");
    void* classeInt32 = FindClass("System", "Int32");
    if (!classeThread || !classeCts || !classeSpinLock || !classeAutoResetEvent
        || !classeBufferRequest || !classeAnimator || !classeInt32) {
        return false;
    }

    // Verify the 24-byte BufferRequest layout (target, animation, id).
    std::uint32_t align = 0;
    if (!apiPoolAnimator.classIsValueType(classeBufferRequest)
        || apiPoolAnimator.classValueSize(classeBufferRequest, &align) != sizeof(BufferRequestIl2Cpp)) {
        return false;
    }
    void* fTarget = api.classGetFieldFromName(classeBufferRequest, "target");
    void* fAnim = api.classGetFieldFromName(classeBufferRequest, "animation");
    void* fId = api.classGetFieldFromName(classeBufferRequest, "id");
    if (!fTarget || !fAnim || !fId
        || apiPoolAnimator.fieldGetOffset(fTarget) != 0x10
        || apiPoolAnimator.fieldGetOffset(fAnim) != 0x18
        || apiPoolAnimator.fieldGetOffset(fId) != 0x20) {
        return false;
    }
    void* classeAnimData = vueApi.classFromType(apiPoolAnimator.fieldGetType(fAnim));
    const void* methodeCompute = TrouveMethodeComputeBuffer(classeAnimator, classeInt32, classeAnimData);
    if (!methodeCompute || !BindMethod(methodeCompute, apiPoolAnimator.calculeBuffer)) {
        return false;
    }

    if (!BindMethod(classeThread, "get_IsAlive", 0, apiPoolAnimator.threadVivant)
        || !BindMethod(classeCts, "get_IsCancellationRequested", 0, apiPoolAnimator.ctsAnnule)
        || !BindMethod(classeSpinLock, "Enter", 1, apiPoolAnimator.spinLockEnter)
        || !BindMethod(classeSpinLock, "Exit", 1, apiPoolAnimator.spinLockExit)) {
        return false;
    }

    // Identify the Animator2D manager by its thread, cancellation source, spin lock,
    // reset event and BufferRequest queue.
    void* domain = api.domainGet();
    if (!domain) return false;
    size_t nbAssemblies = 0;
    const void** assemblies = api.domainGetAssemblies(domain, &nbAssemblies);
    const void* imageAnimator = nullptr;
    for (size_t i = 0; assemblies && i < nbAssemblies; ++i) {
        const void* img = api.assemblyGetImage(assemblies[i]);
        const char* nom = img ? apiPoolAnimator.imageGetName(img) : nullptr;
        if (nom && std::strcmp(nom, "Ankama.Animator2D.dll") == 0) {
            imageAnimator = img;
            break;
        }
    }
    if (!imageAnimator) return false;

    const size_t nbClasses = apiPoolAnimator.imageGetClassCount(imageAnimator);
    for (size_t c = 0; c < nbClasses; ++c) {
        void* kl = apiPoolAnimator.imageGetClass(imageAnimator, c);
        if (!kl) continue;
        void* fThread = nullptr;
        void* fCts = nullptr;
        void* fSpinLock = nullptr;
        void* fQueue = nullptr;
        void* classeQueue = nullptr;
        bool hasAutoReset = false;
        void* iter = nullptr;
        while (void* field = apiPoolAnimator.classGetFields(kl, &iter)) {
            const int flags = apiPoolAnimator.fieldGetFlags(field);
            if ((flags & IL2CPP_FIELD_ATTR_STATIC) == 0 || (flags & IL2CPP_FIELD_ATTR_LITERAL) != 0) {
                continue;
            }
            const void* ftype = apiPoolAnimator.fieldGetType(field);
            void* fclass = ftype ? vueApi.classFromType(ftype) : nullptr;
            if (!fclass) continue;
            if (fclass == classeThread) fThread = field;
            else if (fclass == classeCts) fCts = field;
            else if (fclass == classeSpinLock) fSpinLock = field;
            else if (fclass == classeAutoResetEvent) hasAutoReset = true;
            else if (EstClasseQueueGenerique(fclass)) {
                fQueue = field;
                classeQueue = fclass;
            }
        }
        if (fThread && fCts && fSpinLock && fQueue && classeQueue && hasAutoReset) {
            void* fArr = api.classGetFieldFromName(classeQueue, "_array");
            void* fHead = api.classGetFieldFromName(classeQueue, "_head");
            void* fSize = api.classGetFieldFromName(classeQueue, "_size");
            void* fVer = api.classGetFieldFromName(classeQueue, "_version");
            if (!fArr || !fHead || !fSize || !fVer) return false;

            apiPoolAnimator.classeGestionnaire = kl;
            apiPoolAnimator.champThread = fThread;
            apiPoolAnimator.champCts = fCts;
            apiPoolAnimator.champFile = fQueue;
            apiPoolAnimator.champSpinLock = fSpinLock;
            apiPoolAnimator.offsetSpinLock = apiPoolAnimator.fieldGetOffset(fSpinLock);
            apiPoolAnimator.champQueueArray = fArr;
            apiPoolAnimator.champQueueHead = fHead;
            apiPoolAnimator.champQueueSize = fSize;
            apiPoolAnimator.champQueueVersion = fVer;
            apiPoolAnimatorPrete = true;
            LiePacingAnimator2D(jeu, kl, classeAnimator, classeInt32);
            return true;
        }
    }
    return false;
}

void CadenceAnimators2D(std::uint32_t masqueSessionsRendues) {
    if (!apiPoolAnimatorPrete || !apiPacingAnimatorPrete || !apiPacingAnimator.champListeAnimators) {
        return;
    }

    void* liste = nullptr;
    apiPoolAnimator.fieldStaticGetValue(apiPacingAnimator.champListeAnimators, &liste);
    if (!liste) return;

    const std::int32_t taille = ReadFieldRaw<std::int32_t>(liste, apiPacingAnimator.offListSize);
    if (taille <= 0) return;
    void* items = ReadFieldRaw<void*>(liste, apiPacingAnimator.offListItems);
    if (!items) return;

    const std::uint32_t capacite = apiPoolAnimator.arrayLength(items);
    const std::uint32_t compte = (std::min)(static_cast<std::uint32_t>(taille), capacite);
    if (compte == 0) return;

    const float now = apiPacingAnimator.timeGetTime(nullptr);
    if (!std::isfinite(now) || now <= 0.0f) return;

    if (!pacingJournalise) {
        pacingJournalise = true;
        Log("animator2d_pacing=active");
    }

    auto* const elements = reinterpret_cast<void* const*>(
        static_cast<const std::uint8_t*>(items) + apiPoolAnimator.enteteTableau);
    const bool peutLireCouche = apiMondePrete && apiMonde.objetComposant && apiMonde.coucheObjet;

    for (std::uint32_t i = 0; i < compte; ++i) {
        void* anim = elements[i];
        if (!anim) continue;

        const bool initialized = ReadFieldRaw<std::uint8_t>(anim, apiPacingAnimator.offAnimInitialized) != 0;
        const bool active = ReadFieldRaw<std::uint8_t>(anim, apiPacingAnimator.offAnimActive) != 0;
        const bool suspended = ReadFieldRaw<std::uint8_t>(anim, apiPacingAnimator.offAnimSuspended) != 0;
        const bool paused = ReadFieldRaw<std::uint8_t>(anim, apiPacingAnimator.offAnimPaused) != 0;
        const bool looping = ReadFieldRaw<std::uint8_t>(anim, apiPacingAnimator.offAnimLoop) != 0;
        const bool freezeAtZero = ReadFieldRaw<std::uint8_t>(anim, apiPacingAnimator.offAnimFreezeAtZero) != 0;
        const bool forceRefresh = ReadFieldRaw<std::uint8_t>(anim, apiPacingAnimator.offAnimForceRefresh) != 0;
        if (!initialized || !active || suspended || paused || !looping || freezeAtZero || forceRefresh) {
            continue;
        }

        if (ReadFieldRaw<void*>(anim, apiPacingAnimator.offAnimPending) != nullptr) continue;

        void* def = ReadFieldRaw<void*>(anim, apiPacingAnimator.offAnimDefinition);
        if (!def) continue;
        const std::int32_t frameRate = ReadFieldRaw<std::int32_t>(def, apiPacingAnimator.offDefFrameRate);
        if (frameRate <= 0) continue;

        const float lastFrameTime = ReadFieldRaw<float>(anim, apiPacingAnimator.offAnimLastFrameTime);
        const float frameDuration = 1.0f / static_cast<float>(frameRate);
        const float elapsed = now - lastFrameTime;
        if (!(elapsed >= frameDuration) || !std::isfinite(elapsed)) continue;

        void* currentAnim = ReadFieldRaw<void*>(anim, apiPacingAnimator.offAnimCurrent);
        if (!currentAnim) continue;
        void* animInstance = ReadFieldRaw<void*>(currentAnim, apiPacingAnimator.offAnimInstance);
        if (!animInstance) continue;
        const std::int32_t frameCount = static_cast<std::int32_t>(
            ReadFieldRaw<std::uint16_t>(animInstance, apiPacingAnimator.offInstanceFrameCount));
        if (frameCount <= 1) continue;

        bool sessionRendered = true;
        if (peutLireCouche && PointeurNatifUnity(anim)) {
            void* go = apiMonde.objetComposant(anim, nullptr);
            if (go && PointeurNatifUnity(go)) {
                const int couche = apiMonde.coucheObjet(go, nullptr);
                const int slot = SessionDeCouche(couche);
                if (EstSessionSecondaire(slot)) {
                    sessionRendered = (masqueSessionsRendues & (1u << slot)) != 0;
                }
            }
        }

        Animator2DPacingInput input{};
        input.now = now;
        input.lastFrameTime = lastFrameTime;
        input.frameRate = frameRate;
        input.frameCount = frameCount;
        input.sessionRendered = sessionRendered;
        input.looping = looping;
        input.initialized = initialized;
        input.active = active;
        input.suspended = suspended;
        input.paused = paused;
        input.freezeAtZero = freezeAtZero;
        input.forceRefresh = forceRefresh;
        input.hasPendingAnimation = false;

        if (sessionRendered) {
            if (static_cast<int>(elapsed / frameDuration) < 2) continue;
            void* renderer = ReadFieldRaw<void*>(anim, apiPacingAnimator.offAnimRenderer);
            if (!renderer) continue;
            void* rendClass = api.objectGetClass(renderer);
            if (!rendClass
                || (rendClass != apiPacingAnimator.classeAnimator2DRenderer
                    && !apiPacingAnimator.classIsSubclassOf(
                        rendClass, apiPacingAnimator.classeAnimator2DRenderer, false))) {
                continue;
            }
            input.currentFrame = ReadFieldRaw<std::int32_t>(anim, apiPacingAnimator.offAnimCurrentFrame);
            input.bufferState = static_cast<Animator2DBufferState>(
                ReadFieldRaw<std::int32_t>(renderer, apiPacingAnimator.offRendererBufferState));
            input.storedFrameIndex = ReadFieldRaw<std::int32_t>(
                renderer, apiPacingAnimator.offRendererStoredFrame);
        }

        const auto decision = ComputeAnimator2DPacing(input);
        if (decision.action != Animator2DPacingAction::None) {
            WriteFieldRaw<float>(anim, apiPacingAnimator.offAnimLastFrameTime, decision.adjustedLastFrameTime);
        }
    }
}

void MaintientPoolAnimator2D(std::uint64_t maintenantMs) {
    if (!apiPoolAnimatorPrete || !apiPoolAnimator.champThread || !apiPoolAnimator.champCts
        || !apiPoolAnimator.champFile) {
        return;
    }

    if (arretWorkersEnCours) {
        // Non-blocking poll on the Unity thread: keep handles alive until every worker exits.
        if (!ArreteWorkersElastiques(0)) return;
    }

    // Once active, the pool samples only the queue size to decide which workers to wake.
    if (dernierCtsAnimator && nbWorkersElastiques > 0) {
        void* queue = nullptr;
        apiPoolAnimator.fieldStaticGetValue(apiPoolAnimator.champFile, &queue);
        if (queue) {
            const std::int32_t taille = LitTailleFileBuffer(queue);
            const unsigned requis = ComputeActiveExtraAnimatorWorkers(taille, nbWorkersElastiques);
            for (unsigned i = 0; i < requis; ++i) {
                auto& w = workersElastiques[i];
                if (w.eventWake && !w.actif.load(std::memory_order_acquire)) {
                    SetEvent(w.eventWake);
                }
            }
        }
        if (maintenantMs == 0) maintenantMs = GetTickCount64();
        if (dernierControleDemarrageMs != 0 && (maintenantMs - dernierControleDemarrageMs) < 2000ULL) {
            return;
        }
    } else {
        if (maintenantMs == 0) maintenantMs = GetTickCount64();
        if (dernierControleDemarrageMs != 0 && (maintenantMs - dernierControleDemarrageMs) < 250ULL) {
            return;
        }
    }
    dernierControleDemarrageMs = maintenantMs;

    void* threadPrincipal = nullptr;
    void* cts = nullptr;
    apiPoolAnimator.fieldStaticGetValue(apiPoolAnimator.champThread, &threadPrincipal);
    apiPoolAnimator.fieldStaticGetValue(apiPoolAnimator.champCts, &cts);
    if (!threadPrincipal || !cts) return;
    if (cts == dernierCtsAnimator && nbWorkersElastiques > 0) return;
    if (!apiPoolAnimator.threadVivant(threadPrincipal, nullptr)) return;
    if (apiPoolAnimator.ctsAnnule(cts, nullptr)) return;

    const unsigned coeurs = NombreCoeursLogiques();
    const unsigned maxExtra = ComputeExtraAnimatorWorkers(coeurs, LitSurchargeWorkersAnimator());
    DemarreWorkersElastiques(cts, maxExtra, coeurs, 0);
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
