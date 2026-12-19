#include "tray_pixels.h"
#include <stdlib.h>
#include <string.h>

/*
 * Cut a tray icon out of a taskbar screenshot. Explorer only exposes the
 * composited pixels, not the application's HICON, so the taskbar colour has
 * to be estimated first (bilinearly from the four corners of the capture) and
 * then un-premultiplied out of every pixel. Restoring the icon's own colour
 * instead of keeping the version blended on the taskbar is what stops light
 * or dark fringes around the glyph once the menu bar resamples it.
 */
bool tray_pixels(const uint32_t *src, int n, uint32_t *out)
{
    if (!src || !out || n < 2 || n > TRAY_PX) return false;
    const uint32_t tl = src[0], tr = src[n - 1];
    const uint32_t bl = src[(n - 1) * TRAY_PX], br = src[(n - 1) * TRAY_PX + n - 1];
    int hits = 0;
    const int last = n - 1;
    for (int y = 0; y < n; y++) {
        for (int x = 0; x < n; x++) {
            uint32_t pixel = src[y * TRAY_PX + x];
            int pc[3] = {(int)((pixel >> 16) & 255u), (int)((pixel >> 8) & 255u), (int)(pixel & 255u)};
            int bg[3], diff = 0;
            for (int k = 0; k < 3; k++) {
                int shift = 16 - 8 * k;
                int lt = (int)((tl >> shift) & 255u), rt = (int)((tr >> shift) & 255u);
                int lb = (int)((bl >> shift) & 255u), rb = (int)((br >> shift) & 255u);
                int top = lt * (last - x) + rt * x, bottom = lb * (last - x) + rb * x;
                bg[k] = (top * (last - y) + bottom * y + last * last / 2) / (last * last);
                int error = abs(pc[k] - bg[k]);
                if (error > diff) diff = error;
            }
            unsigned a;
            if (diff <= 12) a = 0u;
            else if (diff >= 80) a = 255u;
            else a = (unsigned)((diff - 12) * 255 / 68);
            hits += a >= 32u;
            int fg[3] = {0, 0, 0};
            if (a) {
                int inv = 255 - (int)a;
                for (int k = 0; k < 3; k++) {
                    /* solve pixel = fg*a/255 + bg*(255-a)/255 for fg */
                    int v = (pc[k] * 255 - bg[k] * inv + (int)a / 2) / (int)a;
                    fg[k] = v < 0 ? 0 : v > 255 ? 255 : v;
                }
            }
            out[y * n + x] = (a << 24) | ((unsigned)(fg[0] * a / 255) << 16) |
                             ((unsigned)(fg[1] * a / 255) << 8) | (unsigned)(fg[2] * a / 255);
        }
    }
    return hits > 0 && hits < n * n * 3 / 4;
}


int tray_trim(uint32_t *px, int n)
{
    if (!px || n < 2 || n > TRAY_PX) return 0;
    int left = n, top = n, right = -1, bottom = -1;
    for (int y = 0; y < n; y++) for (int x = 0; x < n; x++) {
        if ((px[y*n+x] >> 24) < 32u) continue;
        if (x < left) left = x;
        if (y < top) top = y;
        if (x > right) right = x;
        if (y > bottom) bottom = y;
    }
    if (right < left || bottom < top) return n;
    int width = right - left + 1, height = bottom - top + 1;
    int side = (width > height ? width : height) + 2;
    int minimum = (2*n + 2)/3;
    if (side < minimum) side = minimum;
    if (side >= n) return n;
    int x0 = (left + right + 1 - side)/2, y0 = (top + bottom + 1 - side)/2;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x0 > n - side) x0 = n - side;
    if (y0 > n - side) y0 = n - side;
    for (int y = 0; y < side; y++)
        memmove(px + y*side, px + (y + y0)*n + x0, (size_t)side * sizeof *px);
    memset(px + side*side, 0, (size_t)(n*n - side*side) * sizeof *px);
    return side;
}
