#include "world/skin_deferral.h"
#include "presentation/view_api.h"
#include "presentation/view_state.h"
#include "presentation/window_visibility.h"
#include "runtime/runtime_state.h"
#include "sessions/layer_state.h"
#include "sessions/session_state.h"
#include "sessions/ui_state.h"
#include "world/world_state.h"
#include <array>
#include <cstring>
#include <deque>
#include <unordered_map>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

namespace {

constexpr int IL2CPP_FIELD_ATTR_STATIC = 0x10;
constexpr int IL2CPP_FIELD_ATTR_LITERAL = 0x40;
constexpr std::int32_t RENDERING_METHOD_CUSTOMISABLE = 1;
constexpr std::size_t MAX_PENDING_SKINS_PER_SESSION = 2048;

using FnAnimatedBipz = void (*)(void*, const void*);
using FnApplySkinListMoveNext = void (*)(void*, const void*);
using FnAnimator2DAddSkin = void (*)(void*, void*, const void*);
using FnSetCustomisation = void (*)(void*, void*, void*, void*, void*, const void*);

struct ApiSkinsDifferes {
    void* (*classGetFields)(void*, void**);
    int (*fieldGetFlags)(void*);
    const void* (*fieldGetType)(void*);
    size_t (*fieldGetOffset)(void*);
    const char* (*fieldGetName)(void*);
    void* (*classFromType)(const void*);

    void* classeAnimator2D;
    void* classeIAnimator2DRenderer;
    void* classeCustomisableRenderer;
    const void* methodSetCustomisation;
    FnSetCustomisation fnSetCustomisation;

    size_t offCustomisationSlots;
    size_t offRenderingMethod;
    size_t offRenderer;
    size_t offIntendedEmpty;
    size_t offRuleEmpty;
    size_t offHasModifiedSkinIds;
    size_t offModifiedSkinIds;

    size_t offAnimatedAnimator;
    size_t offAnimatedLook;
    bool animatedResolved;
    bool coalesceReady;
    bool deferralReady;
};

ApiSkinsDifferes apiSkins{};
FnAnimatedBipz fnAnimatedBipz = nullptr;
const void* methodeAnimatedBipz = nullptr;

struct PendingSkin {
    void* handle;
    void* cle;
};

// Start with all sessions treated as visible until PrepareViewFrame publishes
// the real visibility mask, so startup frames never defer skins.
std::uint32_t masqueVisiblesCourant = ~0u;
int sessionPremierPlanCourant = SESSION_INDETERMINEE;
std::array<std::deque<PendingSkin>, MAX_SESSIONS> skinsEnAttente{};
std::array<std::unordered_map<void*, void*>, MAX_SESSIONS> indexSkinsEnAttente{};
std::array<std::uint32_t, MAX_SESSIONS> generationsSkins{};
std::array<unsigned, MAX_SESSIONS> tramesAttenteArrierePlan{};
int curseurRotationSkins = PREMIERE_SESSION_SECONDAIRE;
SkinCoalesceState etatCoalescence{};
bool deferralJournalise = false;
bool coalescenceJournalisee = false;
std::uint64_t frequenceHorloge = 0;

template <typename T>
T ReadFieldRaw(const void* objet, size_t offset) {
    T valeur{};
    std::memcpy(&valeur, static_cast<const std::uint8_t*>(objet) + offset, sizeof(T));
    return valeur;
}

template <typename T>
void WriteFieldRaw(void* objet, size_t offset, T valeur) {
    std::memcpy(static_cast<std::uint8_t*>(objet) + offset, &valeur, sizeof(T));
}

std::uint64_t HorlogeTicks() noexcept {
    LARGE_INTEGER c{};
    QueryPerformanceCounter(&c);
    return static_cast<std::uint64_t>(c.QuadPart);
}

std::uint64_t EcouleUs(std::uint64_t debutTicks) noexcept {
    if (frequenceHorloge == 0) {
        LARGE_INTEGER f{};
        if (QueryPerformanceFrequency(&f) && f.QuadPart > 0) {
            frequenceHorloge = static_cast<std::uint64_t>(f.QuadPart);
        } else {
            return 0;
        }
    }
    const std::uint64_t delta = HorlogeTicks() - debutTicks;
    return (delta * 1000000ULL) / frequenceHorloge;
}

bool EstNomType(void* klass, const char* attendu) {
    if (!klass || !api.classGetName) return false;
    const char* nom = api.classGetName(klass);
    return nom && std::strcmp(nom, attendu) == 0;
}

bool EstNomTypePrefixe(void* klass, const char* prefixe) {
    if (!klass || !api.classGetName) return false;
    const char* nom = api.classGetName(klass);
    return nom && std::strncmp(nom, prefixe, std::strlen(prefixe)) == 0;
}

void ResoutChampsAnimated(void* animated) {
    if (apiSkins.animatedResolved || !animated || !apiSkins.classGetFields
        || !apiSkins.fieldGetType || !apiSkins.classFromType) {
        return;
    }
    apiSkins.animatedResolved = true;
    void* klass = api.objectGetClass(animated);
    size_t offAnim = 0;
    size_t offLook = 0;
    while (klass && (!offAnim || !offLook)) {
        void* iter = nullptr;
        while (void* field = apiSkins.classGetFields(klass, &iter)) {
            const int flags = apiSkins.fieldGetFlags(field);
            if ((flags & (IL2CPP_FIELD_ATTR_STATIC | IL2CPP_FIELD_ATTR_LITERAL)) != 0) continue;
            const void* type = apiSkins.fieldGetType(field);
            void* fieldClass = type ? apiSkins.classFromType(type) : nullptr;
            if (!fieldClass) continue;
            if (!offAnim && fieldClass == apiSkins.classeAnimator2D) {
                offAnim = apiSkins.fieldGetOffset(field);
            } else if (!offLook && EstNomType(fieldClass, "EntityLook")) {
                offLook = apiSkins.fieldGetOffset(field);
            }
        }
        klass = api.classGetParent ? api.classGetParent(klass) : nullptr;
    }
    if (offAnim && offLook) {
        apiSkins.offAnimatedAnimator = offAnim;
        apiSkins.offAnimatedLook = offLook;
        apiSkins.deferralReady = true;
    }
}

void FlushCoalescedSetCustomisation(void* animator) noexcept {
    if (!animator || !apiSkins.coalesceReady || !PointeurNatifUnity(animator)) return;
    __try {
        void* renderer = ReadFieldRaw<void*>(animator, apiSkins.offRenderer);
        if (!renderer || api.objectGetClass(renderer) != apiSkins.classeCustomisableRenderer) return;
        void* slots = ReadFieldRaw<void*>(animator, apiSkins.offCustomisationSlots);
        void* intendedEmpty = ReadFieldRaw<void*>(animator, apiSkins.offIntendedEmpty);
        void* ruleEmpty = ReadFieldRaw<void*>(animator, apiSkins.offRuleEmpty);
        const bool hasModified = ReadFieldRaw<std::uint8_t>(animator, apiSkins.offHasModifiedSkinIds) != 0;
        void* modifiedIds = hasModified ? ReadFieldRaw<void*>(animator, apiSkins.offModifiedSkinIds) : nullptr;
        apiSkins.fnSetCustomisation(renderer, slots, intendedEmpty, ruleEmpty, modifiedIds,
                                    apiSkins.methodSetCustomisation);
        if (!coalescenceJournalisee) {
            coalescenceJournalisee = true;
            Log("skin_coalesce=active");
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

int SessionDepuisAnimated(void* animated) noexcept {
    if (!animated || !apiSkins.deferralReady || !apiMondePrete || !apiMonde.objetComposant || !apiMonde.coucheObjet) {
        return SESSION_INDETERMINEE;
    }
    __try {
        void* anim = ReadFieldRaw<void*>(animated, apiSkins.offAnimatedAnimator);
        if (!anim || !PointeurNatifUnity(anim)) return SESSION_INDETERMINEE;
        void* go = apiMonde.objetComposant(anim, nullptr);
        if (!go || !PointeurNatifUnity(go)) return SESSION_INDETERMINEE;
        return SessionDeCouche(apiMonde.coucheObjet(go, nullptr));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return SESSION_INDETERMINEE;
    }
}

void CompacteSkinsMorts(int slot) {
    auto& file = skinsEnAttente[slot];
    auto& index = indexSkinsEnAttente[slot];
    std::deque<PendingSkin> vivants;
    for (const PendingSkin& entree : file) {
        void* cible = entree.handle ? vueApi.target(entree.handle) : nullptr;
        if (!cible) {
            auto it = index.find(entree.cle);
            if (it != index.end() && it->second == entree.handle) {
                index.erase(it);
            }
            if (entree.handle) vueApi.release(entree.handle);
            continue;
        }
        vivants.push_back(entree);
    }
    file.swap(vivants);
}

bool EnfileSkinDiffere(int slot, void* animated) {
    if (!EstSessionSecondaire(slot) || !animated || !vueApiReady || !vueApi.keepWeak || !vueApi.target || !vueApi.release) {
        return false;
    }
    auto& file = skinsEnAttente[slot];
    auto& index = indexSkinsEnAttente[slot];
    if (auto it = index.find(animated); it != index.end()) {
        void* cible = it->second ? vueApi.target(it->second) : nullptr;
        if (cible == animated) {
            return true;
        }
        // Previous object at this address was collected; drop stale index entry.
        // Its handle stays owned by the deque until compacted or popped.
        index.erase(it);
    }
    if (file.size() >= MAX_PENDING_SKINS_PER_SESSION) {
        CompacteSkinsMorts(slot);
        if (file.size() >= MAX_PENDING_SKINS_PER_SESSION) return false;
    }
    void* handle = vueApi.keepWeak(animated, false);
    if (!handle) return false;
    index[animated] = handle;
    file.push_back({handle, animated});
    if (!deferralJournalise) {
        deferralJournalise = true;
        Log("skin_deferral=active");
    }
    return true;
}

void ExecuteSkinDiffere(int slot, void* animated) noexcept {
    if (!animated || !fnAnimatedBipz || !apiSkins.deferralReady || !vueApiReady || !vueApi.isAlive) return;
    __try {
        void* anim = ReadFieldRaw<void*>(animated, apiSkins.offAnimatedAnimator);
        void* look = ReadFieldRaw<void*>(animated, apiSkins.offAnimatedLook);
        if (!anim || !look || !PointeurNatifUnity(anim) || !vueApi.isAlive(anim, nullptr)) return;
        if (!apiMondePrete || !apiMonde.objetComposant || !apiMonde.coucheObjet) return;
        void* go = apiMonde.objetComposant(anim, nullptr);
        if (!go || !PointeurNatifUnity(go)) return;
        if (SessionDeCouche(apiMonde.coucheObjet(go, nullptr)) != slot) return;
        const auto contexte = EntreContexteVisuel(slot);
        __try {
            fnAnimatedBipz(animated, methodeAnimatedBipz);
        } __finally {
            QuitteContexteVisuel(contexte);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

std::size_t DraineSkinsSession(int slot, std::uint64_t debutTrame, std::uint64_t budgetTrameUs,
                               std::uint64_t budgetSessionUs, std::size_t& traitesTrame) {
    if (!EstSessionSecondaire(slot) || !fnAnimatedBipz || !vueApiReady) return 0;
    if (skinsEnAttente[slot].empty()) return 0;

    const std::uint32_t generation = generationsSkins[slot];
    const std::uint64_t debutSession = HorlogeTicks();
    std::size_t traitesSession = 0;
    while (!skinsEnAttente[slot].empty()
           && CanContinueSkinFlush(traitesTrame, EcouleUs(debutTrame), budgetTrameUs)
           && CanContinueSkinFlush(traitesSession, EcouleUs(debutSession), budgetSessionUs)) {
        // Pop and take sole ownership of the GCHandle before releasing or invoking managed code,
        // so a reentrant LibereSkinsDifferes(slot) or EnfileSkinDiffere(slot) cannot double-free
        // or invalidate the iteration state.
        const PendingSkin entree = skinsEnAttente[slot].front();
        skinsEnAttente[slot].pop_front();
        auto& index = indexSkinsEnAttente[slot];
        auto it = index.find(entree.cle);
        if (it != index.end() && it->second == entree.handle) {
            index.erase(it);
        }
        void* animated = entree.handle ? vueApi.target(entree.handle) : nullptr;
        if (entree.handle) vueApi.release(entree.handle);
        // Account for every popped entry (including expired weak handles) so budget checks stay bounded.
        ++traitesSession;
        ++traitesTrame;
        if (!animated) continue;
        ExecuteSkinDiffere(slot, animated);
        if (generationsSkins[slot] != generation) {
            return traitesSession;
        }
    }
    return traitesSession;
}

void AppelBhyvSansCivi(void* animator, void* skinAsset, FnAnimator2DAddSkin fn, const void* methode,
                       void* savedRenderer) noexcept {
    WriteFieldRaw<void*>(animator, apiSkins.offRenderer, nullptr);
    __try {
        fn(animator, skinAsset, methode);
    } __finally {
        WriteFieldRaw<void*>(animator, apiSkins.offRenderer, savedRenderer);
    }
}

} // namespace

bool LieApiSkinsDifferes(void* jeuBrut) {
    apiSkins = {};
    fnAnimatedBipz = nullptr;
    methodeAnimatedBipz = nullptr;
    masqueVisiblesCourant = ~0u;
    sessionPremierPlanCourant = SESSION_INDETERMINEE;
    etatCoalescence = {};

    auto jeu = static_cast<HMODULE>(jeuBrut);
    if (!jeu || !vueApiReady || !api.objectGetClass || !api.classGetName) return false;
    if (!Resolve(jeu, "il2cpp_class_get_fields", apiSkins.classGetFields)
        || !Resolve(jeu, "il2cpp_field_get_flags", apiSkins.fieldGetFlags)
        || !Resolve(jeu, "il2cpp_field_get_type", apiSkins.fieldGetType)
        || !Resolve(jeu, "il2cpp_field_get_offset", apiSkins.fieldGetOffset)
        || !Resolve(jeu, "il2cpp_field_get_name", apiSkins.fieldGetName)
        || !Resolve(jeu, "il2cpp_class_from_type", apiSkins.classFromType)) {
        return false;
    }

    apiSkins.classeAnimator2D = FindClass("Ankama.Animations", "Animator2D");
    apiSkins.classeIAnimator2DRenderer = FindClass("Ankama.Animations.Rendering", "IAnimator2DRenderer");
    apiSkins.classeCustomisableRenderer = FindClass("Ankama.Animations.Rendering", "Animator2DCustomisableRenderer");
    if (!apiSkins.classeAnimator2D || !apiSkins.classeIAnimator2DRenderer || !apiSkins.classeCustomisableRenderer) {
        return false;
    }

    apiSkins.methodSetCustomisation = vueApi.method(apiSkins.classeCustomisableRenderer, "SetCustomisation", 4);
    if (!BindMethod(apiSkins.methodSetCustomisation, apiSkins.fnSetCustomisation)) {
        return false;
    }

    // Resolve Animator2D fields dynamically so weekly obfuscation renames never break coalescing.
    size_t prevHashSetOff = 0;
    bool prevWasHashSet = false;
    size_t candIntended = 0;
    size_t candRule = 0;
    size_t candHasMod = 0;
    bool seenPairHashSet = false;
    bool seenBoolAfterPair = false;
    void* iter = nullptr;
    while (void* field = apiSkins.classGetFields(apiSkins.classeAnimator2D, &iter)) {
        const int flags = apiSkins.fieldGetFlags(field);
        if ((flags & (IL2CPP_FIELD_ATTR_STATIC | IL2CPP_FIELD_ATTR_LITERAL)) != 0) continue;
        const char* name = apiSkins.fieldGetName(field);
        const size_t offset = apiSkins.fieldGetOffset(field);
        const void* type = apiSkins.fieldGetType(field);
        void* fieldClass = type ? apiSkins.classFromType(type) : nullptr;

        if (name && std::strcmp(name, "customisationSlots") == 0) {
            apiSkins.offCustomisationSlots = offset;
        } else if (name && std::strcmp(name, "renderingMethod") == 0) {
            apiSkins.offRenderingMethod = offset;
        } else if (!apiSkins.offRenderer && fieldClass == apiSkins.classeIAnimator2DRenderer) {
            apiSkins.offRenderer = offset;
        }

        if (fieldClass && EstNomTypePrefixe(fieldClass, "HashSet`1")) {
            if (prevWasHashSet && offset == prevHashSetOff + sizeof(void*)) {
                candIntended = prevHashSetOff;
                candRule = offset;
                seenPairHashSet = true;
                seenBoolAfterPair = false;
            }
            prevWasHashSet = true;
            prevHashSetOff = offset;
            continue;
        }
        prevWasHashSet = false;

        if (seenPairHashSet && !seenBoolAfterPair && fieldClass && EstNomType(fieldClass, "Boolean")
            && offset == candRule + sizeof(void*)) {
            candHasMod = offset;
            seenBoolAfterPair = true;
            continue;
        }
        if (seenBoolAfterPair && !apiSkins.offModifiedSkinIds && fieldClass && EstNomTypePrefixe(fieldClass, "List`1")
            && offset > candHasMod && offset <= candHasMod + sizeof(void*)) {
            apiSkins.offIntendedEmpty = candIntended;
            apiSkins.offRuleEmpty = candRule;
            apiSkins.offHasModifiedSkinIds = candHasMod;
            apiSkins.offModifiedSkinIds = offset;
        }
        seenPairHashSet = false;
        seenBoolAfterPair = false;
    }

    apiSkins.coalesceReady = apiSkins.offCustomisationSlots != 0
        && apiSkins.offRenderingMethod != 0
        && apiSkins.offRenderer != 0
        && apiSkins.offIntendedEmpty != 0
        && apiSkins.offRuleEmpty != 0
        && apiSkins.offHasModifiedSkinIds != 0
        && apiSkins.offModifiedSkinIds != 0;
    return apiSkins.coalesceReady;
}

void AppelAppliqueSkinsAnime(void* animated, const void* original, const void* methode) {
    const auto fn = reinterpret_cast<FnAnimatedBipz>(original);
    if (!fn) return;
    if (!animated || GetCurrentThreadId() != mainThread || !apiSkins.classeAnimator2D) {
        fn(animated, methode);
        return;
    }
    if (!fnAnimatedBipz) {
        fnAnimatedBipz = fn;
        methodeAnimatedBipz = methode;
    }
    if (!apiSkins.animatedResolved) {
        ResoutChampsAnimated(animated);
    }
    if (apiSkins.deferralReady) {
        const int slot = SessionDepuisAnimated(animated);
        const int focusActuel = SessionFenetrePremierPlan();
        const int focusEffectif = EstSessionSecondaire(focusActuel) ? focusActuel : sessionPremierPlanCourant;
        if (EstSessionSecondaire(slot)
            && ShouldDeferSkinApplication(slot, vues[slot].hasFrame, masqueVisiblesCourant, focusEffectif)
            && EnfileSkinDiffere(slot, animated)) {
            return;
        }
    }
    fn(animated, methode);
}

void AppelAutomateApplySkinList(void* stateMachine, const void* original, const void* methode) {
    const auto fn = reinterpret_cast<FnApplySkinListMoveNext>(original);
    if (!fn) return;
    if (GetCurrentThreadId() != mainThread || !apiSkins.coalesceReady) {
        fn(stateMachine, methode);
        return;
    }
    etatCoalescence.Enter();
    __try {
        fn(stateMachine, methode);
    } __finally {
        if (void* animator = etatCoalescence.Exit()) {
            FlushCoalescedSetCustomisation(animator);
        }
    }
}

void AppelAjouteSkinAnimator2D(void* animator, void* skinAsset, const void* original, const void* methode) {
    const auto fn = reinterpret_cast<FnAnimator2DAddSkin>(original);
    if (!fn) return;
    if (GetCurrentThreadId() != mainThread || !apiSkins.coalesceReady || etatCoalescence.depth == 0 || !animator) {
        fn(animator, skinAsset, methode);
        return;
    }
    const std::int32_t renderingMethod = ReadFieldRaw<std::int32_t>(animator, apiSkins.offRenderingMethod);
    void* renderer = ReadFieldRaw<void*>(animator, apiSkins.offRenderer);
    if (renderingMethod != RENDERING_METHOD_CUSTOMISABLE || !renderer
        || api.objectGetClass(renderer) != apiSkins.classeCustomisableRenderer) {
        fn(animator, skinAsset, methode);
        return;
    }
    if (void* previous = etatCoalescence.RecordSuppressed(animator)) {
        FlushCoalescedSetCustomisation(previous);
    }
    AppelBhyvSansCivi(animator, skinAsset, fn, methode, renderer);
}

void ActualiseSkinsDifferes(std::uint32_t masqueSessionsVisibles, int sessionPremierPlan) {
    masqueVisiblesCourant = masqueSessionsVisibles;
    sessionPremierPlanCourant = sessionPremierPlan;
    if (!apiSkins.deferralReady || !fnAnimatedBipz) return;

    const std::uint64_t debutTrame = HorlogeTicks();
    const std::uint64_t budgetTrameUs = SkinFlushFrameBudgetUs();
    std::size_t traitesTrame = 0;

    const bool premierPlanEligible = EstSessionSecondaire(sessionPremierPlan)
        && ((masqueSessionsVisibles & (1u << sessionPremierPlan)) != 0
            || (vues[sessionPremierPlan].window && !IsIconic(vues[sessionPremierPlan].window)));

    int slotArrierePlanPrioritaire = SESSION_INDETERMINEE;
    unsigned maxAttenteArrierePlan = 0;
    bool aTravailArrierePlan = false;
    for (int s = PREMIERE_SESSION_SECONDAIRE; s < MAX_SESSIONS; ++s) {
        if (s == sessionPremierPlan) {
            tramesAttenteArrierePlan[s] = 0;
            continue;
        }
        const bool visibleAvecTravail = ((masqueSessionsVisibles & (1u << s)) != 0) && !skinsEnAttente[s].empty();
        if (!visibleAvecTravail) {
            tramesAttenteArrierePlan[s] = 0;
            continue;
        }
        aTravailArrierePlan = true;
        if (tramesAttenteArrierePlan[s] > maxAttenteArrierePlan) {
            maxAttenteArrierePlan = tramesAttenteArrierePlan[s];
            slotArrierePlanPrioritaire = s;
        }
    }

    // If a visible background view was starved on a previous frame (e.g. a single foreground
    // item exceeded the frame budget), serve it first so background views never stall indefinitely.
    std::uint32_t masqueServisTrame = 0;
    if (EstSessionSecondaire(slotArrierePlanPrioritaire) && maxAttenteArrierePlan > 0) {
        if (DraineSkinsSession(slotArrierePlanPrioritaire, debutTrame, budgetTrameUs,
                               SkinFlushBudgetUs(slotArrierePlanPrioritaire, sessionPremierPlan), traitesTrame) > 0) {
            tramesAttenteArrierePlan[slotArrierePlanPrioritaire] = 0;
            masqueServisTrame |= (1u << slotArrierePlanPrioritaire);
        }
    }

    const std::uint32_t genPremierPlanAvant = premierPlanEligible ? generationsSkins[sessionPremierPlan] : 0u;
    if (premierPlanEligible && CanContinueSkinFlush(traitesTrame, EcouleUs(debutTrame), budgetTrameUs)) {
        // Reserve part of the frame budget for visible background views whenever they have pending work.
        DraineSkinsSession(sessionPremierPlan, debutTrame, budgetTrameUs,
                           SkinFlushForegroundBudgetUs(aTravailArrierePlan), traitesTrame);
    }

    const int nbSecondaires = MAX_SESSIONS - PREMIERE_SESSION_SECONDAIRE;
    const int depart = (curseurRotationSkins >= PREMIERE_SESSION_SECONDAIRE && curseurRotationSkins < MAX_SESSIONS)
        ? curseurRotationSkins
        : PREMIERE_SESSION_SECONDAIRE;
    int prochainDepart = depart;
    for (int offset = 0; offset < nbSecondaires; ++offset) {
        const int s = PREMIERE_SESSION_SECONDAIRE + ((depart - PREMIERE_SESSION_SECONDAIRE + offset) % nbSecondaires);
        if (s == sessionPremierPlan) continue;
        if ((masqueSessionsVisibles & (1u << s)) == 0) continue;
        if (skinsEnAttente[s].empty()) continue;
        if (!CanContinueSkinFlush(traitesTrame, EcouleUs(debutTrame), budgetTrameUs)) {
            if ((masqueServisTrame & (1u << s)) == 0) {
                ++tramesAttenteArrierePlan[s];
            }
            continue;
        }
        if (DraineSkinsSession(s, debutTrame, budgetTrameUs,
                               SkinFlushBudgetUs(s, sessionPremierPlan), traitesTrame) > 0) {
            tramesAttenteArrierePlan[s] = 0;
            masqueServisTrame |= (1u << s);
            prochainDepart = PREMIERE_SESSION_SECONDAIRE + ((s - PREMIERE_SESSION_SECONDAIRE + 1) % nbSecondaires);
        }
    }
    curseurRotationSkins = prochainDepart;

    // Top up the foreground view only when its initial slice was capped for background work,
    // its queue generation was not reset mid-frame, and frame budget remains.
    if (aTravailArrierePlan && premierPlanEligible
        && generationsSkins[sessionPremierPlan] == genPremierPlanAvant
        && !skinsEnAttente[sessionPremierPlan].empty()
        && CanContinueSkinFlush(traitesTrame, EcouleUs(debutTrame), budgetTrameUs)) {
        DraineSkinsSession(sessionPremierPlan, debutTrame, budgetTrameUs, budgetTrameUs, traitesTrame);
    }
}

void LibereSkinsDifferes(int slot) {
    if (!EstSessionSecondaire(slot)) return;
    ++generationsSkins[slot];
    tramesAttenteArrierePlan[slot] = 0;
    indexSkinsEnAttente[slot].clear();
    std::deque<PendingSkin> aLiberer;
    aLiberer.swap(skinsEnAttente[slot]);
    if (vueApiReady && vueApi.release) {
        for (const PendingSkin& entree : aLiberer) {
            if (entree.handle) vueApi.release(entree.handle);
        }
    }
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
