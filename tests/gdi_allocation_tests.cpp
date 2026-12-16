#include "presentation/renderers/gdi_presenter.h"
#include "presentation/view_state.h"
#include "test_check.h"

int main() {
    using namespace shared_engine;
    constexpr int slot = FIRST_SECONDARY_SESSION;
    const HANDLE process = GetCurrentProcess();
    const auto baseline = GetGuiResources(process, GR_GDIOBJECTS);
    // An empty BITMAPINFOHEADER exercises failure after the DC is created.
    for (unsigned attempt = 0; attempt < 32; ++attempt) {
        CHECK(!EnsureViewDibBuffers(slot));
    }
    CHECK(GetGuiResources(process, GR_GDIOBJECTS) == baseline);

    auto& bitmap = views[slot].bitmap.bmiHeader;
    bitmap.biSize = sizeof(bitmap);
    bitmap.biWidth = 2;
    bitmap.biHeight = -2;
    bitmap.biPlanes = 1;
    bitmap.biBitCount = 32;
    bitmap.biCompression = BI_RGB;
    for (unsigned attempt = 0; attempt < 128; ++attempt) {
        int allocations = 0;
        auto failSecond = [&](HDC dc, const BITMAPINFO* info, UINT usage, void** pixels,
                              HANDLE section, DWORD offset) -> HBITMAP {
            if (++allocations == 2) return nullptr;
            return CreateDIBSection(dc, info, usage, pixels, section, offset);
        };
        CHECK(!EnsureDibBuffers(views[slot].dibBuffers, views[slot].bitmap, failSecond));
        CHECK(allocations == 2);
        for (const auto& buffer : views[slot].dibBuffers) {
            CHECK(!buffer.draw && !buffer.image && !buffer.initialObject && !buffer.pixels);
        }
        CHECK(GetGuiResources(process, GR_GDIOBJECTS) == baseline);
    }
    CHECK(EnsureViewDibBuffers(slot));
    for (const auto& buffer : views[slot].dibBuffers) CHECK(buffer.pixels);
    const auto allocated = GetGuiResources(process, GR_GDIOBJECTS);
    CHECK(allocated > baseline);
    CHECK(EnsureViewDibBuffers(slot));
    CHECK(GetGuiResources(process, GR_GDIOBJECTS) == allocated);
    ReleaseViewDibBuffers(slot);
    ReleaseViewDibBuffers(slot);
    CHECK(GetGuiResources(process, GR_GDIOBJECTS) == baseline);
}
