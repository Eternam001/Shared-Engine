#include "world_state.h"
#include "map_state.h"
#include "presentation/view_state.h"
#include "sessions/session_state.h"
#include "sessions/ui_state.h"
#include <algorithm>
#include <chrono>
#include <cstdio>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

void AttachSessionEntityRoots(int s) {
    if (!IsSecondarySession(s) || !worlds[s].created || !entityFactories[s].references) return;
    void** rootsList = FactoryReferenceSlots(viewApi.target(entityFactories[s].references));
    void* poolObj = viewApi.isAlive(rootsList[6], nullptr) ? worldApi.componentGameObject(rootsList[6], nullptr) : nullptr;
    const auto scene = sessionRenders[s].scene;
    const int layer = SessionLayer(s);
    for (void* objPtr : {rootsList[3], rootsList[4], poolObj}) {
        if (!viewApi.isAlive(objPtr, nullptr)) continue;
        if (worldApi.objectScene(objPtr, nullptr) != scene) {
            AttachMapRoot(s, objPtr);
        } else {
            ApplyLayerToHierarchy(objPtr, layer);
        }
    }
}


void* EntityGameObject(void* entity) {
    void* objPtr = nullptr;
    if (entity && entityFactoryApiReady) api.fieldGetValue(entity, entityFactoryApi.entityObjectField, &objPtr);
    return objPtr;
}


void* GuardSessionEntity(void* entity, void* service) {
    if (!entity || !service || !IsSecondaryWorldActive() || GetCurrentThreadId() != mainThread) return entity;
    void* objPtr = EntityGameObject(entity);
    if (!viewApi.isAlive(objPtr, nullptr)) return entity;
    const int sessionService = OwningSecondarySession(service, entityFactoryApi.populationBusField);
    const int objectSession = SessionFromScene(worldApi.objectScene(objPtr, nullptr));
    if (sessionService == objectSession) return entity;
    if (!foreignEntityObserved) {
        foreignEntityObserved = true;
        LogVerbose("entities=cross_session_reuse_skipped");
    }
    return nullptr;
}


void AttachEntityToSession(void* entity, void* service) {
    const int s = OwningSecondarySession(service, entityFactoryApi.populationBusField);
    if (!IsSecondarySession(s) || !worlds[s].created || activeEntityFactorySession != s) return;
    const auto scene = sessionRenders[s].scene;
    const int layer = SessionLayer(s);
    void* objPtr = EntityGameObject(entity);
    if (!viewApi.isAlive(objPtr, nullptr)) return;
    // New entities start on layer 0 even in a secondary scene. Assign their layer
    // immediately to prevent a flash in the host camera before the next sweep.
    if (worldApi.objectScene(objPtr, nullptr) == scene) {
        ApplyLayerToHierarchy(objPtr, layer);
        CountPerfLayerSync(LayerSyncOrigin::SecondaryEntity);
        worlds[s].nextCheckMs = 0;
        return;
    }
    void* rootNode = nullptr;
    pointerApi.readStatic(entityFactoryApi.references[3], &rootNode);
    if (viewApi.isAlive(rootNode, nullptr)) {
        if (worldApi.objectScene(rootNode, nullptr) != scene) AttachMapRoot(s, rootNode);
        if (worldApi.objectScene(rootNode, nullptr) == scene) {
            void* parent = viewInstancesApi.objectTransform(rootNode, nullptr);
            void* transform = viewInstancesApi.objectTransform(objPtr, nullptr);
            if (parent && transform) viewCompositionApi.parent(transform, parent, true, nullptr);
        }
    }
    if (worldApi.objectScene(objPtr, nullptr) == scene) {
        ApplyLayerToHierarchy(objPtr, layer);
        CountPerfLayerSync(LayerSyncOrigin::SecondaryEntity);
        worlds[s].nextCheckMs = 0;
        return;
    }
    AttachMapRoot(s, objPtr);
}


std::uintptr_t HandleWithEntityFactory(void* entity, std::uintptr_t paramVal, SessionCall call,
                                       const void* original, const void* methodInfo) {
    const int prevVal = activeEntityFactorySession;
    const bool isolatedFlag = GetCurrentThreadId() == mainThread && IsSecondaryWorldActive() && entityFactories[0].references;
    void* objPtr = nullptr;
    int objSlot = 0;
    if (isolatedFlag && entity) {
        objPtr = EntityGameObject(entity);
        if (viewApi.isAlive(objPtr, nullptr)) {
            objSlot = SessionFromScene(worldApi.objectScene(objPtr, nullptr));
            if (objSlot == 0 || (factoryInitialized[objSlot] && entityFactories[objSlot].references)) {
                SwitchEntityFactory(objSlot);
            }
        }
    }
    std::uintptr_t result = 0;
    __try {
        if (call == SessionCall::EntityVisibility) {
            result = reinterpret_cast<bool (*)(void*, const void*)>(original)(entity, methodInfo);
        } else {
            reinterpret_cast<void (*)(void*, int, const void*)>(original)(entity, static_cast<int>(paramVal), methodInfo);
        }
        if (isolatedFlag && IsSecondarySession(objSlot) && viewApi.isAlive(objPtr, nullptr)) {
            ApplyLayerToHierarchy(objPtr, SessionLayer(objSlot));
        }
    } __finally {
        if (isolatedFlag) SwitchEntityFactory(prevVal);
    }
    return result;
}


void RecycleEntityWithFactory(void* entity, const void* original, const void* methodInfo) {
    const int prevVal = activeEntityFactorySession;
    const bool isolatedFlag = GetCurrentThreadId() == mainThread && IsSecondaryWorldActive() && entityFactories[0].references;
    int destTarget = 0;
    if (isolatedFlag) {
        void* objPtr = EntityGameObject(entity);
        if (viewApi.isAlive(objPtr, nullptr)) {
            destTarget = SessionFromScene(worldApi.objectScene(objPtr, nullptr));
            if (entityFactories[destTarget].references) {
                SwitchEntityFactory(destTarget);
            }
        }
    }
    const bool recycleSec = isolatedFlag && IsSecondarySession(activeEntityFactorySession);
    const int sessionRecycle = activeEntityFactorySession;
    __try {
        reinterpret_cast<void (*)(void*, const void*)>(original)(entity, methodInfo);
    } __finally {
        if (isolatedFlag) SwitchEntityFactory(prevVal);
    }
    if (recycleSec && prevVal == 0) AttachSessionEntityRoots(sessionRecycle);
}


bool InitializeFactoryFromPopulation(int s, void* service) {
    if (!IsSecondarySession(s)) return false;
    std::array<void*, 3> deps{};
    for (size_t i = 0; i < deps.size(); ++i) {
        api.fieldGetValue(service, entityFactoryApi.populationDependencies[i], &deps[i]);
        if (!deps[i]) return false;
    }
    entityFactoryApi.initSolvers(deps[0], deps[1], nullptr);
    entityFactoryApi.initEntities(deps[0], deps[1], deps[2], nullptr);
    factoryInitialized[s] = true;
    LogVerbose("entities=factory_bootstrapped_from_population");
    return true;
}


void* MatchingPlayerLook(void* source, std::int64_t id) {
    auto& previousFactory = entityFactoryApi;
    void* playerObj = nullptr;
    api.fieldGetValue(source, previousFactory.looksPlayerField, &playerObj);
    if (!playerObj) return nullptr;
    const void* getterId = previousFactory.virtualMethod(playerObj, previousFactory.playerIdMethod);
    if (!getterId) return nullptr;
    void* exception = nullptr;
    void* playerId = pointerApi.invoke(getterId, playerObj, nullptr, &exception);
    const auto* idValue = !exception && playerId ? static_cast<const std::int64_t*>(previousFactory.unbox(playerId)) : nullptr;
    if (!idValue || *idValue != id) return nullptr;
    const void* lookGetter = previousFactory.virtualMethod(playerObj, previousFactory.playerLookMethod);
    void* entityLook = lookGetter ? pointerApi.invoke(lookGetter, playerObj, nullptr, &exception) : nullptr;
    return exception ? nullptr : entityLook;
}


void* ResolveLookWithCache(void* source, void* entity, const void* original, const void* methodInfo) {
    void* result = reinterpret_cast<void* (*)(void*, void*, const void*)>(original)(source, entity, methodInfo);
    if (result || !entityFactoryApiReady || !IsSecondaryWorldActive() || GetCurrentThreadId() != mainThread || !entity) return result;
    const auto id = entityFactoryApi.entityId(entity, nullptr);
    void* entityLook = entityFactoryApi.cachedLook(source, id, nullptr);
    if (!entityLook) entityLook = MatchingPlayerLook(source, id);
    if (!entityLook) {
        if (entityPopulationInProgress && entityPopulationInProgress->entity == entity) {
            entityPopulationInProgress->lookSource = source;
        }
        return nullptr;
    }
    if (!localLookRecovered) {
        localLookRecovered = true;
        LogVerbose("entities=appearance_resolved_from_local_cache");
    }
    return entityFactoryApi.copyLook(entityLook, nullptr);
}


void DeferPopulation(void* population, void* entity, void* looks, int s) {
    constexpr size_t maxWait = 2048;
    if (!IsValidSession(s) || !populationResumeReady || populationResumeInProgress || !looks || !entity
        || pendingEntities.size() >= maxWait) return;
    const auto id = entityFactoryApi.entityId(entity, nullptr);
    for (auto& entryItem : pendingEntities) {
        if (entryItem.id == id && viewApi.target(entryItem.population) == population
            && viewApi.target(entryItem.entity) == entity) return;
    }
    const PendingEntity entryItem{
        viewApi.keepWeak(population, false), viewApi.keepWeak(entity, false), viewApi.keepWeak(looks, false),
        id, GetTickCount64() + 20000, s};
    if (!entryItem.population || !entryItem.entity || !entryItem.looks) {
        ReleasePendingEntity(entryItem);
        return;
    }
    pendingEntities.push_back(entryItem);
    if (!populationWaitObserved[s]) {
        populationWaitObserved[s] = true;
        LogVerbose(s >= 1 ? "entities=creation_deferred_until_appearance scope=secondary"
                          : "entities=creation_deferred_until_appearance scope=primary");
    }
}


bool PopulateMapEntity(void* receiver, void* service, void* entity, int s, const void* original, const void* methodInfo) {
    auto& previousFactory = entityFactoryApi;
    if (!IsSecondaryWorldActive() || !service || GetCurrentThreadId() != mainThread
        || original != reinterpret_cast<const void*>(previousFactory.originalPopulate)) {
        reinterpret_cast<void (*)(void*, void*, const void*)>(original)(receiver, entity, methodInfo);
        return true;
    }
    IsEntityPopulationInProgress attemptIdx{service, entity, nullptr, false};
    auto* prevObj = entityPopulationInProgress;
    entityPopulationInProgress = &attemptIdx;
    void* exception = nullptr;
    void* arguments[]{entity};
    __try {
        pointerApi.invoke(previousFactory.populateMethod, receiver, arguments, &exception);
    } __finally {
        entityPopulationInProgress = prevObj;
    }
    if (!exception) return true;
    if (attemptIdx.lookMissing && api.objectGetClass(exception) == previousFactory.nullRefExceptionClass) {
        DeferPopulation(receiver, entity, attemptIdx.lookSource, s);
        if (!resumeWithoutLookObserved[s]) {
            resumeWithoutLookObserved[s] = true;
            LogVerbose(s >= 1 ? "entities=population_continued_without_appearance scope=secondary"
                              : "entities=population_continued_without_appearance scope=primary");
        }
        return false;
    }
    if (populationResumeInProgress) {
        Log(s >= 1 ? "entities=retry_error scope=secondary" : "entities=retry_error scope=primary");
        return false;
    }
    bootstrapApi.throwException(exception);
    return false;
}


bool HandleEntityRendering(void* receiver, void* entity, SessionCall call, const void* original, const void* methodInfo) {
    const bool initializedFlag = call == SessionCall::InitializeEntityRendering;
    void* service = receiver;
    if (!initializedFlag && receiver && entityFactoryApiReady) {
        api.fieldGetValue(receiver, entityFactoryApi.populationServiceField, &service);
    }
    const int s = entityFactoryApiReady
        ? OwningSecondarySession(service, initializedFlag ? entityFactoryApi.initBusField : entityFactoryApi.populationBusField)
        : 0;
    const bool forSecondary = IsSecondarySession(s);
    const int prevVal = activeEntityFactorySession;
    if (forSecondary && (bootstraps[s].stateObj == BootstrapState::Stopped || !PrepareEntityFactory(s))) {
        Log("entities=factory_unavailable");
        if (bootstraps[s].stateObj != BootstrapState::Stopped) bootstraps[s].stateObj = BootstrapState::Stopping;
        return false;
    }
    const bool onUnityThread = GetCurrentThreadId() == mainThread;
    static thread_local int entRenderDepth = 0;
    const bool entitySlot = onUnityThread && entRenderDepth == 0;
    const std::uint64_t tEnt = entitySlot ? PerfClock() : 0;
    if (onUnityThread) ++entRenderDepth;
    bool processedFlag = false;
    const auto context = EnterVisualContext(onUnityThread && IsSecondaryWorldActive() ? s : UNKNOWN_SESSION);
    if (onUnityThread && entityFactories[s].references) SwitchEntityFactory(s);
    __try {
        if (initializedFlag) {
            reinterpret_cast<void (*)(void*, const void*)>(original)(receiver, methodInfo);
            if (forSecondary) {
                factoryInitialized[s] = true;
                LogVerbose("entities=factory_initialized");
            }
        } else if (!forSecondary || factoryInitialized[s] || InitializeFactoryFromPopulation(s, service)) {
            processedFlag = PopulateMapEntity(receiver, service, entity, s, original, methodInfo);
            if (processedFlag && !populationObserved[s] && (forSecondary || IsSecondaryWorldActive())) {
                populationObserved[s] = true;
                LogVerbose(forSecondary ? "entities=initial_population_complete scope=secondary"
                                   : "entities=initial_population_complete scope=primary");
            }
        } else {
            Log("entities=population_dependencies_missing");
            bootstraps[s].stateObj = BootstrapState::Stopping;
        }
    } __finally {
        if (onUnityThread) SwitchEntityFactory(prevVal);
        LeaveVisualContext(context);
        if (onUnityThread && entRenderDepth > 0) --entRenderDepth;
        if (entitySlot) AddPerfSection(PerfSection::EntPop, tEnt);
    }
    if (forSecondary && prevVal == 0) AttachSessionEntityRoots(s);
    return processedFlag;
}


void* InvokeRegistryMember(void* objPtr, const void* member, void** arguments) {
    const void* concreteObj = objPtr ? entityFactoryApi.virtualMethod(objPtr, member) : nullptr;
    void* exception = nullptr;
    void* fieldVal = concreteObj ? pointerApi.invoke(concreteObj, objPtr, arguments, &exception) : nullptr;
    return exception ? nullptr : fieldVal;
}


bool GuardPendingPopulation(const PendingEntity& entryItem, ULONGLONG nowTick, unsigned& budget) {
    if (nowTick >= entryItem.expiration) return false;
    if (!budget) return true;
    --budget;
    auto& previousFactory = entityFactoryApi;
    void* population = viewApi.target(entryItem.population);
    void* entity = viewApi.target(entryItem.entity);
    void* looks = viewApi.target(entryItem.looks);
    if (!population || !entity || !looks) return false;
    void* context = nullptr;
    api.fieldGetValue(population, previousFactory.populationContextField, &context);
    void* infos = InvokeRegistryMember(context, previousFactory.infosRegistryMethod);
    auto id = entryItem.id;
    void* parameters[]{&id};
    if (InvokeRegistryMember(infos, previousFactory.infoByIdMethod, parameters) != entity) return false;
    void* actorList = InvokeRegistryMember(context, previousFactory.actorsRegistryMethod);
    if (!actorList) return true;
    if (void* actorObj = InvokeRegistryMember(actorList, previousFactory.actorByIdMethod, parameters)) {
        void* service = nullptr;
        api.fieldGetValue(population, previousFactory.populationServiceField, &service);
        if (GuardSessionEntity(actorObj, service)) return false;
    }
    void* exception = nullptr;
    void* arguments[]{entity};
    if (!pointerApi.invoke(previousFactory.lookMethod, looks, arguments, &exception) || exception) return true;
    const bool restoredFlag = HandleEntityRendering(population, entity, SessionCall::PopulateMap,
        reinterpret_cast<const void*>(previousFactory.originalPopulate), nullptr);
    if (restoredFlag && IsValidSession(entryItem.session) && !populationCatchupObserved[entryItem.session]) {
        populationCatchupObserved[entryItem.session] = true;
        LogVerbose(entryItem.session >= 1 ? "entities=creation_replayed_with_appearance scope=secondary"
                                       : "entities=creation_replayed_with_appearance scope=primary");
    }
    return !restoredFlag;
}


void FlushPendingPopulation() {
    static size_t index = 0;
    static size_t entriesRemaining = 0;
    static unsigned attemptsRemaining = 0;
    if (populationResumeInProgress) return;
    if (pendingEntities.empty() || !IsSecondaryWorldActive()) {
        entriesRemaining = 0;
        return;
    }
    const auto nowTick = GetTickCount64();
    if (!entriesRemaining) {
        if (nowTick < nextPopulationResumeMs) return;
        entriesRemaining = pendingEntities.size();
        attemptsRemaining = 32;
    }
    // Keep the 200 ms retry interval and the 32 attempts per round. Split that round
    // across frames when entity creation is expensive during simultaneous map loads.
    entriesRemaining = (std::min)(entriesRemaining, pendingEntities.size());
    using Clock = std::chrono::steady_clock;
    const auto deadline = Clock::now() + std::chrono::milliseconds(2);
    const auto populationStart = PerfClock();
    populationResumeInProgress = true;
    __try {
        do {
            if (index >= pendingEntities.size()) index = 0;
            const auto entryItem = pendingEntities[index];
            if (GuardPendingPopulation(entryItem, nowTick, attemptsRemaining)) {
                ++index;
            } else {
                ReleasePendingEntity(entryItem);
                pendingEntities[index] = pendingEntities.back();
                pendingEntities.pop_back();
            }
            --entriesRemaining;
        } while (entriesRemaining && attemptsRemaining && !pendingEntities.empty() && Clock::now() < deadline);
        if (!entriesRemaining || !attemptsRemaining || pendingEntities.empty()) {
            entriesRemaining = 0;
            nextPopulationResumeMs = nowTick + 200;
        }
    } __finally {
        populationResumeInProgress = false;
        AddPerfSection(PerfSection::DeferredPopulation, populationStart);
    }
}


void* BuildWithFactory(void* service, std::uintptr_t entryItem, void* variant, void* valList,
                            SessionCall call, const void* original, const void* methodInfo) {
    const bool onUnityThread = entityFactoryApiReady && IsSecondaryWorldActive() && GetCurrentThreadId() == mainThread;
    const int s = onUnityThread ? OwningSecondarySession(service, entityFactoryApi.populationBusField) : 0;
    const bool forSecondary = IsSecondarySession(s);
    const int prevVal = activeEntityFactorySession;
    if (forSecondary && (bootstraps[s].stateObj == BootstrapState::Stopped || !PrepareEntityFactory(s))) return nullptr;
    const auto context = EnterVisualContext(onUnityThread && IsSecondaryWorldActive() ? s : UNKNOWN_SESSION);
    if (onUnityThread && entityFactories[s].references) SwitchEntityFactory(s);
    void* result = nullptr;
    __try {
        if (forSecondary && !factoryInitialized[s] && !InitializeFactoryFromPopulation(s, service)) {
            Log("entities=creation_dependencies_missing");
            bootstraps[s].stateObj = BootstrapState::Stopping;
        } else if (call == SessionCall::BuildEntity) {
            const auto fieldFlagsVal = reinterpret_cast<std::uintptr_t>(valList);
            result = reinterpret_cast<void* (*)(void*, void*, int, bool, bool, const void*)>(original)(
                service, reinterpret_cast<void*>(entryItem), static_cast<int>(fieldFlagsVal),
                ((fieldFlagsVal >> 32) & 0xff) != 0, ((fieldFlagsVal >> 40) & 0xff) != 0, methodInfo);
        } else {
            result = reinterpret_cast<void* (*)(void*, std::uintptr_t, void*, int, const void*)>(original)(
                service, entryItem, valList, static_cast<int>(reinterpret_cast<std::uintptr_t>(variant)), methodInfo);
        }
        if (forSecondary && result) AttachEntityToSession(result, service);
    } __finally {
        if (onUnityThread) SwitchEntityFactory(prevVal);
        LeaveVisualContext(context);
    }
    if (forSecondary && prevVal == 0) AttachSessionEntityRoots(s);
    return result;
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
