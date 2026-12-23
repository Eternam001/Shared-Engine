#pragma once

#include <cstdint>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE
struct SequenceTotals {
    std::uint64_t queued{}, destroyed{}, recycled{}, errors{}, passes{};
};
inline SequenceTotals sequenceTotals{};

void ResetSequenceSweep(int slot);
void SweepAbandonedSequences(std::uint64_t now);
#endif

} // namespace shared_engine
