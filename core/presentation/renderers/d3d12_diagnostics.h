#pragma once

#include "session_slots.h"
#include <windows.h>
#include <array>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <cstdint>

namespace shared_engine::gpu_trace {

// Never wait for a producer that may have faulted. Only copy plain numeric
// telemetry here. The crash reporter must not call the driver or touch a view.
struct Entry {
    SRWLOCK lock = SRWLOCK_INIT;
    char line[384]{};
};
inline std::array<Entry, 32> history{};
inline std::array<Entry, MAX_SESSIONS> frames{};
inline Entry memory{};
inline Entry removal{};
inline std::atomic<unsigned> cursor{0};
inline std::atomic<unsigned> activeMask{0};
inline std::atomic<unsigned> viewMask{0};
inline std::atomic<unsigned> hostIndex{0};
inline std::atomic<unsigned> activeOrQueued{0};

template<class... Args>
void Store(Entry& entry, const char* format, Args... args) noexcept {
    if (!TryAcquireSRWLockExclusive(&entry.lock)) return;
    _snprintf_s(entry.line, sizeof(entry.line), _TRUNCATE, format, args...);
    ReleaseSRWLockExclusive(&entry.lock);
}

inline void Mark(std::atomic<unsigned>& mask, int slot, bool active) noexcept {
    if (!EstSessionSecondaire(slot)) return;
    const auto bit = 1u << slot;
    if (active) mask.fetch_or(bit);
    else mask.fetch_and(~bit);
}

inline void Event(int slot, const char* op, HRESULT hr = S_OK, HRESULT reason = S_OK,
                  unsigned width = 0, unsigned height = 0) noexcept {
    const unsigned seq = cursor.fetch_add(1);
    Store(history[seq % history.size()],
          "gpu_event seq=%u ms=%llu slot=%d op=%s hr=0x%08lx reason=0x%08lx size=%ux%u",
          seq, GetTickCount64(), slot, op, static_cast<unsigned long>(hr),
          static_cast<unsigned long>(reason), width, height);
}

template<class Emit>
void Snapshot(Emit emit) noexcept {
    const unsigned end = cursor.load();
    if (!end && !activeMask.load()) return;
    auto read = [&](Entry& entry) {
        char copy[sizeof(entry.line)];
        if (!TryAcquireSRWLockShared(&entry.lock)) return;
        std::memcpy(copy, entry.line, sizeof(copy));
        ReleaseSRWLockShared(&entry.lock);
        if (copy[0]) emit(copy);
    };
    char summary[192]{};
    _snprintf_s(summary, sizeof(summary), _TRUNCATE,
                "gpu_d3d12 ms=%llu host=%u active_or_queued=%u views_mask=0x%x presenters_mask=0x%x",
                GetTickCount64(), hostIndex.load(), activeOrQueued.load(), viewMask.load(), activeMask.load());
    emit(summary);
    read(memory);
    read(removal);
    for (auto& frame : frames) read(frame);
    for (unsigned i = 0; i < history.size(); ++i) read(history[(end + i) % history.size()]);
}

} // namespace shared_engine::gpu_trace
