#pragma once

#include "windows_api.h"
#include "session_slots.h"
#include <bitset>

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE
void RevealView(HWND wnd);
bool RevealGroupedViews(const std::bitset<MAX_SESSIONS>& slots);
#endif

} // namespace shared_engine
