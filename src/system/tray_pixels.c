#include "tray_pixels.h"
#include <stdlib.h>

bool tray_pixels(const uint32_t *src, uint32_t *out)
{
    /* Bilinear background estimate from the four corners, then a soft matte.
       Explorer exposes only composited pixels, not the application's HICON. */
    const uint32_t tl = src[0], tr = src[TRAY_PX - 1];
    const uint32_t bl = src[(TRAY_PX - 1) * TRAY_PX], br = src[TRAY_PX * TRAY_PX - 1];
    int hits = 0;
    const int last = TRAY_PX - 1;
    for (int y = 0; y < TRAY_PX; y++) {
        for (int x = 0; x < TRAY_PX; x++) {
            uint32_t pixel = src[y * TRAY_PX + x];
            int diff = 0;
            for (int shift = 0; shift <= 16; shift += 8) {
                int lt = (int)((tl >> shift) & 255u), rt = (int)((tr >> shift) & 255u);
                int lb = (int)((bl >> shift) & 255u), rb = (int)((br >> shift) & 255u);
                int top = lt * (last - x) + rt * x, bottom = lb * (last - x) + rb * x;
                int backdrop = (top * (last - y) + bottom * y + last * last / 2) / (last * last);
                int error = abs((int)((pixel >> shift) & 255u) - backdrop);
                if (error > diff) diff = error;
            }
            unsigned a = diff <= 9 ? 0u : diff >= 73 ? 255u : (unsigned)(diff - 9) * 4u;
            hits += a >= 32u;
            unsigned r = ((pixel >> 16) & 255u) * a / 255u;
            unsigned g = ((pixel >> 8) & 255u) * a / 255u;
            unsigned b = (pixel & 255u) * a / 255u;
            out[y * TRAY_PX + x] = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
    return hits > 0 && hits < TRAY_PX * TRAY_PX * 3 / 4;
}
