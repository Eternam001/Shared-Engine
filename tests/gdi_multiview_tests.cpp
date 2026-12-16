#include "presentation/renderers/gdi_presenter.h"
#include "presentation/view_state.h"
#include "test_check.h"

namespace {
using namespace shared_engine;

constexpr COLORREF Background = RGB(255, 255, 255);
constexpr COLORREF Black = RGB(0, 0, 0);

COLORREF Marker(int slot, int buffer, bool bottom) {
    return RGB(16 * slot, buffer ? 200 : 80, bottom ? 220 : 40);
}

void CreateView(int slot, bool topDown) {
    auto& view = views[slot];
    auto& header = view.bitmap.bmiHeader;
    header.biSize = sizeof(header);
    header.biWidth = 8;
    header.biHeight = topDown ? -4 : 4;
    header.biPlanes = 1;
    header.biBitCount = 32;
    CHECK(EnsureViewDibBuffers(slot));
    for (int buffer = 0; buffer < 2; ++buffer) {
        // Write the DIB memory directly, independently of the GDI drawing path.
        auto* pixels = static_cast<DWORD*>(view.dibBuffers[buffer].pixels);
        for (int y = 0; y < 4; ++y) {
            const auto color = Marker(slot, buffer, topDown ? y >= 2 : y < 2);
            const DWORD bgra = (DWORD{GetRValue(color)} << 16) | (DWORD{GetGValue(color)} << 8) | GetBValue(color);
            for (int x = 0; x < 8; ++x) pixels[y * 8 + x] = bgra;
        }
    }
}

void RunCycle(int count, bool topDown, HDC destination) {
    const auto process = GetCurrentProcess();
    const auto baseline = GetGuiResources(process, GR_GDIOBJECTS);
    for (int slot = 1; slot <= count; ++slot) CreateView(slot, topDown);
    constexpr RECT native{4, 4, 12, 8};
    constexpr RECT square{0, 0, 16, 16};
    constexpr RECT wide{0, 0, 24, 4};
    for (int slot = 1; slot <= count; ++slot) {
        auto& view = views[slot];
        CHECK(PatBlt(destination, 0, 0, 24, 16, WHITENESS));
        PaintViewImage(slot, destination, native, true);
        CHECK(GetPixel(destination, 5, 5) == Black && GetPixel(destination, 0, 0) == Background);
        view.hasFrame = true;
    }
    // Alternate the source buffer and destination aspect ratio while all views
    // are alive. Unique colors detect stale pixels, cross-view reuse and inversion.
    for (int pass = 0; pass < 6; ++pass) {
        for (int slot = count; slot > 0; --slot) {
            const int buffer = (pass + slot) % 2;
            views[slot].displayedBuffer = buffer;
            const auto top = Marker(slot, buffer, false);
            const auto bottom = Marker(slot, buffer, true);
            PaintViewImage(slot, destination, native, false);
            CHECK(GetPixel(destination, 4, 4) == top && GetPixel(destination, 11, 7) == bottom);
            PaintViewImage(slot, destination, square, true);
            CHECK(GetPixel(destination, 0, 3) == Black && GetPixel(destination, 15, 12) == Black);
            CHECK(GetPixel(destination, 0, 4) == top && GetPixel(destination, 15, 11) == bottom);
            PaintViewImage(slot, destination, wide, true);
            CHECK(GetPixel(destination, 7, 0) == Black && GetPixel(destination, 16, 3) == Black);
            CHECK(GetPixel(destination, 8, 0) == top && GetPixel(destination, 15, 3) == bottom);
        }
    }
    for (int slot = 1; slot <= count; ++slot) {
        ReleaseViewDibBuffers(slot);
        views[slot] = {};
        PaintViewImage(slot, destination, square, true);
        CHECK(GetPixel(destination, 8, 8) == Black);
        if (slot < count) {
            PaintViewImage(count, destination, native, true);
            CHECK(GetPixel(destination, 5, 4) == Marker(count, (5 + count) % 2, false));
        }
    }
    CHECK(GetGuiResources(process, GR_GDIOBJECTS) == baseline);
}
}

int main() {
    const auto baseline = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    BITMAPINFO target{};
    target.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    target.bmiHeader.biWidth = 24;
    target.bmiHeader.biHeight = -16;
    target.bmiHeader.biPlanes = 1;
    target.bmiHeader.biBitCount = 32;
    DibBuffers buffers{};
    CHECK(EnsureDibBuffers(buffers, target, CreateDIBSection));
    for (int count : {1, 5, MAX_SECONDARY_SESSIONS}) {
        RunCycle(count, true, buffers[0].draw);
        RunCycle(count, false, buffers[0].draw);
    }
    ReleaseDibBuffers(buffers);
    CHECK(GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS) == baseline);
}
