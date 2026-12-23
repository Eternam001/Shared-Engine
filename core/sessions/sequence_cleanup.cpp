#include "sequence_cleanup.h"
#include "managed_fields.h"
#include "world/map_state.h"
#include <client_symbols_generated.h>
#include <array>
#include <string>
#include <unordered_map>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE
namespace {

using namespace managed_fields;
enum class Stalled { None, Destroyed, Recycled };

struct Sweep {
    // IDs are scalar, monotonically assigned by the sequencer. Never root a
    // managed object from the observation cache.
    std::unordered_map<std::uint64_t, Stalled> previous, current;
    std::uint64_t due{};
    int remaining{}, queued{};
    bool failed{};
};
std::array<Sweep, MAX_SESSIONS> sweeps;

bool Empty(void* obj, const char* field) {
    void* value = nullptr;
    return ReadRef(obj, field, value) && !value;
}

bool Flag(void* obj, const char* name, bool expected) {
    void* field = Field(obj, name);
    if (!Named(FieldType(field), "Boolean")) return false;
    std::uint8_t value = 2;
    api.fieldGetValue(obj, field, &value);
    return value == static_cast<unsigned>(expected);
}

bool DetachedStep(void* step, bool finished) {
    return Empty(step, symbols::Sequence_StepCompletedEventField)
        && Flag(step, symbols::Sequence_StepRunningField, false)
        && Flag(step, symbols::Sequence_StepFinishedField, finished)
        && Flag(step, symbols::Sequence_StepWaitingField, !finished);
}

// Only the two confirmed animation service layouts are eligible. A missing
// field, a subscriber or a different step layout must preserve the sequence.
Stalled Inspect(void* seq, std::uint64_t& id) {
    if (!Is(seq, symbols::Sequence_Class) || !Flag(seq, symbols::Sequence_RunningField, false)
        || !Flag(seq, symbols::Sequence_FinishedField, false)
        || !Empty(seq, symbols::Sequence_EndEventField)
        || !Empty(seq, symbols::Sequence_StepStartEventField))
        return Stalled::None;
    void* finish = Ref(seq, symbols::Sequence_StepFinishEventField);
    if (!Is(finish, symbols::Sequence_StepEventClass) || Ref(finish, "m_target") != seq || !Empty(finish, "delegates"))
        return Stalled::None;
    void* key = Field(seq, symbols::Sequence_IdField);
    if (!Named(FieldType(key), "UInt64")) return Stalled::None;
    api.fieldGetValue(seq, key, &id);
    void* steps = Ref(seq, symbols::Sequence_StepsField);
    int count, index, pending;
    if (!id || !ReadInt(steps, "_size", count) || (count != 1 && count != 3)
        || !ReadInt(seq, symbols::Sequence_IndexField, index)
        || !ReadInt(seq, symbols::Sequence_PendingField, pending))
        return Stalled::None;
    static const std::string stepArray = std::string(symbols::Sequence_StepInterface) + "[]";
    auto** items = List(steps, stepArray.c_str(), count);
    if (!items || !Is(items[0], symbols::Sequence_AnimationStepClass) || !DetachedStep(items[0], true))
        return Stalled::None;
    void* actor = Ref(items[0], symbols::Sequence_AnimationActorField);
    if (count == 1) {
        // This step can no longer start. Unity has already destroyed the
        // animator and the actor has dropped its animation context.
        if (index != -1 || pending || !Flag(seq, symbols::Sequence_StartBlockedField, true)
            || !Empty(seq, symbols::Sequence_CurrentStepField) || !Empty(items[0], symbols::Sequence_AnimationContextField)
            || !Is(actor, symbols::Sequence_EntityClass) || !Empty(actor, symbols::Sequence_ActorContextField))
            return Stalled::None;
        void* animator = Ref(actor, symbols::Sequence_ActorAnimatorField);
        return Is(animator, symbols::Sequence_AnimatorClass) && !viewApi.isAlive(animator, nullptr)
            ? Stalled::Destroyed : Stalled::None;
    }

    // The first step has finished but its callback is gone. The outstanding
    // counter blocks the next step forever. Never run either old cleanup step
    // against the recycled actor or discard a still-current animation.
    if (index != 0 || pending != 1 || !Flag(seq, symbols::Sequence_StartBlockedField, false)
        || !Is(actor, symbols::Sequence_ActorClass) || !Is(items[1], symbols::Sequence_NextStepClass)
        || !Is(items[2], symbols::Sequence_CallbackStepClass)
        || Ref(seq, symbols::Sequence_CurrentStepField) != items[1]
        || Ref(items[1], symbols::Sequence_NextActorField) != actor
        || !DetachedStep(items[1], false) || !DetachedStep(items[2], false)) return Stalled::None;
    void* first = Ref(items[0], symbols::Sequence_AnimationContextField);
    void* second = Ref(items[1], symbols::Sequence_NextContextField);
    void* current = nullptr;
    if (!Is(first, symbols::Sequence_ContextClass) || !Is(second, symbols::Sequence_ContextClass) || first == second
        || !ReadRef(actor, symbols::Sequence_ActorContextField, current) || current == first || current == second
        || (current && !Is(current, symbols::Sequence_ContextClass))) return Stalled::None;
    void* callback = Ref(items[2], symbols::Sequence_CallbackField);
    if (!Is(callback, "Action") || !Empty(callback, "delegates")) return Stalled::None;
    void* closure = Ref(callback, "m_target");
    return Is(closure, symbols::Sequence_ClosureClass)
        && Ref(closure, symbols::Sequence_ClosureSequenceField) == seq
        && Ref(closure, symbols::Sequence_ClosureActorField) == actor
        ? Stalled::Recycled : Stalled::None;
}

void Step(Sweep& state, void* service, std::uint64_t now) {
    void* queue = Ref(service, symbols::Sequence_QueueField);
    void* snapshot = Ref(service, symbols::Sequence_SnapshotField);
    int count, copied;
    if (!Is(service, symbols::Sequence_ServiceClass) || !queue || !snapshot || queue == snapshot
        || !ReadInt(queue, "_size", count) || !ReadInt(snapshot, "_size", copied)
        || count < 0 || copied < 0) {
        state.failed = true;
        ++sequenceTotals.errors;
        return;
    }
    static const std::string sequenceArray = std::string(symbols::Sequence_Class) + "[]";
    auto** entries = List(queue, sequenceArray.c_str(), count);
    auto** prior = List(snapshot, sequenceArray.c_str(), copied);
    if (!entries || !prior || (count && entries == prior)) {
        state.due = now + 60'000;
        ++sequenceTotals.errors;
        return;
    }
    sequenceTotals.queued -= state.queued;
    sequenceTotals.queued += count;
    state.queued = count;
    if (!state.remaining || state.remaining > count) state.remaining = count;
    int budget = 8, removals = 2;
    while (state.remaining && budget-- && removals) {
        const int i = --state.remaining;
        void* seq = entries[i];
        if (!seq || i >= copied || prior[i] != seq) continue;
        std::uint64_t id = 0;
        const auto kind = Inspect(seq, id);
        if (kind == Stalled::None) continue;
        auto found = state.previous.find(id);
        if (found == state.previous.end() || found->second != kind) {
            if (state.current.size() < 16384) state.current.emplace(id, kind);
            continue;
        }

        // Run copies the queue to scratch, clears the queue, then requeues
        // unfinished entries. Between frames only the queue is authoritative.
        // Leave scratch to the next Run and preserve List's write barriers.
        const auto remove = viewApi.method(api.objectGetClass(queue), "RemoveAt", 1);
        int index = i, size = 0;
        void* args[] = {&index};
        void* error = nullptr;
        if (remove) pointerApi.invoke(remove, queue, args, &error);
        if (!remove || error || !ReadInt(queue, "_size", size) || size != count - 1) {
            state.failed = true;
            ++sequenceTotals.errors;
            return;
        }
        state.previous.erase(found);
        --count;
        --state.queued;
        --sequenceTotals.queued;
        --removals;
        if (kind == Stalled::Destroyed) ++sequenceTotals.destroyed;
        else ++sequenceTotals.recycled;
    }
    if (!state.remaining) {
        state.previous.swap(state.current);
        state.current.clear();
        state.due = now + 60'000;
        ++sequenceTotals.passes;
    }
}

} // namespace

void ResetSequenceSweep(int slot) {
    if (!IsSecondarySession(slot)) return;
    sequenceTotals.queued -= sweeps[slot].queued;
    sweeps[slot] = {};
}

void SweepAbandonedSequences(std::uint64_t now) {
    if (!symbols::Sequence_ServiceClass[0]) return;
    if (GetCurrentThreadId() != mainThread || !worldApiReady || !viewApiReady || !pointerApiReady
        || !optionsStateApiReady || !genericStaticsApiReady || !genericStaticsApi.isValueType
        || !viewApi.method || !viewApi.isAlive) return;
    static int next = 1;
    for (int i = 1; i < MAX_SESSIONS; ++i) {
        int slot = next;
        next = slot == MAX_SESSIONS - 1 ? 1 : slot + 1;
        auto& state = sweeps[slot];
        if (!secondaryGphServices[slot] || state.failed || now < state.due) continue;
        __try {
            void* service = viewApi.target(secondaryGphServices[slot]);
            if (service) Step(state, service, now);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            state.failed = true;
            ++sequenceTotals.errors;
            Log("animation=sequence_sweep_disabled");
        }
        break;
    }
}
#endif

} // namespace shared_engine
