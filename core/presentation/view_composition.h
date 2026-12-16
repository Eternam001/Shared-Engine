#pragma once

#include "presentation_extent.h"
#include <optional>

namespace shared_engine {

struct SecondaryBootstrap;

struct ViewSource {
    void* camera;
    void* documentType;
    void* document;
    void* panel;
    PresentationExtent extent;
};

std::optional<ViewSource> ReadViewSource();
bool PrepareViewGraphics(int slot, SecondaryBootstrap& view, const ViewSource& source);
void ActivateViewGraphics(const SecondaryBootstrap& view);

} // namespace shared_engine
