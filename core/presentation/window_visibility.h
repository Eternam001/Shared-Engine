#pragma once

namespace shared_engine {

int ForegroundWindowSession();
bool BringSecondaryWindowToFront();
int ActiveWindowCount();
void InvalidateWindowOcclusion();
bool IsViewCovered(int slot);

} // namespace shared_engine
