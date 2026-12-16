#pragma once

#include "windows_api.h"

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE
LONG ViewHeight(int s);
RECT ImageRect(int s, const RECT& client);
bool EnsureViewDibBuffers(int s);
void ReleaseViewDibBuffers(int s);
void PaintViewImage(int s, HDC dc, const RECT& bounds, bool clearMargins);
#endif

} // namespace shared_engine
