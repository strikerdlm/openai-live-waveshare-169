#pragma once
#include "Screen.hpp"
#include <cstring>

namespace screen {
constexpr int rows = 10;
static_assert(height % rows == 0);

// Compare native pixels before byte swapping. No previous frame means the
// first draw or a device without enough spare PSRAM for the optional cache.
template<class Send>
void changed_stripes(const Pixel *frame, const Pixel *previous, Send send) {
    for (int y=0; y<height; y+=rows) {
        const Pixel *pixels = frame + y*width;
        if (previous && !std::memcmp(pixels, previous + y*width, rows*width*sizeof(Pixel)))
            continue;
        send(y, pixels);
    }
}
} // namespace screen
