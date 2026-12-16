#include "runtime/log_files.h"
#include "presentation/renderers/d3d12_diagnostics.h"
#include "standalone/diagnostics/crash_report.h"
#include "standalone/diagnostics/log_archive.h"
#include "standalone/diagnostics/session_diagnostics.h"
#include "test_check.h"
#include <dbghelp.h>
#include <dxgi.h>
#include <setupapi.h>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace {

namespace fs = std::filesystem;
constexpr DWORD TestCrash = 0xe0412031;
constexpr wchar_t JournalFormat[] = L"shared-engine-%lu-%016llx.log";
constexpr wchar_t PerformanceFormat[] = L"shared-engine-perf-%lu-%016llx.log";

std::string ReadFileContents(const fs::path& path) {
    std::ifstream stream(path, std::ios::binary);
    CHECK(stream.is_open());
    return std::string(std::istreambuf_iterator<char>(stream), std::istreambuf_iterator<char>());
}

int RaiseFixtureCrash() {
    using namespace shared_engine;
    for (unsigned i = 0; i < 40; ++i) gpu_trace::Event(1, "resize", S_OK, S_OK, i, 800);
    gpu_trace::Mark(gpu_trace::activeMask, 1, true);
    gpu_trace::Event(1, "present", DXGI_ERROR_DEVICE_REMOVED, DXGI_ERROR_DEVICE_HUNG);
    // A writer that faults inside its critical section must not hang the report.
    AcquireSRWLockExclusive(&gpu_trace::frames[1].lock);
    __try {
        RaiseException(0xe0412030, 0, 0, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
    RaiseException(TestCrash, EXCEPTION_NONCONTINUABLE, 0, nullptr);
    return 1;
}

std::wstring previousSentinelPath;

LONG WINAPI PreviousSentinelFilter(EXCEPTION_POINTERS*) noexcept {
    if (!previousSentinelPath.empty()) {
        const HANDLE marker = CreateFileW(previousSentinelPath.c_str(), GENERIC_WRITE, 0, nullptr,
                                          CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (marker != INVALID_HANDLE_VALUE) CloseHandle(marker);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

int CrashChild(const wchar_t* name) {
    const auto directory = shared_engine::OpenLogDirectory(nullptr, name);
    CHECK(!directory.empty());
    previousSentinelPath = shared_engine::LogPathInDirectory(directory.c_str(), L"previous-filter-called.marker");
    SetUnhandledExceptionFilter(PreviousSentinelFilter);
    CHECK(shared_engine::standalone::StartCrashReporting(nullptr, directory.c_str()));
    return RaiseFixtureCrash();
}

int SessionChild() {
    using shared_engine::standalone::OpenSessionLog;
    // Keep both logs open as they would be during a real session.
    CHECK(OpenSessionLog(nullptr, JournalFormat) != INVALID_HANDLE_VALUE);
    CHECK(OpenSessionLog(nullptr, PerformanceFormat) != INVALID_HANDLE_VALUE);
    return RaiseFixtureCrash();
}

void RunCrashingChild(const fs::path& executable, const std::wstring& arguments, const fs::path& temporary = {}) {
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    std::wstring command = L"\"" + executable.wstring() + L"\" " + arguments;
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    wchar_t previous[MAX_PATH]{};
    DWORD length = 0;
    if (!temporary.empty()) {
        length = GetEnvironmentVariableW(L"TMP", previous, MAX_PATH);
        CHECK(length < MAX_PATH);
        CHECK(SetEnvironmentVariableW(L"TMP", temporary.c_str()));
    }
    const BOOL started = CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
                                         nullptr, nullptr, &startup, &process);
    if (!temporary.empty()) CHECK(SetEnvironmentVariableW(L"TMP", length ? previous : nullptr));
    CHECK(started);
    CloseHandle(process.hThread);
    const DWORD wait = WaitForSingleObject(process.hProcess, 12000);
    if (wait != WAIT_OBJECT_0) TerminateProcess(process.hProcess, 1);
    DWORD exitCode = 0;
    CHECK(GetExitCodeProcess(process.hProcess, &exitCode));
    CloseHandle(process.hProcess);
    CHECK(wait == WAIT_OBJECT_0 && exitCode == TestCrash);
}

std::wstring VerifyCrashReport(const fs::path& directory) {
    constexpr std::wstring_view prefix = L"shared-engine-crash-";
    fs::path reportPath;
    fs::path dumpPath;
    unsigned files = 0;
    for (const auto& entry : fs::directory_iterator(directory)) {
        if (entry.path().filename().wstring().compare(0, prefix.size(), prefix) != 0) continue;
        ++files;
        if (entry.path().extension() == L".log") reportPath = entry.path();
        if (entry.path().extension() == L".dmp") dumpPath = entry.path();
    }
    CHECK(files == 2 && !reportPath.empty() && !dumpPath.empty());
    const auto report = ReadFileContents(reportPath);
    CHECK(report.find("crash_unhandled code=0xe0412031 thread=") != std::string::npos);
    CHECK(report.find("crash_frame frame=0 ") != std::string::npos);
    CHECK(report.find("crash_frame frame=1 ") != std::string::npos);
    CHECK(report.find("presenters_mask=0x2") != std::string::npos);
    CHECK(report.find("op=present hr=0x887a0005 reason=0x887a0006") != std::string::npos);
    CHECK(report.find("gpu_event seq=0 ") == std::string::npos);
    CHECK(report.find("gpu_event seq=9 ") < report.find("gpu_event seq=40 "));
    CHECK(report.find("crash_minidump=written utc=") != std::string::npos);
    CHECK(report.find("e0412030") == std::string::npos);

    auto dump = ReadFileContents(dumpPath);
    CHECK(dump.size() > sizeof(MINIDUMP_HEADER));
    MINIDUMP_HEADER header{};
    std::memcpy(&header, dump.data(), sizeof(header));
    CHECK(header.Signature == MINIDUMP_SIGNATURE);
    CHECK((header.Flags & MiniDumpWithFullMemory) == 0);
    CHECK((header.Flags & MiniDumpFilterMemory) != 0);
    PMINIDUMP_DIRECTORY stream = nullptr;
    PVOID data = nullptr;
    ULONG size = 0;
    CHECK(MiniDumpReadDumpStream(dump.data(), ExceptionStream, &stream, &data, &size));
    CHECK(size >= sizeof(MINIDUMP_EXCEPTION_STREAM));
    MINIDUMP_EXCEPTION_STREAM exception{};
    std::memcpy(&exception, data, sizeof(exception));
    CHECK(exception.ExceptionRecord.ExceptionCode == TestCrash);
    CHECK(reportPath.stem() == dumpPath.stem());
    CHECK(fs::remove(reportPath));
    CHECK(fs::remove(dumpPath));
    return reportPath.filename().wstring().substr(prefix.size());
}

void TestCrashReport(const fs::path& executable, const std::wstring& directoryName, const fs::path& directory) {
    RunCrashingChild(executable, L"--child " + directoryName);
    CHECK(!fs::exists(directory / L"previous-filter-called.marker"));
    VerifyCrashReport(directory);
    CHECK(fs::remove(directory));
}

void TestSessionFallback(const fs::path& executable, const fs::path& folder) {
    CHECK(fs::create_directory(folder));
    const auto temporary = folder / L"temp";
    CHECK(fs::create_directory(temporary));
    const auto child = folder / executable.filename();
    CHECK(fs::copy_file(executable, child));
    const auto blocked = folder / shared_engine::standalone::DiagnosticDirectory;
    // A regular file at that location makes the installation's log directory unavailable.
    {
        std::ofstream file(blocked);
        CHECK(file.is_open());
    }
    RunCrashingChild(child, L"--session", temporary);

    const auto directory = temporary / shared_engine::standalone::DiagnosticDirectory;
    const auto logSuffix = VerifyCrashReport(directory);
    for (const auto* prefix : {L"shared-engine-", L"shared-engine-perf-"}) {
        const auto journal = directory / (prefix + logSuffix);
        const auto contents = ReadFileContents(journal);
        CHECK(contents.find("diagnostic_directory=temporary utc=") != std::string::npos);
        CHECK(contents.find("diagnostic_crash=enabled utc=") != std::string::npos);
        CHECK(fs::remove(journal));
    }
    for (const auto* path : {&directory, &blocked, &child, &temporary, &folder}) CHECK(fs::remove(*path));
}

UINT CALLBACK ExtractOne(PVOID context, UINT notification, UINT_PTR first, UINT_PTR) {
    if (notification != SPFILENOTIFY_FILEINCABINET) return NO_ERROR;
    auto& file = *reinterpret_cast<FILE_IN_CABINET_INFO_W*>(first);
    if (std::wstring_view(file.NameInCabinet) != L"shared-engine-91-0123456789abcdef.log") return FILEOP_ABORT;
    const auto& target = *static_cast<const fs::path*>(context);
    return wcscpy_s(file.FullTargetName, target.c_str()) == 0 ? FILEOP_DOIT : FILEOP_ABORT;
}

void TestArchive(const fs::path& directory, const fs::path& verification) {
    CHECK(fs::create_directory(directory));
    CHECK(fs::create_directory(verification));
    const auto finished = directory / L"shared-engine-91-0123456789abcdef.log";
    const auto archive = directory / L"shared-engine-91-0123456789abcdef.log.cab";
    const auto active = directory / L"shared-engine-perf-92-0123456789abcdef.log";
    const auto legacy = directory / L"shared-engine-93.log";
    // Verify the CAB with SetupAPI's fixed-size extraction target in a short directory.
    const auto copiedArchive = verification / archive.filename();
    const auto extracted = verification / L"extracted.log";
    const std::string contents(65536, 'a');
    for (const auto* path : {&finished, &active, &legacy}) {
        std::ofstream output(*path, std::ios::binary);
        output.write(contents.data(), contents.size());
        CHECK(output.good());
    }
    const HANDLE writer = CreateFileW(active.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(writer != INVALID_HANDLE_VALUE);
    shared_engine::standalone::ArchiveClosedLogs(directory.c_str());
    CHECK(CloseHandle(writer));
    CHECK(!fs::exists(finished));
    CHECK(fs::file_size(archive) < contents.size());
    CHECK(ReadFileContents(active) == contents);
    CHECK(ReadFileContents(legacy) == contents);
    CHECK(fs::copy_file(archive, copiedArchive));
    CHECK(SetupIterateCabinetW(copiedArchive.c_str(), 0, ExtractOne, const_cast<fs::path*>(&extracted)));
    CHECK(ReadFileContents(extracted) == contents);
    for (const auto* path : {&archive, &active, &legacy, &extracted, &copiedArchive, &verification}) CHECK(fs::remove(*path));
    CHECK(fs::remove(directory));
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc == 3 && std::wstring_view(argv[1]) == L"--child") return CrashChild(argv[2]);
    if (argc == 2 && std::wstring_view(argv[1]) == L"--session") return SessionChild();
    CHECK(argc == 1);
    wchar_t executable[MAX_PATH]{};
    const DWORD length = GetModuleFileNameW(nullptr, executable, MAX_PATH);
    CHECK(length > 0 && length < MAX_PATH);
    const auto parent = fs::path(executable).parent_path();
    const auto suffix = std::to_wstring(GetCurrentProcessId()) + L"-" + std::to_wstring(GetTickCount64());
    const auto longRootName = L"long-fixture-" + suffix + std::wstring(55, L'x');
    const fs::path longRoot(shared_engine::LogPathInDirectory(parent.native(), longRootName));
    CHECK(fs::create_directory(longRoot));
    const auto crashDirectory = longRootName + L"\\crash-" + std::wstring(195, L'x');
    const fs::path crashPath(shared_engine::LogPathInDirectory(parent.native(), crashDirectory));
    CHECK(crashPath.native().size() > MAX_PATH);
    TestCrashReport(executable, crashDirectory, crashPath);
    const fs::path archivePath(shared_engine::LogPathInDirectory(longRoot.native(), L"archive-\u00e9-" + std::wstring(195, L'x')));
    CHECK(archivePath.native().size() > MAX_PATH);
    TestArchive(archivePath, parent / (L"extract-" + suffix));
    CHECK(fs::remove(longRoot));
    TestSessionFallback(executable, parent / (L"fallback-" + suffix));
}
