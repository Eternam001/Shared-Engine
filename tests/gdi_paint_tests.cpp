#include "presentation/renderers/gdi_presenter.h"
#include "presentation/view_state.h"
#include "test_check.h"

int main() {
    using namespace shared_engine;
    constexpr int slot = FIRST_SECONDARY_SESSION;
    auto& view = views[slot];
    auto& header = view.bitmap.bmiHeader;
    header.biSize = sizeof(header);
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biWidth = 4;
    header.biHeight = INT32_MIN;
    constexpr RECT bounds{2, 2, 10, 10};
    CHECK(ViewHeight(slot) == 0);
    CHECK(ImageRect(slot, bounds).right == 0);
    CHECK(ImageRect(-1, bounds).right == 0);
    CHECK(ImageRect(MAX_SESSIONS, bounds).right == 0);
    header.biHeight = -2;
    const auto image = ImageRect(slot, bounds);
    CHECK(image.left == 2 && image.right == 10 && image.top == 4 && image.bottom == 8);
    CHECK(EnsureViewDibBuffers(slot));
    view.hasFrame = true;
    constexpr COLORREF red = RGB(255, 0, 0);
    CHECK(PatBlt(view.dibBuffers[0].draw, 0, 0, 4, 2, WHITENESS));
    auto target = view.bitmap;
    target.bmiHeader.biWidth = 12;
    target.bmiHeader.biHeight = -12;
    DibBuffers buffers{};
    CHECK(EnsureDibBuffers(buffers, target, CreateDIBSection));
    const auto dc = buffers[0].draw;
    CHECK(SetStretchBltMode(dc, BLACKONWHITE));
    CHECK(SetPixel(dc, 0, 0, red) == red);
    CHECK(IntersectClipRect(dc, 0, 0, 11, 12) != ERROR);
    const RECT expectedClip{0, 0, 11, 12};
    RECT clip{};
    CHECK(GetClipBox(dc, &clip) == SIMPLEREGION && EqualRect(&clip, &expectedClip));
    for (int i = 0; i < 100; ++i) {
        PaintViewImage(slot, dc, bounds, true);
        CHECK(GetClipBox(dc, &clip) == SIMPLEREGION && EqualRect(&clip, &expectedClip));
        CHECK(GetStretchBltMode(dc) == BLACKONWHITE);
        CHECK(PtVisible(dc, 4, 6) && !PtVisible(dc, 11, 6));
        CHECK(GetPixel(dc, 0, 0) == red);
        CHECK(GetPixel(dc, 4, 2) == RGB(0, 0, 0));
        CHECK(GetPixel(dc, 4, 6) == RGB(255, 255, 255));
    }
    ReleaseDibBuffers(buffers);
    ReleaseViewDibBuffers(slot);
}
