#include "session_diagnostics.h"
#include "crash_report.h"
#include "log_archive.h"
#include "runtime/log_files.h"
#include "session_header.h"
#include <d3d12.h>
#include <cstring>

namespace shared_engine::standalone {
namespace {

INIT_ONCE started = INIT_ONCE_STATIC_INIT;
std::wstring logDirectory;
bool crashReporting = false;
bool temporaryFallback = false;

// The standalone host opens its journal before Unity creates the device.
// Opt in per process: forced breadcrumbs have a measurable rendering cost.
void ConfigureDred(HANDLE log) noexcept {
    wchar_t value[2]{};
    if (GetEnvironmentVariableW(L"SHARED_ENGINE_DRED", value, 2) != 1 || value[0] != L'1') return;
    HMODULE library = LoadLibraryExW(L"d3d12.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto address = library ? GetProcAddress(library, "D3D12GetDebugInterface") : nullptr;
    decltype(&D3D12GetDebugInterface) getDebug = nullptr;
    std::memcpy(&getDebug, &address, sizeof(getDebug));
    ID3D12DeviceRemovedExtendedDataSettings* settings = nullptr;
    if (getDebug && SUCCEEDED(getDebug(IID_PPV_ARGS(&settings))) && settings) {
        settings->SetAutoBreadcrumbsEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
        settings->SetPageFaultEnablement(D3D12_DRED_ENABLEMENT_FORCED_ON);
        settings->Release();
        // Keep the module loaded so the process-wide settings survive until device creation.
        WriteLogLine(log, "diagnostic_dred=requested", true);
    } else {
        if (library) FreeLibrary(library);
        WriteLogLine(log, "diagnostic_dred=unavailable", true);
    }
}

struct LogRequest {
    HMODULE module;
    const wchar_t* filenameFormat;
    HANDLE file = INVALID_HANDLE_VALUE;
};

BOOL CALLBACK InitializeDiagnostics(PINIT_ONCE, PVOID parameter, PVOID*) noexcept {
    auto& request = *static_cast<LogRequest*>(parameter);
    auto directory = OpenLogDirectory(request.module, DiagnosticDirectory);
    request.file = OpenProcessLogInDirectory(directory, request.filenameFormat);
    if (request.file == INVALID_HANDLE_VALUE) {
        wchar_t temporary[MAX_PATH + 1]{};
        const DWORD length = GetTempPathW(MAX_PATH + 1, temporary);
        if (!length || length >= MAX_PATH + 1) return FALSE;
        directory = CreateLogDirectory(temporary, DiagnosticDirectory);
        request.file = OpenProcessLogInDirectory(directory, request.filenameFormat);
        if (request.file == INVALID_HANDLE_VALUE) return FALSE;
        temporaryFallback = true;
    }

    // Pick one destination per process so its logs, dump and archives are together.
    logDirectory.swap(directory);
    // Collect the header before installing a handler that may need to reuse it.
    WriteDiagnosticHeader(request.file, request.module);
    ConfigureDred(request.file);
    crashReporting = StartCrashReporting(request.module, logDirectory.c_str());
    ScheduleLogArchives(request.module, logDirectory.c_str(), request.file);
    return TRUE;
}

} // namespace

HANDLE OpenSessionLog(HMODULE module, const wchar_t* filenameFormat) noexcept {
    LogRequest request{module, filenameFormat};
    if (!InitOnceExecuteOnce(&started, InitializeDiagnostics, &request, nullptr)) return INVALID_HANDLE_VALUE;
    HANDLE log = request.file;
    if (log == INVALID_HANDLE_VALUE) {
        log = OpenProcessLogInDirectory(logDirectory, filenameFormat);
        if (log == INVALID_HANDLE_VALUE) return log;
        WriteDiagnosticHeader(log, module);
    }
    WriteLogLine(log, temporaryFallback ? "diagnostic_directory=temporary" : "diagnostic_directory=installation", true);
    WriteLogLine(log, crashReporting ? "diagnostic_crash=enabled" : "diagnostic_crash=unavailable", true);
    return log;
}

} // namespace shared_engine::standalone
