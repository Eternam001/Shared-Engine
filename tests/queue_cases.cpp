#include "test_check.h"

namespace shared_engine {

namespace {

bool locked{};
bool polling{};
int exits{};
std::int32_t head{}, size{}, version{};
void* array{};

void InstallQueue(std::uint32_t (*length)(void*)) {
    auto& pool = apiPoolAnimator;
    pool.champQueueArray = &array;
    pool.champQueueHead = &head;
    pool.champQueueSize = &size;
    pool.champQueueVersion = &version;
    pool.enteteTableau = 0;
    pool.arrayLength = length;
    pool.spinLockEnter = [](void*, bool* taken, const void*) { CHECK(!locked); locked = *taken = true; };
    pool.spinLockExit = [](void*, bool, const void*) { CHECK(locked); locked = false; ++exits; };
    api.fieldGetValue = [](void*, void* field, void* out) {
        CHECK(locked || (polling && field == &size));
        if (field == apiPoolAnimator.champQueueArray) *static_cast<void**>(out) = *static_cast<void**>(field);
        else *static_cast<std::int32_t*>(out) = *static_cast<std::int32_t*>(field);
    };
    pool.fieldSetValue = [](void*, void* field, void* value) {
        CHECK(locked);
        *static_cast<std::int32_t*>(field) = *static_cast<std::int32_t*>(value);
    };

}

} // namespace

void CheckAnimatorQueue() {
    int target{}, animation{};
    BufferRequestIl2Cpp items[]{{&animation, nullptr, 3, 0}, {&target, &animation, 17, 0}};
    array = items;
    head = 1;
    size = 2;
    version = 9;
    InstallQueue([](void*) { return 2u; });
    auto request = items[0];
    CHECK(!DepileBufferSousSpinLock(items, &locked, 2, request));
    CHECK(!request.target && !locked && exits == 1 && size == 2 && version == 9);
    CHECK(DepileBufferSousSpinLock(items, &locked, 1, request));
    CHECK(request.target == &target && request.animation == &animation && request.id == 17);
    CHECK(!items[1].target && !items[1].animation && items[0].id == 3);
    CHECK(!locked && exits == 2 && head == 0 && size == 1 && version == 10);
    head = 2;
    CHECK(!DepileBufferSousSpinLock(items, &locked, 0, request));
    CHECK(!request.target && !locked && exits == 3 && size == 1 && version == 10);
}

void CheckAnimatorWorker() {
    static int domain{}, animator{}, animation{}, mainWorker{}, token{}, completed{};
    static HANDLE finished = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    static std::atomic<int> attached{}, detached{};
    CHECK(finished);
    constexpr int wake = AnimatorWorkerWakeThreshold(0);
    constexpr int sleep = AnimatorWorkerSleepThreshold(0);
    std::array<BufferRequestIl2Cpp, wake> items{};
    for (int i = 0; i < wake; ++i) items[i] = {&animator, &animation, i, 0};
    array = items.data();
    size = wake;
    polling = true;
    InstallQueue([](void*) { return static_cast<unsigned>(AnimatorWorkerWakeThreshold(0)); });
    auto& pool = apiPoolAnimator;
    apiPoolAnimatorPrete = true;
    api.domainGet = []() -> void* { return &domain; };
    pool.threadAttach = [](void* d) { CHECK(d == &domain); ++attached; return d; };
    pool.threadDetach = [](void* d) { CHECK(d == &domain); ++detached; };
    pool.champFile = &array;
    pool.champCts = &token;
    pool.champThread = &mainWorker;
    pool.fieldStaticGetValue = [](void* field, void* out) { *static_cast<void**>(out) = field; };
    pool.classGetStaticFieldData = [](void*) -> void* { return &locked; };
    pool.ctsAnnule = [](void*, const void*) { return false; };
    pool.calculeBuffer = [](void* obj, int id, void* data, const void*) {
        CHECK(!locked && obj == &animator && data == &animation && id == completed);
        ++completed;
        if (size == AnimatorWorkerSleepThreshold(0)) CHECK(SetEvent(finished));
    };

    CHECK(DemarreWorkersElastiques(&token, 1, 4));
    MaintientPoolAnimator2D(100);
    CHECK(WaitForSingleObject(finished, 5000) == WAIT_OBJECT_0);
    CHECK(ArreteWorkersElastiques());
    CHECK(attached == 1 && detached == 1 && !eventArretWorkers && !nbWorkersElastiques);
    CHECK(completed == wake - sleep && version == completed && exits == completed);
    CHECK(head == completed && size == sleep && items[head].target == &animator);
    CHECK(!workersElastiques[0].thread && !workersElastiques[0].eventWake);
    CHECK(CloseHandle(finished));

    // Verify a slow worker keeps its thread/event handles alive until exit and blocks pool reuse.
    static HANDLE entered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    static HANDLE release = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CHECK(entered && release);
    for (int i = 0; i < wake; ++i) items[i] = {&animator, &animation, i, 0};
    head = 0;
    size = wake;
    pool.calculeBuffer = [](void*, int, void*, const void*) {
        SetEvent(entered);
        WaitForSingleObject(release, 5000);
    };
    CHECK(DemarreWorkersElastiques(&token, 1, 4));
    MaintientPoolAnimator2D(200);
    CHECK(WaitForSingleObject(entered, 5000) == WAIT_OBJECT_0);
    CHECK(!ArreteWorkersElastiques(30));
    CHECK(arretWorkersEnCours && eventArretWorkers && nbWorkersElastiques == 1);
    CHECK(workersElastiques[0].thread && workersElastiques[0].eventWake);
    CHECK(!DemarreWorkersElastiques(&token, 1, 4, 0));
    CHECK(SetEvent(release));
    CHECK(ArreteWorkersElastiques(5000));
    CHECK(attached == 2 && detached == 2 && !arretWorkersEnCours && !eventArretWorkers && !nbWorkersElastiques);
    CHECK(!workersElastiques[0].thread && !workersElastiques[0].eventWake);
    CHECK(CloseHandle(entered) && CloseHandle(release));
}

} // namespace shared_engine
