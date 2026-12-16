#include "gdi_presenter.h"
#include "dib_buffers.h"
#include "presentation/view_state.h"

namespace shared_engine {

#ifdef DOFUS_SHARED_ENGINE

LONG ViewHeight(int s) {
    if (!IsSecondarySession(s)) return 0;
    const LONG dibHeight = views[s].bitmap.bmiHeader.biHeight;
    if (dibHeight == INT32_MIN) return 0;
    return dibHeight < 0 ? -dibHeight : dibHeight;
}


RECT ImageRect(int s, const RECT& client) {
    if (!IsSecondarySession(s)) return {};
    const LONG sourceWidth = views[s].bitmap.bmiHeader.biWidth;
    const LONG sourceHeight = ViewHeight(s);
    const auto width = std::int64_t{client.right} - client.left;
    const auto height = std::int64_t{client.bottom} - client.top;
    if (sourceWidth <= 0 || sourceHeight <= 0 || width <= 0 || height <= 0
        || width > INT32_MAX || height > INT32_MAX) return {};
    // Choose the limiting axis before MulDiv so the rounded result always fits a LONG.
    LONG widthPx = static_cast<LONG>(width);
    LONG heightPx = static_cast<LONG>(height);
    if (height * sourceWidth > width * sourceHeight) {
        heightPx = MulDiv(widthPx, sourceHeight, sourceWidth);
    } else {
        widthPx = MulDiv(heightPx, sourceWidth, sourceHeight);
    }
    if (widthPx <= 0 || heightPx <= 0) return {};
    const LONG dstLeft = client.left + static_cast<LONG>((width - widthPx) / 2);
    const LONG dstTop = client.top + static_cast<LONG>((height - heightPx) / 2);
    return {dstLeft, dstTop, dstLeft + widthPx, dstTop + heightPx};
}

void PaintViewImage(int s, HDC dc, const RECT& bounds, bool clearMargins) {
    if (!IsSecondarySession(s) || !dc) return;
    auto& v = views[s];
    const int saved = SaveDC(dc);
    if (!saved) return;
    if (v.hasFrame && v.displayedBuffer < v.dibBuffers.size() && v.dibBuffers[v.displayedBuffer].draw) {
        const RECT image = ImageRect(s, bounds);
        const LONG width = image.right - image.left;
        const LONG height = image.bottom - image.top;
        if (width > 0 && height > 0) {
            HDC source = v.dibBuffers[v.displayedBuffer].draw;
            BOOL drawn;
            if (width == v.bitmap.bmiHeader.biWidth && height == ViewHeight(s)) {
                drawn = BitBlt(dc, image.left, image.top, width, height, source, 0, 0, SRCCOPY);
            } else {
                SetStretchBltMode(dc, COLORONCOLOR);
                drawn = StretchBlt(dc, image.left, image.top, width, height, source, 0, 0,
                                   v.bitmap.bmiHeader.biWidth, ViewHeight(s), SRCCOPY);
            }
            if (clearMargins && drawn) {
                ExcludeClipRect(dc, image.left, image.top, image.right, image.bottom);
            }
        }
    }
    if (clearMargins) {
        FillRect(dc, &bounds, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
    }
    RestoreDC(dc, saved);
}

bool EnsureViewDibBuffers(int s) {
    if (!IsSecondarySession(s)) return false;
    auto& v = views[s];
    return EnsureDibBuffers(v.dibBuffers, v.bitmap, CreateDIBSection);
}

void ReleaseViewDibBuffers(int s) {
    if (!IsSecondarySession(s)) return;
    ReleaseDibBuffers(views[s].dibBuffers);
}

#endif // DOFUS_SHARED_ENGINE

} // namespace shared_engine
