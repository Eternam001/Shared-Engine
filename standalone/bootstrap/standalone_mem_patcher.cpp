// The standalone build leaves GameAssembly.dll unchanged on disk.
// A mismatched site cancels installation before any site is modified.
#include "runtime/runtime_state.h"
#include "session_abi.h"
#include <standalone_patch_generated.h>
#include <array>
#include <bcrypt.h>
#include <climits>
#include <cstdio>
#include <cwchar>
#include <string>

extern "C" {
void SharedEngineStart(HMODULE game, shared_engine::SecondaryOptions* options);
void SharedEngineTick(void* compositor);
std::uintptr_t SharedEngineScopedCall(
    void* argument, std::uintptr_t next, void* owner, unsigned call,
    const void* original, const void* methodInfo, void* progress);
}

namespace shared_engine {

namespace {

std::uint8_t* g_trampolineMem = nullptr;
std::array<RUNTIME_FUNCTION, standalone_patch::UNWIND_COUNT> g_unwindTable{};
bool g_unwindRegistered = false;

using SiteProtections = std::array<DWORD, standalone_patch::SITE_COUNT>;

bool FileDigestMatches(BCRYPT_ALG_HANDLE sha256, const std::wstring& file, const std::uint8_t (&expected)[32]) {
    const HANDLE input = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                     OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (input == INVALID_HANDLE_VALUE) return false;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = BCryptCreateHash(sha256, &hash, nullptr, 0, nullptr, 0, 0) >= 0;
    std::uint8_t buffer[65536];
    while (ok) {
        DWORD count = 0;
        ok = ReadFile(input, buffer, sizeof(buffer), &count, nullptr) != FALSE;
        if (!ok || !count) break;
        ok = BCryptHashData(hash, buffer, count, 0) >= 0;
    }
    std::uint8_t digest[32];
    ok = ok && BCryptFinishHash(hash, digest, sizeof(digest), 0) >= 0
        && std::memcmp(digest, expected, sizeof(digest)) == 0;
    if (hash) BCryptDestroyHash(hash);
    CloseHandle(input);
    return ok;
}

[[noreturn]] void AbortUnrestorablePatch() {
    Log("patch=restore_failed");
    RaiseFailFastException(nullptr, nullptr, 0);
    std::abort();
}

void ReleasePatchResources(std::uint8_t* mem) {
    g_trampolineMem = mem;
    if (g_unwindRegistered) {
        if (!RtlDeleteFunctionTable(g_unwindTable.data())) {
            Log("patch=unwind_unregister_failed");
            return;
        }
        g_unwindRegistered = false;
    }
    if (mem && !VirtualFree(mem, 0, MEM_RELEASE)) {
        Log("patch=memory_free_failed");
        return;
    }
    g_trampolineMem = nullptr;
}

bool WriteSiteBytes(std::uint8_t* dst, const std::uint8_t* byteData, std::size_t lenVal) {
    __try {
        std::memcpy(dst, byteData, lenVal);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool FinishSiteWrite(std::uint8_t* dst, std::size_t lenVal, DWORD protection) {
    DWORD ignored = 0;
    const bool restored = VirtualProtect(dst, lenVal, protection, &ignored) != FALSE;
    const bool emptyCache = FlushInstructionCache(GetCurrentProcess(), dst, lenVal) != FALSE;
    return restored && emptyCache;
}

void RestorePatchSites(std::uint8_t* gameBase, const SiteProtections& protections, std::size_t itemCount) {
    while (itemCount != 0) {
        const auto i = --itemCount;
        const auto& site = standalone_patch::SITES[i];
        auto* dst = gameBase + site.siteRva;
        DWORD ignored = 0;
        if (!VirtualProtect(dst, site.totalLen, PAGE_EXECUTE_READWRITE, &ignored)
            || !WriteSiteBytes(dst, site.expected, site.totalLen)
            || !FinishSiteWrite(dst, site.totalLen, protections[i])) {
            // Solo mode requires both the original bytes and the original page protections.
            AbortUnrestorablePatch();
        }
    }
}

std::uintptr_t AlignUp(std::uintptr_t value, std::uintptr_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}

std::uintptr_t AlignDown(std::uintptr_t value, std::uintptr_t alignment) {
    return value & ~(alignment - 1);
}

bool ReadModuleImageBounds(HMODULE mod, std::uint8_t*& outBase, std::size_t& outSizeOfImage) {
    outBase = nullptr;
    outSizeOfImage = 0;
    if (!mod) return false;
    auto* base = reinterpret_cast<std::uint8_t*>(mod);
    __try {
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE || dos->e_lfanew < 0 || dos->e_lfanew > 0x1000) return false;
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE || nt->OptionalHeader.Magic != IMAGE_NT_OPTIONAL_HDR64_MAGIC) return false;
        outBase = base;
        outSizeOfImage = nt->OptionalHeader.SizeOfImage;
        return outSizeOfImage >= 0x1000;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::uint8_t* AllocNearModule(std::uintptr_t moduleBase, std::size_t moduleSize, std::size_t allocSize) {
    constexpr std::uintptr_t GRAN = 0x10000;
    constexpr std::uintptr_t MAX_RANGE = 0x70000000ULL; // Leave headroom within the signed 2 GiB range.
    const std::size_t alignedAlloc = AlignUp(allocSize, GRAN);

    const std::uintptr_t highStart = AlignUp(moduleBase + moduleSize, GRAN);
    const std::uintptr_t highLimit = moduleBase + moduleSize + MAX_RANGE;
    for (std::uintptr_t cursor = highStart; cursor < highLimit; ) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<LPCVOID>(cursor), &mbi, sizeof(mbi))) break;
        const auto regionBase = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress);
        const auto regionEnd = regionBase + mbi.RegionSize;
        if (mbi.State == MEM_FREE) {
            const std::uintptr_t candidate = AlignUp(cursor, GRAN);
            if (candidate + alignedAlloc <= regionEnd) {
                void* p = VirtualAlloc(reinterpret_cast<LPVOID>(candidate), alignedAlloc,
                                       MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
                if (p) return static_cast<std::uint8_t*>(p);
            }
        }
        cursor = regionEnd > cursor ? regionEnd : cursor + GRAN;
    }

    if (moduleBase > alignedAlloc + GRAN) {
        const std::uintptr_t lowLimit = moduleBase > MAX_RANGE ? (moduleBase - MAX_RANGE) : GRAN;
        std::uintptr_t cursor = AlignDown(moduleBase - alignedAlloc, GRAN);
        while (cursor >= lowLimit) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (!VirtualQuery(reinterpret_cast<LPCVOID>(cursor), &mbi, sizeof(mbi))) break;
            const auto regionBase = reinterpret_cast<std::uintptr_t>(mbi.BaseAddress);
            const auto regionEnd = regionBase + mbi.RegionSize;
            if (mbi.State == MEM_FREE && regionEnd >= regionBase + alignedAlloc) {
                const std::uintptr_t maxCandidate = AlignDown(regionEnd - alignedAlloc, GRAN);
                const std::uintptr_t candidate = cursor < maxCandidate ? cursor : maxCandidate;
                if (candidate >= regionBase && candidate >= lowLimit && candidate + alignedAlloc <= regionEnd) {
                    void* p = VirtualAlloc(reinterpret_cast<LPVOID>(candidate), alignedAlloc,
                                           MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
                    if (p) return static_cast<std::uint8_t*>(p);
                }
            }
            if (regionBase <= lowLimit + alignedAlloc) break;
            cursor = AlignDown(regionBase - alignedAlloc, GRAN);
        }
    }
    return nullptr;
}

bool FitsRel32(std::int64_t value) {
    return value >= static_cast<std::int64_t>(INT32_MIN) && value <= static_cast<std::int64_t>(INT32_MAX);
}

bool HasUniformSiteProtection(const std::uint8_t* address, std::size_t lenVal) {
    MEMORY_BASIC_INFORMATION region{};
    if (!VirtualQuery(address, &region, sizeof(region)) || region.State != MEM_COMMIT
        || (region.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0 || lenVal > region.RegionSize) return false;
    const auto offset = reinterpret_cast<std::uintptr_t>(address) - reinterpret_cast<std::uintptr_t>(region.BaseAddress);
    // VirtualProtect reports the previous protection of the first page only.
    return offset <= region.RegionSize - lenVal;
}

} // namespace

bool CanStartStandaloneHost(std::wstring_view executable) {
    const auto separator = executable.find_last_of(L"\\/");
    if (separator == executable.npos) return false;
    const std::wstring root(executable.substr(0, separator + 1));
    const std::array files{
        root + L"GameAssembly.dll",
        root + L"UnityPlayer.dll",
        root + L"Dofus_Data\\il2cpp_data\\Metadata\\global-metadata.dat",
    };
    BCRYPT_ALG_HANDLE sha256 = nullptr;
    if (BCryptOpenAlgorithmProvider(&sha256, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return false;
    bool compatible = true;
    for (std::size_t i = 0; i < files.size() && compatible; ++i) {
        compatible = FileDigestMatches(sha256, files[i], standalone_patch::CLIENT_INPUTS_SHA256[i]);
    }
    BCryptCloseAlgorithmProvider(sha256, 0);
    return compatible;
}

bool ApplyGameAssemblyMemoryPatch(HMODULE gameAssembly, SecondaryOptions*& outOptions) {
    outOptions = nullptr;
    if (g_trampolineMem) return false;

    std::uint8_t* gameBase = nullptr;
    std::size_t imageSize = 0;
    if (!ReadModuleImageBounds(gameAssembly, gameBase, imageSize)) {
        Log("patch=invalid_pe_header");
        return false;
    }

    // Validate every site before modifying any of them.
    for (std::size_t i = 0; i < standalone_patch::SITE_COUNT; ++i) {
        const auto& site = standalone_patch::SITES[i];
        if (site.totalLen == 0 || site.totalLen > sizeof(site.expected)
            || site.opcodeLen == 0 || site.opcodeLen > 2
            || static_cast<std::size_t>(site.opcodeLen) + 4 > site.totalLen
            || static_cast<std::size_t>(site.siteRva) + site.totalLen > imageSize) {
            Log("patch=invalid_site_descriptor");
            return false;
        }
        if (!HasUniformSiteProtection(gameBase + site.siteRva, site.totalLen)) {
            Log("patch=site_protection_incompatible");
            return false;
        }
        bool match = false;
        __try {
            match = std::memcmp(gameBase + site.siteRva, site.expected, site.totalLen) == 0;
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            match = false;
        }
        if (!match) {
            char msg[128]{};
            _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                        "patch=version_incompatible site_idx=%zu rva=0x%x",
                        i, site.siteRva);
            Log(msg);
            return false;
        }
    }

    const auto gameAddr = reinterpret_cast<std::uintptr_t>(gameBase);
    std::uint8_t* mem = AllocNearModule(gameAddr, imageSize, standalone_patch::TOTAL_SIZE);
    if (!mem) {
        Log("patch=near_alloc_unavailable");
        return false;
    }

    const auto memAddr = reinterpret_cast<std::uintptr_t>(mem);
    const std::int64_t delta = static_cast<std::int64_t>(memAddr - gameAddr)
                             - static_cast<std::int64_t>(standalone_patch::EXPECTED_CODE_RVA);

    std::memcpy(mem, standalone_patch::CODE_BYTES, standalone_patch::CODE_SIZE);
    std::memcpy(mem + standalone_patch::DATA_OFFSET, standalone_patch::DATA_BYTES, standalone_patch::DATA_SIZE);

    // Relocate references from the generated block to GameAssembly.
    for (std::size_t i = 0; i < standalone_patch::FIXUP_COUNT; ++i) {
        const std::uint32_t off = standalone_patch::CODE_FIXUPS[i];
        if (static_cast<std::size_t>(off) + 4 > standalone_patch::CODE_SIZE) {
            VirtualFree(mem, 0, MEM_RELEASE);
            Log("patch=fixup_out_of_bounds");
            return false;
        }
        std::int32_t disp = 0;
        std::memcpy(&disp, mem + off, sizeof(disp));
        const std::int64_t adjusted = static_cast<std::int64_t>(disp) - delta;
        if (!FitsRel32(adjusted)) {
            VirtualFree(mem, 0, MEM_RELEASE);
            Log("patch=fixup_rel32_out_of_range");
            return false;
        }
        const auto rel32 = static_cast<std::int32_t>(adjusted);
        std::memcpy(mem + off, &rel32, sizeof(rel32));
    }

    // Check branch ranges before modifying any site.
    for (std::size_t i = 0; i < standalone_patch::SITE_COUNT; ++i) {
        const auto& site = standalone_patch::SITES[i];
        const std::int64_t targetAddr = static_cast<std::int64_t>(memAddr + site.targetCodeOffset);
        const std::int64_t nextIp = static_cast<std::int64_t>(gameAddr + site.siteRva + site.opcodeLen + 4);
        if (!FitsRel32(targetAddr - nextIp)) {
            VirtualFree(mem, 0, MEM_RELEASE);
            Log("patch=site_rel32_out_of_range");
            return false;
        }
    }

    void* callbacks[3]{
        reinterpret_cast<void*>(&SharedEngineStart),
        reinterpret_cast<void*>(&SharedEngineTick),
        reinterpret_cast<void*>(&SharedEngineScopedCall),
    };
    std::memcpy(mem + standalone_patch::IAT_OFFSET, callbacks, sizeof(callbacks));

    DWORD oldCodeProt = 0;
    if (!VirtualProtect(mem, standalone_patch::DATA_OFFSET, PAGE_EXECUTE_READ, &oldCodeProt)) {
        VirtualFree(mem, 0, MEM_RELEASE);
        Log("patch=code_rx_protect_failed");
        return false;
    }
    if constexpr (standalone_patch::RODATA_SIZE > 0) {
        DWORD oldRoProt = 0;
        if (!VirtualProtect(mem + standalone_patch::DATA_OFFSET, standalone_patch::RODATA_SIZE, PAGE_READONLY, &oldRoProt)) {
            VirtualFree(mem, 0, MEM_RELEASE);
            Log("patch=rodata_protect_failed");
            return false;
        }
    }
    if (!FlushInstructionCache(GetCurrentProcess(), mem, standalone_patch::DATA_OFFSET)) {
        ReleasePatchResources(mem);
        Log("patch=icache_flush_failed");
        return false;
    }

    for (std::size_t i = 0; i < standalone_patch::UNWIND_COUNT; ++i) {
        g_unwindTable[i].BeginAddress = standalone_patch::UNWINDS[i].beginOffset;
        g_unwindTable[i].EndAddress = standalone_patch::UNWINDS[i].endOffset;
        g_unwindTable[i].UnwindData = standalone_patch::UNWINDS[i].unwindInfoOffset;
    }
    if (!g_unwindTable.empty()) {
        g_unwindRegistered = RtlAddFunctionTable(
            g_unwindTable.data(),
            static_cast<DWORD>(g_unwindTable.size()),
            static_cast<DWORD64>(memAddr)) != FALSE;
        if (!g_unwindRegistered) {
            ReleasePatchResources(mem);
            Log("patch=unwind_register_failed");
            return false;
        }
    }

    SiteProtections protections{};
    std::size_t touchedSites = 0;
    const auto rejectPatch = [&](const char* reasonStr) {
        Log(reasonStr);
        RestorePatchSites(gameBase, protections, touchedSites);
        ReleasePatchResources(mem);
        return false;
    };
    for (std::size_t i = 0; i < standalone_patch::SITE_COUNT; ++i) {
        const auto& site = standalone_patch::SITES[i];
        std::uint8_t* dst = gameBase + site.siteRva;
        const std::int64_t targetAddr = static_cast<std::int64_t>(memAddr + site.targetCodeOffset);
        const std::int64_t nextIp = static_cast<std::int64_t>(gameAddr + site.siteRva + site.opcodeLen + 4);
        const auto rel32 = static_cast<std::int32_t>(targetAddr - nextIp);
        std::uint8_t patch[24]{};
        for (std::uint8_t k = 0; k < site.opcodeLen; ++k) patch[k] = site.opcode[k];
        std::memcpy(patch + site.opcodeLen, &rel32, sizeof(rel32));
        for (std::uint8_t k = static_cast<std::uint8_t>(site.opcodeLen + 4); k < site.totalLen; ++k) {
            patch[k] = 0x90;
        }
        if (!VirtualProtect(dst, site.totalLen, PAGE_EXECUTE_READWRITE, &protections[i])) {
            return rejectPatch("patch=virtual_protect_failed");
        }
        ++touchedSites;
        const bool copyVal = WriteSiteBytes(dst, patch, site.totalLen);
        const bool finished = FinishSiteWrite(dst, site.totalLen, protections[i]);
        if (!copyVal || !finished) return rejectPatch("patch=site_write_failed");
    }

    g_trampolineMem = mem;
    outOptions = standalone_patch::OPTIONS_OFFSET
        ? reinterpret_cast<SecondaryOptions*>(mem + standalone_patch::OPTIONS_OFFSET)
        : nullptr;
    char msg[128]{};
    _snprintf_s(msg, sizeof(msg), _TRUNCATE,
                "patch=applied sites=%zu fixups=%zu unwind=%zu",
                standalone_patch::SITE_COUNT, standalone_patch::FIXUP_COUNT, standalone_patch::UNWIND_COUNT);
    Log(msg);
    return true;
}


void ReleaseGameAssemblyMemoryPatch() {
    ReleasePatchResources(g_trampolineMem);
}

} // namespace shared_engine
