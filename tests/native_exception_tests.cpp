#include "runtime/native_exception.h"
#include "test_check.h"
#include <cstring>

namespace {
unsigned records = 0;
char lastRecord[256]{};
}

namespace shared_engine {
void TryLog(const char* line) noexcept {
    ++records;
    CHECK(strcpy_s(lastRecord, line) == 0);
}
} // namespace shared_engine

int main() {
    using shared_engine::VehCrashDiagnostic;
    // Exercise the diagnostic callback directly, without installing a handler.
    EXCEPTION_RECORD record{};
    EXCEPTION_POINTERS info{};
    CHECK(VehCrashDiagnostic(nullptr) == EXCEPTION_CONTINUE_SEARCH);
    CHECK(VehCrashDiagnostic(&info) == EXCEPTION_CONTINUE_SEARCH);
    info.ExceptionRecord = &record;
    for (DWORD code : {EXCEPTION_STACK_OVERFLOW, EXCEPTION_BREAKPOINT}) {
        record.ExceptionCode = code;
        CHECK(VehCrashDiagnostic(&info) == EXCEPTION_CONTINUE_SEARCH);
    }
    CHECK(records == 0);
    record.ExceptionAddress = &record;
    record.ExceptionCode = EXCEPTION_ACCESS_VIOLATION;
    record.NumberParameters = 2;
    record.ExceptionInformation[0] = 1;
    record.ExceptionInformation[1] = 0x1234;
    CHECK(VehCrashDiagnostic(&info) == EXCEPTION_CONTINUE_SEARCH);
    CHECK(records == 1);
    CHECK(std::strstr(lastRecord, "rw=1 addr=0x1234 "));
    record.NumberParameters = 0;
    record.ExceptionAddress = reinterpret_cast<PVOID>(&VehCrashDiagnostic);
    record.ExceptionCode = EXCEPTION_INT_DIVIDE_BY_ZERO;
    CHECK(VehCrashDiagnostic(&info) == EXCEPTION_CONTINUE_SEARCH);
    CHECK(records == 2 && std::strstr(lastRecord, "mod=native_exception.exe ") && std::strstr(lastRecord, "rw=0 addr=0x0 "));
    record.ExceptionCode = EXCEPTION_ILLEGAL_INSTRUCTION;
    for (unsigned i = 0; i < 32; ++i) CHECK(VehCrashDiagnostic(&info) == EXCEPTION_CONTINUE_SEARCH);
    CHECK(records == 12);
}
