#include "presentation/frame_presentation.h"
#include "presentation/window_occlusion.h"
#include "session_slots.h"
#include "test_check.h"

namespace {
using namespace shared_engine;

// At 60 Hz a covered view gets one preview per second, evenly spaced.
// Keep this independent of the scheduler's interval and budget calculations.
template<std::size_t Count, std::size_t BackgroundFramesPerMinute>
void RotateFocus() {
    constexpr std::size_t framesPerMinute = 60 * 60;
    constexpr std::size_t minutes = 4 * 60;
    constexpr std::size_t previewPeriod = 60;
    static_assert(Count > 0 && Count <= MAX_SECONDARY_SESSIONS);
    WindowOcclusion<std::size_t, MAX_SECONDARY_SESSIONS> cache;
    std::array<std::size_t, MAX_SECONDARY_SESSIONS> windows{};
    for (std::size_t i = 0; i < Count; ++i) windows[i] = i + 1;
    std::size_t probes = 0;
    for (std::size_t minute = 0; minute < minutes; ++minute) {
        const auto focus = minute % Count;
        const auto hidden = (focus + 1) % Count;
        std::array<std::size_t, MAX_SECONDARY_SESSIONS> totals{};
        std::size_t lastPreview = 0;
        for (std::size_t tick = 0; tick < framesPerMinute; ++tick) {
            const auto frame = minute * framesPerMinute + tick;
            cache.Refresh(frame * 1000ULL / 60, windows[focus], windows,
                [&](std::size_t target, std::size_t foreground) {
                    ++probes;
                    return target != foreground && target == windows[hidden];
                });
            std::array<ViewPresentation, MAX_SECONDARY_SESSIONS> views{};
            for (std::size_t i = 0; i < Count; ++i) {
                if (i == focus) views[i] = ViewPresentation::Foreground;
                else views[i] = cache.Covered(i) ? ViewPresentation::Covered : ViewPresentation::VisibleBackground;
            }
            const auto plan = SchedulePresentation(frame, views, false);
            CHECK(plan.render.test(focus) && plan.visibleCount == (Count == 1 ? 1 : Count - 1));
            auto background = plan.render;
            background.reset(focus);
            if (background.test(hidden)) {
                CHECK(totals[hidden] ? tick - lastPreview == previewPeriod : tick < previewPeriod);
                lastPreview = tick;
                background.reset(hidden);
            }
            CHECK(background.count() <= 1);
            for (std::size_t i = 0; i < views.size(); ++i)
                totals[i] += plan.render.test(i) ? 1u : 0u;
        }
        for (std::size_t i = 0; i < totals.size(); ++i) {
            if (i >= Count) CHECK(totals[i] == 0);
            else if (i == focus) CHECK(totals[i] == framesPerMinute);
            else if (i == hidden) CHECK(totals[i] == 60);
            else CHECK(totals[i] == BackgroundFramesPerMinute);
        }
    }
    CHECK(probes == minutes * 60 * 5 * Count);
}
} // namespace

int main() {
    RotateFocus<1, 0>();
    RotateFocus<2, 0>();
    RotateFocus<3, 1200>();
    RotateFocus<4, 1200>();
    RotateFocus<5, 900>();
    RotateFocus<6, 900>();
    RotateFocus<7, 720>();
    RotateFocus<8, 600>();
}
