#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

namespace shared_engine {

// Keep small allocations warm. Shrink large queues only when empty to avoid copying live entries.
template<class T>
void TrimIdleQueue(std::vector<T>& queue) {
    constexpr std::size_t cacheBytes = 32 * 1024;
    if (queue.empty() && queue.capacity() > cacheBytes / sizeof(T)) std::vector<T>().swap(queue);
}

// Keep survivors in order. Never move the entire tail once per removed item.
template<class T, class Remove>
void CompactDeferred(std::vector<T>& pending, Remove remove) {
    pending.erase(std::remove_if(pending.begin(), pending.end(), remove), pending.end());
}

// One deferred reference keeps a live resource loaded. Later evictions can release their references.
template<class Entry, class Match>
bool HasDeferredGuard(const std::vector<Entry>& pending, Match match) {
    for (const auto& entry : pending) {
        if (entry.accountSlot > 0 && match(entry)) return true;
    }
    return false;
}

// Callbacks can append to pending, so drain a detached batch. A handle stays
// owned by its entry until its last reference is consumed or it becomes stale.
template<class Entry, class ReleaseOne, class Finish, class Expired>
std::size_t DrainDeferred(std::vector<Entry>& batch, std::vector<Entry>& pending,
                          ReleaseOne releaseOne, Finish finish, Expired expired) {
    std::size_t released = 0;
    for (auto it = batch.begin(); it != batch.end(); ++it) {
        while (it->accountSlot > 0) {
            if (released && expired()) {
                pending.insert(pending.end(), it, batch.end());
                batch.clear();
                TrimIdleQueue(batch);
                return released;
            }
            if (!releaseOne(*it)) break;
            --it->accountSlot;
            ++released;
        }
        finish(*it);
    }
    batch.clear();
    TrimIdleQueue(batch);
    TrimIdleQueue(pending);
    return released;
}

} // namespace shared_engine
