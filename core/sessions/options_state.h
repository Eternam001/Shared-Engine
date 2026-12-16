#pragma once

#include "runtime/runtime_state.h"
#include "session_slots.h"
#include <array>
#include <vector>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

enum class SharedOptionKind : std::uint8_t { Boolean, Integer, Slider };

struct SharedOptionField {
    void* containerField;
    void* valueField;
    void* notifyField;
    const void* setMethod;
    SharedOptionKind type;
    bool isFps;
    bool isAudio;
};

struct OptionsStateApi {
    void* cache;
    void* bus;
    std::array<void*, 2> containers;
    std::array<void*, 3> mirrorFields;
    void* (*nextField)(void*, void**);
    const void* (*getFieldType)(const void*);
    int (*fieldFlags)(const void*);
    size_t (*fieldOffset)(void*);
    void* sliderValueClass;
    void* sliderMuteField;
    void* sliderValueField;
    size_t sliderMuteOffset;
    size_t sliderValueOffset;
    const void* saveAllMethod;
    std::vector<SharedOptionField> sharedOptions;
};

constexpr size_t OPTION_SCOPE_OFFSET = 0x10;

struct OptionReference {
    std::uintptr_t address;
    void* reference;
};

struct SecondaryOptionContainer {
    void* reference;
    std::vector<OptionReference> options;
};

inline OptionsStateApi optionsStateApi{};
inline bool optionsStateApiReady = false;
inline std::array<std::array<SecondaryOptionContainer, 2>, MAX_SESSIONS> sessionOptionContainers{};
inline std::array<void*, MAX_SESSIONS> sessionOptionsCache{};
inline std::array<std::uint8_t, 3> hostOptionMirrors{};
inline std::array<std::uint8_t, 3> lastWrittenOptionMirrors{};
inline int activeOptionMirrors = 0;
inline bool optionMirrorsSynced = false;
inline bool secondaryOptionObserved = false;
inline bool secondaryContainerSaveObserved = false;
inline bool sharedOptionsSyncObserved = false;
inline bool directOptionSyncObserved = false;

bool BindOptionsStateApi(HMODULE gameModule);
void TrackSecondaryOptionContainer(SecondaryOptionContainer& tracked, void* container);
void TrackSessionOptions(void* cache);
int SessionFromOption(void* option);
int SessionFromOptionContainer(void* container);
void SaveClosedSessionOptions(int s);

void SyncOptionMirrors(int destTarget);
void ResetSessionOptions(int s);

std::uintptr_t HandleLoadOptionContainers(void* cache, int scope, const void* original, const void* methodInfo);
void HandleSaveOptionContainers(void* cache, bool createBackup, const void* original, const void* methodInfo);
void HandleSaveOptionContainerJson(void* container, const void* original, const void* methodInfo);
void HandleWriteJsonOption(void* option, std::uintptr_t fieldVal, const void* original, const void* methodInfo);

void HandleOptionsGameShutdown(void* cache, const void* original, const void* methodInfo);
void HandleInitOptionsTab(void* tab, bool force, bool playerConnected, int category,
                            const void* original, const void* methodInfo);

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
