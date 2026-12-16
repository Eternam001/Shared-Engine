#pragma once

#include "windows_api.h"
#include <array>

namespace shared_engine {

struct DibBuffer {
    HDC draw;
    HBITMAP image;
    HGDIOBJ initialObject;
    void* pixels;
};

using DibBuffers = std::array<DibBuffer, 2>;

inline void ReleaseDibBuffers(DibBuffers& buffers) noexcept {
    for (auto& buffer : buffers) {
        if (buffer.initialObject) SelectObject(buffer.draw, buffer.initialObject);
        if (buffer.draw) DeleteDC(buffer.draw);
        if (buffer.image) DeleteObject(buffer.image);
        buffer = {};
    }
}

// Keep the pair indivisible. A failed second allocation releases both DCs and
// the first bitmap before the next frame tries again.
template<class CreateBitmapFn>
bool EnsureDibBuffers(DibBuffers& buffers, const BITMAPINFO& bitmap, CreateBitmapFn create) noexcept {
    if (buffers[0].pixels && buffers[1].pixels) return true;
    for (auto& buffer : buffers) {
        if (buffer.pixels) continue;
        buffer.draw = CreateCompatibleDC(nullptr);
        if (buffer.draw) buffer.image = create(buffer.draw, &bitmap, DIB_RGB_COLORS, &buffer.pixels, nullptr, 0);
        if (buffer.image) buffer.initialObject = SelectObject(buffer.draw, buffer.image);
        if (!buffer.initialObject || !buffer.pixels) {
            ReleaseDibBuffers(buffers);
            return false;
        }
    }
    return true;
}

} // namespace shared_engine
