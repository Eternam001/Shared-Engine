#pragma once

#include "frame_presentation.h"
#include "session_slots.h"

namespace shared_engine {

struct ViewFrame {
    FramePresentation<MAX_SECONDAIRES> presentation;
    int focusedSession = SESSION_INDETERMINEE;
    int windowCount = 0;
    bool hasViews = false;
    bool hasFirstFrame = false;
};

ViewFrame PrepareViewFrame(std::uint64_t frame);
void PresentViewFrame(const ViewFrame& viewFrame);
void MaintientCadencePremierPlan(int focus, bool allowUnfocusedCap = false, bool hasVisibleView = false);
bool EstCadenceHorsFocusActive();
void RecordPresentedFrames(int slot, bool foreground, std::uint64_t count);
void ActualiseVue(int s, const ViewFrame& frame);

} // namespace shared_engine
