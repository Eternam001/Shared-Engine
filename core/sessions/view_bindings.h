#pragma once

#include <cstddef>
#include <cstdint>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

struct ViewBindings {
    bool initialized;
    void* evhDqusField;        // Dictionary<long, CancellationTokenSource>
    void* evhDqutField;        // Aggressive monsters
    void* evhDquuField;        // Orientation cancellation source
    void* dqusEntriesField;
    void* dqusCountField;
    std::int32_t dqusEntryStride;
    std::size_t dqusHashOffset;
    std::size_t dqusValueOffset;
    const void* dqusClearMethod;
    const void* dqutClearMethod;
    void (*cancelCts)(void*, const void*);
    void* ewmDraiField;        // Dictionary<long, EntityIconContainer>
    void* draiEntriesField;
    void* draiCountField;
    std::int32_t draiEntryStride;
    std::size_t draiHashOffset;
    std::size_t draiKeyOffset;
    void (*removeIconEntityEwm)(void*, std::int64_t, const void*);
    void* busClass;
    void* extClass;
    void* extBusField;
    void* fxwBusField;
    void* fyuBusField;
    void* spellListBusField;
    void* entityStateBusField;
    void* moveZoneBusField;
    void* authPzBusField;
    void* (*manipulatorTarget)(void*, const void*);
};

inline ViewBindings viewBindings{};

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
