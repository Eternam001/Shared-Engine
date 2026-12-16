#include "background_host.h"
#include "standalone/launcher/neutral_zaap_stub.h"

#include <shellapi.h>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

namespace shared_engine {
void Log(const char* message);
}

namespace shared_engine::background_host {
namespace {

std::atomic<Bootstrap*> active{nullptr};

struct FreeArguments {
    void operator()(wchar_t** items) const { LocalFree(items); }
};

std::wstring ReadEnvironment(const wchar_t* name) {
    wchar_t value[256]{};
    const DWORD length = GetEnvironmentVariableW(name, value, static_cast<DWORD>(std::size(value)));
    return length && length < std::size(value) ? std::wstring(value, length) : std::wstring{};
}

void AppendArgument(std::wstring& command, std::wstring_view value) {
    if (!command.empty()) command += L' ';
    command += L'"';
    size_t slashes = 0;
    for (wchar_t c : value) {
        if (c == L'\\') {
            ++slashes;
        } else {
            command.append(c == L'"' ? 2 * slashes + 1 : slashes, L'\\');
            command += c;
            slashes = 0;
        }
    }
    command.append(2 * slashes, L'\\');
    command += L'"';
}

std::uint16_t ParsePort(std::wstring_view value) {
    if (value.empty() || value.size() > 5) return 0;
    unsigned port = 0;
    for (wchar_t c : value) {
        if (c < L'0' || c > L'9') return 0;
        port = port * 10 + static_cast<unsigned>(c - L'0');
    }
    if (port > 65535) return 0;
    return static_cast<std::uint16_t>(port);
}

// Both inputs have already been checked against ASCII character sets.
std::string NarrowAscii(std::wstring_view value) {
    std::string result;
    result.reserve(value.size());
    for (wchar_t c : value) result.push_back(static_cast<char>(c));
    return result;
}

struct DisplayOptions {
    std::wstring language = L"fr";
    std::wstring directX;
    std::wstring logFile;
    std::uint16_t connectionPort = 5555;
    bool hd = false;
    bool ultraHd = false;
};

DisplayOptions ReadDisplayOptions() {
    DisplayOptions result;
    int count = 0;
    const std::unique_ptr<wchar_t*, FreeArguments> args(CommandLineToArgvW(GetCommandLineW(), &count));
    if (!args) return result;
    for (int i = 1; i < count; ++i) {
        const std::wstring_view flag = args.get()[i];
        if (flag == L"--hdReady") result.hd = true;
        if (flag == L"--4kReady") result.ultraHd = true;
        if (flag == L"-force-d3d11" || flag == L"-force-d3d12") result.directX = flag;
        if (i + 1 == count) continue;
        if (flag == L"--langCode") {
            const std::wstring_view language = args.get()[++i];
            constexpr std::wstring_view allowed = L"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-";
            if (!language.empty() && language.size() <= 16 && language.find_first_not_of(allowed) == language.npos) {
                result.language = language;
            }
        } else if (flag == L"--connectionPort") {
            if (const auto port = ParsePort(args.get()[++i])) result.connectionPort = port;
        } else if (flag == L"-logFile") {
            result.logFile = args.get()[++i];
        }
    }
    return result;
}

std::string ConvertToUtf8(std::wstring_view value) {
    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(),
                                        static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0) return {};
    std::string result(static_cast<std::size_t>(size), '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()),
                             result.data(), size, nullptr, nullptr)) return {};
    return result;
}

bool IncludesExecutable(const wchar_t* commandLine, const wchar_t* executable) {
    if (!commandLine || !*commandLine) return false;
    int count = 0;
    const std::unique_ptr<wchar_t*, FreeArguments> args(CommandLineToArgvW(commandLine, &count));
    if (!args || count == 0) return false;
    const auto* name = std::wcsrchr(executable, L'\\');
    return _wcsicmp(args.get()[0], executable) == 0 || (name && _wcsicmp(args.get()[0], name + 1) == 0);
}

} // namespace

LaunchTarget ConnectOrClaim(const wchar_t* executable, std::string_view request, const wchar_t* pipeName,
                            const wchar_t* claimName, HMODULE module, DWORD timeoutMs) noexcept {
    if (!pipeName || !claimName) return {};
    try {
        LaunchTarget target{};
        std::size_t currentHost = 0;
        ULONGLONG deadline = GetTickCount64() + timeoutMs;

        const auto selection = SelectHostSlot(
            MaxSharedHosts,
            [&](std::size_t hostIndex) -> HostProbeOutcome {
                if (hostIndex != currentHost) {
                    currentHost = hostIndex;
                    deadline = GetTickCount64() + timeoutMs;
                }
                const std::wstring indexedPipe = IndexedChannelName(pipeName, hostIndex);
                if (auto pipe = hot_attach::OpenPipe(indexedPipe.c_str(), 0)) {
                    auto attached = hot_attach::TryAttach(std::move(pipe), executable, request, module);
                    if (attached.serverProcess) {
                        target.attached = std::move(attached);
                        target.hostIndex = hostIndex;
                        return HostProbeOutcome::Attached;
                    }
                    if (attached.full) {
                        return HostProbeOutcome::Full;
                    }
                    target.attached = std::move(attached);
                    target.hostIndex = hostIndex;
                    return HostProbeOutcome::Abort;
                }
                const DWORD error = GetLastError();
                if (error == ERROR_FILE_NOT_FOUND) {
                    // Owning this object elects the process that will initialize Unity for this host slot.
                    const std::wstring indexedClaim = IndexedChannelName(claimName, hostIndex);
                    SetLastError(ERROR_SUCCESS);
                    HANDLE mutex = CreateMutexExW(nullptr, indexedClaim.c_str(), 0, SYNCHRONIZE);
                    const DWORD claimError = GetLastError();
                    if (!mutex) return HostProbeOutcome::Abort;
                    hot_attach::Handle claim(mutex);
                    if (claimError != ERROR_ALREADY_EXISTS) {
                        target.claim = std::move(claim);
                        target.hostIndex = hostIndex;
                        return HostProbeOutcome::Claimed;
                    }
                    return HostProbeOutcome::Wait;
                }
                return error == ERROR_PIPE_BUSY ? HostProbeOutcome::Wait : HostProbeOutcome::Abort;
            },
            [&](std::size_t) -> bool {
                if (GetTickCount64() >= deadline) return false;
                Sleep(50);
                return true;
            });

        if (selection.outcome == HostProbeOutcome::Attached || selection.outcome == HostProbeOutcome::Claimed
            || target.attached.unconfirmed) {
            return target;
        }
        return {};
    } catch (...) {
        return {};
    }
}

bool Bootstrap::Prepare(const wchar_t* executable, const wchar_t* originalCommandLine, std::string_view firstAccount) {
    const std::wstring game = ReadEnvironment(L"ZAAP_GAME");
    const std::wstring release = ReadEnvironment(L"ZAAP_RELEASE");
    if (game.empty() || release.empty() || firstAccount.empty() || firstAccount.size() > firstAccount_.size()) return false;
    const std::wstring_view path = executable;
    const auto separator = path.find_last_of(L"\\/");
    if (separator == path.npos) return false;
    baseDirectory_ = ConvertToUtf8(path.substr(0, separator + 1));
    if (baseDirectory_.empty()) return false;
    readyEvent_.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
    if (!readyEvent_) return false;

    char localHash[33]{};
    if (!neutral_zaap::GenerateRandomHexHash(localHash)) return false;
    const auto display = ReadDisplayOptions();
    const neutral_zaap::DisplaySettings settings{
        NarrowAscii(display.language), display.connectionPort, display.hd, display.ultraHd,
    };
    port_ = neutral_zaap::Start(localHash, settings);
    const std::wstring hash(std::begin(localHash), std::end(localHash) - 1);
    SecureZeroMemory(localHash, sizeof(localHash));
    if (!port_) return false;
    const std::wstring port = std::to_wstring(port_);
    arguments_ = {executable, L"--port", port, L"--gameName", game, L"--gameRelease", release,
                  L"--instanceId", L"1", L"--hash", hash, L"--canLogin", L"false",
                  L"--langCode", display.language, L"--autoConnectType", L"1",
                  L"--connectionPort", std::to_wstring(display.connectionPort),
                  L"-skip-minidump-collection"};
    if (display.hd) arguments_.emplace_back(L"--hdReady");
    if (display.ultraHd) arguments_.emplace_back(L"--4kReady");
    if (!display.directX.empty()) arguments_.push_back(display.directX);
    if (!display.logFile.empty()) {
        arguments_.emplace_back(L"-logFile");
        arguments_.push_back(display.logFile);
    }
    const std::size_t first = IncludesExecutable(originalCommandLine, executable) ? 0 : 1;
    for (std::size_t i = first; i < arguments_.size(); ++i) AppendArgument(commandLine_, arguments_[i]);
    std::memcpy(firstAccount_.data(), firstAccount.data(), firstAccount.size());
    firstAccountSize_ = firstAccount.size();
    if (!SetTechnicalEnvironment({port.c_str(), L"1", hash.c_str(), L"false", nullptr, L"0"})) return false;
    watchdog_.reset(CreateThread(nullptr, 0, WatchStartup, this, 0, nullptr));
    return static_cast<bool>(watchdog_);
}

bool Bootstrap::SetTechnicalEnvironment(const std::array<const wchar_t*, EnvironmentNames.size()>& values) noexcept {
    for (std::size_t i = 0; i < environment_.size(); ++i) {
        auto& varName = environment_[i];
        SetLastError(ERROR_SUCCESS);
        const DWORD length = GetEnvironmentVariableW(EnvironmentNames[i], varName.previous.data(),
                                                      static_cast<DWORD>(varName.previous.size()));
        const DWORD error = length ? ERROR_SUCCESS : GetLastError();
        if (length >= varName.previous.size() || (error != ERROR_SUCCESS && error != ERROR_ENVVAR_NOT_FOUND)) return false;
        varName.present = error == ERROR_SUCCESS;
        if (!values[i] && !varName.present) continue;
        if (!SetEnvironmentVariableW(EnvironmentNames[i], values[i])) return false;
        varName.changed = true;
    }
    return true;
}

void Bootstrap::ClearSavedEnvironment(bool restore) noexcept {
    for (std::size_t i = 0; i < environment_.size(); ++i) {
        const auto& varName = environment_[i];
        if (restore && varName.changed) {
            SetEnvironmentVariableW(EnvironmentNames[i], varName.present ? varName.previous.data() : nullptr);
        }
    }
    SecureZeroMemory(environment_.data(), sizeof(environment_));
}

void Bootstrap::Activate() noexcept {
    activated_ = true;
    ClearSavedEnvironment(false);
    active.store(this, std::memory_order_release);
}

bool Bootstrap::ApplyManagedArguments(HMODULE game) const noexcept {
    // Supply the renderer's settings through the IL2CPP argument API. The launcher
    // still owns the original Windows process and its own launch information.
    using Setter = void (*)(int, const wchar_t* const*, const char*);
    const FARPROC address = GetProcAddress(game, "il2cpp_set_commandline_arguments_utf16");
    if (!address) return false;
    Setter setter = nullptr;
    static_assert(sizeof(setter) == sizeof(address));
    std::memcpy(&setter, &address, sizeof(setter));
    std::array<const wchar_t*, 32> argv{};
    if (arguments_.size() > argv.size()) return false;
    for (std::size_t i = 0; i < arguments_.size(); ++i) argv[i] = arguments_[i].c_str();
    setter(static_cast<int>(arguments_.size()), argv.data(), baseDirectory_.c_str());
    return true;
}

bool Bootstrap::MarkReady() noexcept {
    auto expected = State::Starting;
    if (!state_.compare_exchange_strong(expected, State::Ready, std::memory_order_acq_rel)) return expected == State::Ready;
    SetEvent(readyEvent_.get());
    return true;
}

DWORD WINAPI Bootstrap::WatchStartup(void* self) noexcept {
    auto& host = *static_cast<Bootstrap*>(self);
    if (WaitForSingleObject(host.readyEvent_.get(), StartupTimeoutMs) == WAIT_TIMEOUT) {
        auto expected = State::Starting;
        if (host.state_.compare_exchange_strong(expected, State::Expired, std::memory_order_acq_rel)) {
            Log("host=startup_timeout");
            TerminateProcess(GetCurrentProcess(), ERROR_TIMEOUT);
        }
    }
    return 0;
}

void Bootstrap::ClearFirstAccount() noexcept {
    SecureZeroMemory(firstAccount_.data(), firstAccount_.size());
    firstAccountSize_ = 0;
}

Bootstrap::~Bootstrap() {
    if (watchdog_) {
        auto expected = State::Starting;
        state_.compare_exchange_strong(expected, State::Expired, std::memory_order_acq_rel);
        SetEvent(readyEvent_.get());
        WaitForSingleObject(watchdog_.get(), INFINITE);
    }
    if (activated_) active.store(nullptr, std::memory_order_release);
    if (port_) neutral_zaap::Stop();
    ClearSavedEnvironment(!activated_);
    ClearFirstAccount();
}

Bootstrap* Current() noexcept { return active.load(std::memory_order_acquire); }

} // namespace shared_engine::background_host
