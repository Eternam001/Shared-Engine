#include "crash_report.h"
#include "runtime/log_files.h"
#include "presentation/renderers/d3d12_diagnostics.h"
#include "session_header.h"
#include <dbghelp.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <memory>
#include <new>

namespace shared_engine::standalone {
namespace {

constexpr DWORD CaptureTimeoutMs = 5000;
constexpr unsigned MaximumFrames = 64;

struct ReportPaths {
    std::wstring report;
    std::wstring dump;
    std::wstring temporaryDump;
};

struct Reporter {
    HMODULE module = nullptr;
    HANDLE request = nullptr;
    HANDLE complete = nullptr;
    std::atomic<bool> enabled{false};
    decltype(&MiniDumpWriteDump) writeDump = nullptr;
    const ReportPaths* paths = nullptr;
    std::atomic<DWORD> threadId{0};
    CONTEXT context{};
    EXCEPTION_RECORD exception{};
};

struct StartParameters {
    HMODULE module;
    const wchar_t* directory;
};

Reporter reporter;
INIT_ONCE initialization = INIT_ONCE_STATIC_INIT;

bool UnwindFrame(CONTEXT& context) noexcept {
    const DWORD64 priorStack = context.Rsp;
    __try {
        DWORD64 imageBase = 0;
        if (auto* function = RtlLookupFunctionEntry(context.Rip, &imageBase, nullptr)) {
            PVOID handlerData = nullptr;
            DWORD64 establisherFrame = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, imageBase, context.Rip, function, &context,
                             &handlerData, &establisherFrame, nullptr);
        } else {
            DWORD64 returnAddress = 0;
            SIZE_T read = 0;
            if (!ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<LPCVOID>(context.Rsp),
                                   &returnAddress, sizeof(returnAddress), &read)
                || read != sizeof(returnAddress)) {
                return false;
            }
            context.Rip = returnAddress;
            context.Rsp += sizeof(returnAddress);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return context.Rip && context.Rsp > priorStack;
}

void WriteStack(HANDLE report, const CONTEXT& captured) noexcept {
    CONTEXT frame = captured;
    for (unsigned index = 0; index < MaximumFrames && frame.Rip; ++index) {
        MEMORY_BASIC_INFORMATION memory{};
        char moduleName[256] = "unknown";
        DWORD64 relative = frame.Rip;
        if (VirtualQuery(reinterpret_cast<LPCVOID>(frame.Rip), &memory, sizeof(memory)) && memory.AllocationBase) {
            relative -= reinterpret_cast<DWORD64>(memory.AllocationBase);
            wchar_t path[MAX_PATH]{};
            const DWORD length = GetModuleFileNameW(static_cast<HMODULE>(memory.AllocationBase), path, MAX_PATH);
            if (length && length < MAX_PATH) {
                const wchar_t* separator = std::wcsrchr(path, L'\\');
                if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, separator ? separator + 1 : path,
                                         -1, moduleName, static_cast<int>(sizeof(moduleName)), nullptr, nullptr)) {
                    strcpy_s(moduleName, "unknown");
                }
            }
        }
        char line[384]{};
        _snprintf_s(line, sizeof(line), _TRUNCATE, "crash_frame frame=%u module=\"%s\" rva=0x%llx pc=0x%llx",
                    index, moduleName, static_cast<unsigned long long>(relative),
                    static_cast<unsigned long long>(frame.Rip));
        WriteLogLine(report, line, true);
        if (!UnwindFrame(frame)) break;
    }
}

bool WriteDump(DWORD threadId) noexcept {
    const auto& paths = *reporter.paths;
    const HANDLE file = CreateFileW(paths.temporaryDump.c_str(), GENERIC_WRITE, 0,
                                    nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    EXCEPTION_POINTERS exception{&reporter.exception, &reporter.context};
    MINIDUMP_EXCEPTION_INFORMATION information{threadId, &exception, FALSE};
    constexpr auto type = static_cast<MINIDUMP_TYPE>(
        MiniDumpWithThreadInfo | MiniDumpFilterMemory | MiniDumpFilterModulePaths | MiniDumpWithoutOptionalData);
    const bool saved = reporter.writeDump(GetCurrentProcess(), GetCurrentProcessId(), file, type,
                                          &information, nullptr, nullptr) && FlushFileBuffers(file);
    CloseHandle(file);
    if (saved && MoveFileExW(paths.temporaryDump.c_str(), paths.dump.c_str(), MOVEFILE_WRITE_THROUGH)) return true;
    DeleteFileW(paths.temporaryDump.c_str());
    return false;
}

DWORD WINAPI WriteReport(void*) noexcept {
    if (WaitForSingleObject(reporter.request, INFINITE) != WAIT_OBJECT_0) return 0;
    const DWORD threadId = reporter.threadId.load(std::memory_order_acquire);
    const HANDLE report = CreateFileW(reporter.paths->report.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                                      nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (report != INVALID_HANDLE_VALUE) {
        WriteDiagnosticHeader(report, reporter.module);
        char event[128]{};
        _snprintf_s(event, sizeof(event), _TRUNCATE, "crash_unhandled code=0x%08lx thread=%lu",
                    reporter.exception.ExceptionCode, threadId);
        WriteLogLine(report, event, true);
        WriteStack(report, reporter.context);
        FlushFileBuffers(report);
    }
    const bool dumped = WriteDump(threadId);
    if (report != INVALID_HANDLE_VALUE) {
        // The device-removal event may wake a presenter while the dump is being written.
        gpu_trace::Snapshot([report](const char* line) { WriteLogLine(report, line, false); });
        WriteLogLine(report, dumped ? "crash_minidump=written" : "crash_minidump=unavailable", true);
        FlushFileBuffers(report);
        CloseHandle(report);
    }
    SetEvent(reporter.complete);
    return 0;
}

LONG WINAPI ReportUnhandledException(EXCEPTION_POINTERS* info) noexcept {
    const DWORD exitCode = (info && info->ExceptionRecord)
        ? info->ExceptionRecord->ExceptionCode
        : static_cast<DWORD>(ERROR_UNHANDLED_EXCEPTION);
    if (info && info->ExceptionRecord && info->ContextRecord) {
        const DWORD threadId = GetCurrentThreadId();
        DWORD expected = 0;
        if (reporter.threadId.compare_exchange_strong(expected, threadId, std::memory_order_acq_rel)) {
            reporter.exception = *info->ExceptionRecord;
            reporter.exception.ExceptionRecord = nullptr;
            reporter.context = *info->ContextRecord;
            SetEvent(reporter.request);
        } else if (expected == threadId) {
            TerminateProcess(GetCurrentProcess(), exitCode);
            return EXCEPTION_EXECUTE_HANDLER;
        }
        WaitForSingleObject(reporter.complete, CaptureTimeoutMs);
    }
    // After flushing the local diagnostic, exit with the original exception code.
    TerminateProcess(GetCurrentProcess(), exitCode);
    return EXCEPTION_EXECUTE_HANDLER;
}

BOOL CALLBACK InitializeReporter(PINIT_ONCE, PVOID parameter, PVOID*) noexcept {
    const auto& start = *static_cast<const StartParameters*>(parameter);
    std::unique_ptr<ReportPaths> paths(new (std::nothrow) ReportPaths{
        FormatProcessLogPath(start.directory, L"shared-engine-crash-%lu-%016llx.log"),
        FormatProcessLogPath(start.directory, L"shared-engine-crash-%lu-%016llx.dmp"),
        FormatProcessLogPath(start.directory, L"shared-engine-crash-%lu-%016llx.dmp.part"),
    });
    if (!paths || paths->report.empty() || paths->dump.empty() || paths->temporaryDump.empty()) return FALSE;

    const HMODULE dbghelp = LoadLibraryExW(L"dbghelp.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!dbghelp) return FALSE;
    const FARPROC writer = GetProcAddress(dbghelp, "MiniDumpWriteDump");
    static_assert(sizeof(writer) == sizeof(reporter.writeDump));
    std::memcpy(&reporter.writeDump, &writer, sizeof(writer));
    if (!reporter.writeDump) {
        FreeLibrary(dbghelp);
        return FALSE;
    }

    reporter.module = start.module;
    reporter.request = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    reporter.complete = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE worker = nullptr;
    if (reporter.request && reporter.complete) {
        HMODULE pinned = nullptr;
        // The installed process filter and its worker must remain valid until process exit.
        if (!start.module || GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                               reinterpret_cast<LPCWSTR>(&reporter), &pinned)) {
            worker = CreateThread(nullptr, 0, WriteReport, nullptr, 0, nullptr);
        }
    }
    if (!worker) {
        if (reporter.request) CloseHandle(reporter.request);
        if (reporter.complete) CloseHandle(reporter.complete);
        FreeLibrary(dbghelp);
        return FALSE;
    }
    // The pinned reporter uses these prepared paths for the rest of the process.
    reporter.paths = paths.release();
    CloseHandle(worker);
    ULONG stackReserve = 64 * 1024;
    SetThreadStackGuarantee(&stackReserve);
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    SetUnhandledExceptionFilter(ReportUnhandledException);
    reporter.enabled.store(true, std::memory_order_release);
    return TRUE;
}

} // namespace

bool StartCrashReporting(HMODULE module, const wchar_t* directory) noexcept {
    StartParameters parameters{module, directory};
    return InitOnceExecuteOnce(&initialization, InitializeReporter, &parameters, nullptr) != FALSE;
}

void RefreshCrashFilter() noexcept {
    if (!reporter.enabled.load(std::memory_order_acquire)) return;
    SetUnhandledExceptionFilter(ReportUnhandledException);
}

} // namespace shared_engine::standalone
