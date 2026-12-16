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
    pool.queueArrayField = &array;
    pool.queueHeadField = &head;
    pool.queueSizeField = &size;
    pool.queueVersionField = &version;
    pool.arrayHeaderBytes = 0;
    pool.arrayLength = length;
    pool.spinLockEnter = [](void*, bool* taken, const void*) { CHECK(!locked); locked = *taken = true; };
    pool.spinLockExit = [](void*, bool, const void*) { CHECK(locked); locked = false; ++exits; };
    api.fieldGetValue = [](void*, void* field, void* out) {
        CHECK(locked || (polling && field == &size));
        if (field == apiPoolAnimator.queueArrayField) *static_cast<void**>(out) = *static_cast<void**>(field);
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
    CHECK(!PopBufferUnderSpinLock(items, &locked, 2, request));
    CHECK(!request.target && !locked && exits == 1 && size == 2 && version == 9);
    CHECK(PopBufferUnderSpinLock(items, &locked, 1, request));
    CHECK(request.target == &target && request.animation == &animation && request.id == 17);
    CHECK(!items[1].target && !items[1].animation && items[0].id == 3);
    CHECK(!locked && exits == 2 && head == 0 && size == 1 && version == 10);
    head = 2;
    CHECK(!PopBufferUnderSpinLock(items, &locked, 0, request));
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
    animatorPoolApiReady = true;
    api.domainGet = []() -> void* { return &domain; };
    pool.threadAttach = [](void* d) { CHECK(d == &domain); ++attached; return d; };
    pool.threadDetach = [](void* d) { CHECK(d == &domain); ++detached; };
    pool.queueField = &array;
    pool.ctsField = &token;
    pool.threadField = &mainWorker;
    pool.fieldStaticGetValue = [](void* field, void* out) { *static_cast<void**>(out) = field; };
    pool.classGetStaticFieldData = [](void*) -> void* { return &locked; };
    pool.ctsCancelled = [](void*, const void*) { return false; };
    pool.computeBuffer = [](void* obj, int id, void* data, const void*) {
        CHECK(!locked && obj == &animator && data == &animation && id == completed);
        ++completed;
        if (size == AnimatorWorkerSleepThreshold(0)) CHECK(SetEvent(finished));
    };

    CHECK(StartElasticWorkers(&token, 1, 4));
    MaintainAnimator2DPool(100);
    CHECK(WaitForSingleObject(finished, 5000) == WAIT_OBJECT_0);
    CHECK(StopElasticWorkers());
    CHECK(attached == 1 && detached == 1 && !workersStopEvent && !elasticWorkerCount);
    CHECK(completed == wake - sleep && version == completed && exits == completed);
    CHECK(head == completed && size == sleep && items[head].target == &animator);
    CHECK(!elasticWorkers[0].thread && !elasticWorkers[0].eventWake);
    CHECK(CloseHandle(finished));

    // Verify a slow worker keeps its thread/event handles alive until exit and blocks pool reuse.
    static HANDLE entered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    static HANDLE release = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    CHECK(entered && release);
    for (int i = 0; i < wake; ++i) items[i] = {&animator, &animation, i, 0};
    head = 0;
    size = wake;
    pool.computeBuffer = [](void*, int, void*, const void*) {
        SetEvent(entered);
        WaitForSingleObject(release, 5000);
    };
    CHECK(StartElasticWorkers(&token, 1, 4));
    MaintainAnimator2DPool(200);
    CHECK(WaitForSingleObject(entered, 5000) == WAIT_OBJECT_0);
    CHECK(!StopElasticWorkers(30));
    CHECK(stoppingWorkers && workersStopEvent && elasticWorkerCount == 1);
    CHECK(elasticWorkers[0].thread && elasticWorkers[0].eventWake);
    CHECK(!StartElasticWorkers(&token, 1, 4, 0));
    CHECK(SetEvent(release));
    CHECK(StopElasticWorkers(5000));
    CHECK(attached == 2 && detached == 2 && !stoppingWorkers && !workersStopEvent && !elasticWorkerCount);
    CHECK(!elasticWorkers[0].thread && !elasticWorkers[0].eventWake);
    CHECK(CloseHandle(entered) && CloseHandle(release));
}

} // namespace shared_engine
