#pragma once

#include "frame_presentation.h"
#include "session_slots.h"

namespace shared_engine {

struct ViewFrame {
    FramePresentation<MAX_SECONDARY_SESSIONS> presentation;
    int focusedSession = UNKNOWN_SESSION;
    int windowCount = 0;
    bool hasViews = false;
    bool hasFirstFrame = false;
};

ViewFrame PrepareViewFrame(std::uint64_t frame);
void PresentViewFrame(const ViewFrame& viewFrame);
void MaintainForegroundFrameRate(int focus, bool allowUnfocusedCap = false, bool hasVisibleView = false);
bool IsUnfocusedFrameRateCapActive();
void RecordPresentedFrames(int slot, bool foreground, std::uint64_t count);
void UpdateView(int s, const ViewFrame& frame);

} // namespace shared_engine
