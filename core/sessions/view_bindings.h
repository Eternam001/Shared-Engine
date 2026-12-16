#pragma once

#include <cstddef>
#include <cstdint>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

struct ViewBindings {
    bool initialized;
    void* champDqusEvh;        // Dictionary<long, CancellationTokenSource>
    void* champDqutEvh;        // Aggressive monsters
    void* champDquuEvh;        // Orientation cancellation source
    void* champDqusEntries;
    void* champDqusCount;
    std::int32_t tailleEntreeDqus;
    std::size_t offsetHashDqus;
    std::size_t offsetValueDqus;
    const void* methodeDqusClear;
    const void* methodeDqutClear;
    void (*cancelCts)(void*, const void*);
    void* champDraiEwm;        // Dictionary<long, EntityIconContainer>
    void* champDraiEntries;
    void* champDraiCount;
    std::int32_t tailleEntreeDrai;
    std::size_t offsetHashDrai;
    std::size_t offsetKeyDrai;
    void (*removeIconEntityEwm)(void*, std::int64_t, const void*);
    void* classeBus;
    void* classeExt;
    void* champBusExt;
    void* champBusFxw;
    void* champBusFyu;
    void* champBusSpellList;
    void* champBusZoneDeplacement;
    void* champBusAuthPz;
    void* (*manipulateurTarget)(void*, const void*);
};

inline ViewBindings viewBindings{};

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
