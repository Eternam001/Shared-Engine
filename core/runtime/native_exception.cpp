#include "native_exception.h"
#include "runtime_state.h"
#include <psapi.h>
#include <cstdio>
#include <cwchar>
#include <iterator>

namespace shared_engine {

static std::atomic<int> crashLogCount{0};

LONG CALLBACK VehCrashDiagnostic(PEXCEPTION_POINTERS info) {
    if (!info || !info->ExceptionRecord) return EXCEPTION_CONTINUE_SEARCH;
    const DWORD code = info->ExceptionRecord->ExceptionCode;
    // Avoid extra stack use and the loader lock on stack overflow.
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION
        && code != EXCEPTION_INT_DIVIDE_BY_ZERO) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (crashLogCount.fetch_add(1, std::memory_order_relaxed) >= 12) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    const auto rip = reinterpret_cast<std::uintptr_t>(info->ExceptionRecord->ExceptionAddress);
    char modName[128] = "?";
    std::uintptr_t rva = 0;
    // Query the kernel for the UTF-16 module path without taking the loader lock.
    MEMORY_BASIC_INFORMATION mbi{};
    if (VirtualQuery(reinterpret_cast<LPCVOID>(rip), &mbi, sizeof(mbi)) && mbi.Type == MEM_IMAGE
        && mbi.AllocationBase) {
        rva = rip - reinterpret_cast<std::uintptr_t>(mbi.AllocationBase);
        wchar_t fullW[512]{};
        const DWORD len = K32GetMappedFileNameW(GetCurrentProcess(), mbi.AllocationBase, fullW,
                                                static_cast<DWORD>(std::size(fullW)));
        if (len > 0 && len < std::size(fullW)) {
            fullW[len] = L'\0';
            const wchar_t* baseW = std::wcsrchr(fullW, L'\\');
            const wchar_t* wideName = baseW ? baseW + 1 : fullW;
            const int utf8Len = WideCharToMultiByte(CP_UTF8, 0, wideName, -1, modName,
                                                    static_cast<int>(sizeof(modName)), nullptr, nullptr);
            if (utf8Len <= 0) {
                modName[0] = '?';
                modName[1] = '\0';
            }
        }
    }
    const std::uintptr_t faultAddr = info->ExceptionRecord->NumberParameters >= 2
        ? static_cast<std::uintptr_t>(info->ExceptionRecord->ExceptionInformation[1]) : 0;
    const unsigned long rw = info->ExceptionRecord->NumberParameters >= 1
        ? static_cast<unsigned long>(info->ExceptionRecord->ExceptionInformation[0]) : 0;
    char msg[256]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                "exception_native=code=0x%08lx mod=%s rva=0x%llx rip=0x%llx rw=%lu addr=0x%llx tid=%lu",
                code, modName, static_cast<unsigned long long>(rva),
                static_cast<unsigned long long>(rip), rw,
                static_cast<unsigned long long>(faultAddr), GetCurrentThreadId());
    TryLog(msg);
    return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace shared_engine
