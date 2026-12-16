#include "log_archive.h"
#include "runtime/log_files.h"
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <io.h>
#include <iterator>
#include <new>
#include <string_view>
#include <sys/stat.h>
#include <fci.h>

namespace shared_engine::standalone {
namespace {

struct CabinetSource {
    const wchar_t* directory;
    int file;
    FILETIME lastWrite;
    const char* stagedName = nullptr;
};

struct ArchiveTask {
    std::wstring directory;
    HANDLE log = INVALID_HANDLE_VALUE;

    ~ArchiveTask() {
        if (log != INVALID_HANDLE_VALUE) CloseHandle(log);
    }
};
int archiveModuleAnchor = 0;
volatile LONG temporarySequence = 0;

std::wstring TempPath(const wchar_t* directory, const char* name) noexcept {
    const std::string_view token(name);
    wchar_t wideName[CB_MAX_CABINET_NAME]{};
    if (token.size() < 8 || token.size() >= std::size(wideName)
        || token.substr(0, 3) != "sdc" || token.substr(token.size() - 4) != ".tmp"
        || token.substr(3, token.size() - 7).find_first_not_of("0123456789abcdefABCDEF") != std::string_view::npos) {
        return {};
    }
    for (std::size_t i = 0; i < token.size(); ++i) wideName[i] = static_cast<wchar_t>(token[i]);
    return LogPathInDirectory(directory, wideName);
}

FNFCIALLOC(CabAllocate) { return std::malloc(cb); }
FNFCIFREE(CabFree) { std::free(memory); }
int DIAMONDAPI CabFilePlaced(PCCAB, LPSTR, long, BOOL fContinuation, void*) {
    return fContinuation ? -1 : 0;
}
BOOL DIAMONDAPI CabNext(PCCAB, ULONG, void*) { return FALSE; }
long DIAMONDAPI CabStatus(UINT typeStatus, ULONG, ULONG cb2, void*) {
    return typeStatus == statusCabinet ? static_cast<long>(cb2) : 0;
}

BOOL DIAMONDAPI CabTemp(char* name, int capacity, void*) {
    // FCI reserves its scratch paths itself using exclusive creation.
    return _snprintf_s(name, capacity, _TRUNCATE, "sdc%08lx%016llx%08lx.tmp", GetCurrentProcessId(),
                       static_cast<unsigned long long>(GetTickCount64()),
                       static_cast<unsigned long>(InterlockedIncrement(&temporarySequence))) >= 0;
}

FNFCIOPEN(CabOpen) {
    const auto& source = *static_cast<CabinetSource*>(pv);
    const auto path = TempPath(source.directory, pszFile);
    if (path.empty()) {
        *err = EINVAL;
        return -1;
    }
    if (source.stagedName && std::strcmp(pszFile, source.stagedName) == 0) oflag &= ~_O_EXCL;
    int file = -1;
    *err = _wsopen_s(&file, path.c_str(), oflag | _O_BINARY, _SH_DENYNO, pmode);
    return file;
}

UINT DIAMONDAPI CabRead(INT_PTR hf, void* memory, UINT cb, int* err, void*) {
    const int count = _read(static_cast<int>(hf), memory, cb);
    if (count < 0) *err = errno;
    return static_cast<UINT>(count);
}

UINT DIAMONDAPI CabWrite(INT_PTR hf, void* memory, UINT cb, int* err, void*) {
    const int count = _write(static_cast<int>(hf), memory, cb);
    if (count < 0) *err = errno;
    return static_cast<UINT>(count);
}

int DIAMONDAPI CabClose(INT_PTR hf, int* err, void*) {
    const int result = _close(static_cast<int>(hf));
    if (result < 0) *err = errno;
    return result;
}

long DIAMONDAPI CabSeek(INT_PTR hf, long dist, int seektype, int* err, void*) {
    const long result = _lseek(static_cast<int>(hf), dist, seektype);
    if (result < 0) *err = errno;
    return result;
}

FNFCIDELETE(CabDelete) {
    const auto path = TempPath(static_cast<CabinetSource*>(pv)->directory, pszFile);
    if (path.empty()) {
        *err = EINVAL;
        return -1;
    }
    const int result = _wremove(path.c_str());
    if (result < 0) *err = errno;
    return result;
}

INT_PTR DIAMONDAPI CabOpenSource(LPSTR, USHORT* pdate, USHORT* ptime, USHORT* pattribs, int* err, void* pv) {
    auto& source = *static_cast<CabinetSource*>(pv);
    *pdate = 0x21; // 1980-01-01 if the original timestamp is outside DOS range.
    *ptime = 0;
    FileTimeToDosDateTime(&source.lastWrite, pdate, ptime);
    *pattribs = _A_ARCH;
    if (_lseek(source.file, 0, SEEK_SET) < 0) {
        *err = errno;
        return -1;
    }
    const int duplicate = _dup(source.file);
    if (duplicate < 0) *err = errno;
    return duplicate;
}

bool Compress(CabinetSource& source, const wchar_t* originalName, const wchar_t* archivePath, DWORD originalSize) noexcept {
    char name[MAX_PATH]{};
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, originalName, -1, name, sizeof(name), nullptr, nullptr)) {
        return false;
    }
    CCAB settings{};
    settings.cb = MAXLONG;
    settings.cbFolderThresh = MAXLONG;
    settings.iCab = 1;
    settings.setID = 1;
    if (!CabTemp(settings.szCab, sizeof(settings.szCab), nullptr)) return false;
    const auto staged = TempPath(source.directory, settings.szCab);
    if (staged.empty()) return false;
    const HANDLE reservation = CreateFileW(staged.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW,
                                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (reservation == INVALID_HANDLE_VALUE) return false;
    CloseHandle(reservation);
    source.stagedName = settings.szCab;

    ERF errors{};
    const HFCI cabinet = FCICreate(&errors, CabFilePlaced, CabAllocate, CabFree, CabOpen, CabRead,
                                   CabWrite, CabClose, CabSeek, CabDelete, CabTemp, &settings, &source);
    bool complete = false;
    if (cabinet) {
        complete = FCIAddFile(cabinet, name, name, FALSE, CabNext, CabStatus, CabOpenSource, tcompTYPE_MSZIP)
            && FCIFlushCabinet(cabinet, FALSE, CabNext, CabStatus);
        complete = FCIDestroy(cabinet) && complete;
    }
    if (complete) {
        const HANDLE stagedFile = CreateFileW(staged.c_str(), GENERIC_WRITE, FILE_SHARE_READ,
                                             nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (stagedFile != INVALID_HANDLE_VALUE) {
            LARGE_INTEGER size{};
            const bool smaller = GetFileSizeEx(stagedFile, &size) && size.QuadPart > 0 && size.QuadPart < originalSize;
            const bool ready = smaller && FlushFileBuffers(stagedFile);
            CloseHandle(stagedFile);
            if (ready && MoveFileExW(staged.c_str(), archivePath, MOVEFILE_WRITE_THROUGH)) return true;
        }
    }
    DeleteFileW(staged.c_str());
    return false;
}

void ArchiveOne(const wchar_t* directory, const wchar_t* name) noexcept {
    wchar_t archiveName[MAX_PATH]{};
    if (_snwprintf_s(archiveName, MAX_PATH, _TRUNCATE, L"%ls.cab", name) < 0) return;
    const auto original = LogPathInDirectory(directory, name);
    const auto archive = LogPathInDirectory(directory, archiveName);
    if (original.empty() || archive.empty()) return;
    // Never recompress a leftover source over an existing archive. MoveFileExW
    // still refuses replacement if another worker publishes after this check.
    if (GetFileAttributesW(archive.c_str()) != INVALID_FILE_ATTRIBUTES) return;
    // An exclusive handle keeps active journals intact and gives deletion a stable file identity.
    const HANDLE file = CreateFileW(original.c_str(), GENERIC_READ | DELETE, 0, nullptr, OPEN_EXISTING,
                                    FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (file == INVALID_HANDLE_VALUE) return;
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(file, &info) || info.nNumberOfLinks != 1
        || info.nFileSizeHigh || info.nFileSizeLow == 0
        || info.nFileSizeLow >= MAXLONG
        || (info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))) {
        CloseHandle(file);
        return;
    }
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(file), _O_RDONLY | _O_BINARY);
    if (fd < 0) {
        CloseHandle(file);
        return;
    }
    CabinetSource source{directory, fd, info.ftLastWriteTime};
    if (Compress(source, name, archive.c_str(), info.nFileSizeLow)) {
        FILE_DISPOSITION_INFO layout{TRUE};
        SetFileInformationByHandle(file, FileDispositionInfo, &layout, sizeof(layout));
    }
    _close(fd);
}

DWORD WINAPI ArchiveWorker(void* parameter) noexcept {
    auto* task = static_cast<ArchiveTask*>(parameter);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    ArchiveClosedLogs(task->directory.c_str());
    if (task->log != INVALID_HANDLE_VALUE) {
        LogStorage usage;
        if (MeasureLogStorage(task->directory.c_str(), usage)) WriteStorageReport(task->log, usage);
        else WriteLogLine(task->log, "diagnostic_storage=unavailable", true);
    }
    delete task;
    return 0;
}

template<class Visitor>
bool VisitDiagnosticFiles(const wchar_t* directory, Visitor visit) noexcept {
    if (!directory || !*directory) return false;
    const DWORD attributes = GetFileAttributesW(directory);
    if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)
        || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        return false;
    }
    const auto pattern = LogPathInDirectory(directory, L"shared-engine-*");
    if (pattern.empty()) return false;
    WIN32_FIND_DATAW entry{};
    const HANDLE search = FindFirstFileW(pattern.c_str(), &entry);
    if (search == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_FILE_NOT_FOUND;
    do {
        if (entry.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        const auto type = ClassifyDiagnosticFile(entry.cFileName);
        if (type != DiagnosticFile::Unrelated && !visit(type, entry)) {
            FindClose(search);
            return false;
        }
    } while (FindNextFileW(search, &entry));
    const bool complete = GetLastError() == ERROR_NO_MORE_FILES;
    FindClose(search);
    return complete;
}

} // namespace

void ArchiveClosedLogs(const wchar_t* directory) noexcept {
    VisitDiagnosticFiles(directory, [directory](DiagnosticFile type, const WIN32_FIND_DATAW& entry) {
        if (type == DiagnosticFile::Raw) ArchiveOne(directory, entry.cFileName);
        return true;
    });
}

bool MeasureLogStorage(const wchar_t* directory, LogStorage& result) noexcept {
    // Enumerate again after compression to count the files that actually remain.
    LogStorage usage;
    const bool complete = VisitDiagnosticFiles(directory, [&usage](DiagnosticFile type, const WIN32_FIND_DATAW& entry) {
        const auto bytes = (static_cast<std::uint64_t>(entry.nFileSizeHigh) << 32) | entry.nFileSizeLow;
        return usage.Count(type, bytes);
    });
    if (complete) result = usage;
    return complete;
}

void WriteStorageReport(HANDLE log, const LogStorage& usage) noexcept {
    char message[256]{};
    std::snprintf(message, sizeof(message),
                  "diagnostic_storage=%s files=%llu total_bytes=%llu archive_bytes=%llu raw_bytes=%llu warning_bytes=%llu",
                  usage.Warning() ? "warning" : "ok", usage.files, usage.TotalBytes(),
                  usage.archiveBytes, usage.rawBytes, LogStorage::WarningBytes);
    WriteLogLine(log, message, true);
}

void ScheduleLogArchives(HMODULE module, const wchar_t* directory, HANDLE log) noexcept {
    if (!directory || !*directory) return;
    ArchiveTask* task = nullptr;
    try {
        task = new (std::nothrow) ArchiveTask{directory};
    } catch (...) {
        return;
    }
    if (!task) return;
    // The calling thread may close its log before compression finishes.
    HANDLE duplicate = INVALID_HANDLE_VALUE;
    if (log && log != INVALID_HANDLE_VALUE
        && DuplicateHandle(GetCurrentProcess(), log, GetCurrentProcess(), &duplicate, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
        task->log = duplicate;
    }
    HMODULE pinned = nullptr;
    if (!module || GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                      reinterpret_cast<LPCWSTR>(&archiveModuleAnchor), &pinned)) {
        if (const HANDLE thread = CreateThread(nullptr, 0, ArchiveWorker, task, 0, nullptr)) {
            CloseHandle(thread);
            return;
        }
    }
    delete task;
}

} // namespace shared_engine::standalone
