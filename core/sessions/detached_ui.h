#pragma once

#include "ui_state.h"
#include <unordered_map>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

// Keep metadata and numeric control IDs only. Native pointers into the managed
// heap would themselves become roots for a conservative collector.
struct DetachedUiTable {
    VisualElementDictInfo info;
    std::size_t valueOffset;
    bool cursor;
};

enum class DetachedUiKind { None, Loot, Challenge, Objective, Marker, BankTile };

struct DetachedUiSweep {
    std::vector<DetachedUiTable> tables;
    void* bannerBase = nullptr;
    std::unordered_map<std::uint32_t, DetachedUiKind> previous, current;
    std::size_t table = 0;
    std::uint32_t slot = 0;
    std::uint64_t nextPass = 0;
    bool failed = false;
};

inline DetachedUiSweep detachedUi{};
struct DetachedUiTotals {
    std::uint64_t loot{}, challenges{}, objectives{}, markers{}, passes{}, overflow{}, errors{};
    std::uint64_t bankTiles{}, textReleases{}, textErrors{};
};
inline DetachedUiTotals detachedUiTotals{};

bool RemoveVisualKey(const VisualElementDictInfo& info, void* dict, void* key);
bool ReleaseFloatingItem(void* renderer, void* sprite);
void SweepFloatingItems(std::uint64_t now, void* acquiringService = nullptr);
void SweepDetachedUi(std::uint64_t now);
#endif

} // namespace shared_engine
