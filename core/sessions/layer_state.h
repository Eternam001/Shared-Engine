#pragma once

#include "session_slots.h"
#include <array>
#include <cstddef>
#include <cstdint>

namespace shared_engine {

constexpr std::size_t LAYER_COUNT = 10;
// TagManager 3.7.14.18 leaves layers 16 through 30 free. The eighth view uses layer 23.
constexpr int SessionLayer(int s) { return IsSecondarySession(s) ? (31 - s) : 0; }
constexpr int SessionLayerMask(int s) { return IsSecondarySession(s) ? (1 << SessionLayer(s)) : 0; }
constexpr int FIRST_SECONDARY_LAYER = SessionLayer(MAX_SECONDARY_SESSIONS);
constexpr int ALL_SECONDARY_LAYERS_MASK = 0x7fffffff & ~((1 << FIRST_SECONDARY_LAYER) - 1);
constexpr bool IsSecondaryLayer(int layer) { return layer >= FIRST_SECONDARY_LAYER && layer <= 30; }
constexpr int SessionFromLayer(int layer) noexcept { return IsSecondaryLayer(layer) ? (31 - layer) : 0; }
constexpr std::uint64_t SceneCullingMask(int s) { return IsSecondarySession(s) ? (1ULL << (s - 1)) : 0ULL; }

struct UiLayout {
    std::array<void*, LAYER_COUNT> visualLayers;
    void* listPtr;
    std::array<void*, LAYER_COUNT> originalLayers;
};
static_assert(offsetof(UiLayout, listPtr) == 80 && offsetof(UiLayout, originalLayers) == 88);

#ifdef DOFUS_SHARED_ENGINE
bool PrepareSecondaryLayers(int s);
void ReleaseSecondaryLayers(int s);
void SwitchVisualLayers(int destTarget);
int ActiveLayerSlot() noexcept;
#endif

} // namespace shared_engine
