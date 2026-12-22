#include "tray_pixels.h"
#include <stdlib.h>
#include <string.h>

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
    int minimum = (n + 1)/2;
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

uint8_t tray_pixels_lightness(const uint32_t *px, int n)
{
    if (!px || n < 2 || n > TRAY_PX) return 128u;
    uint32_t intensity = 0, weight = 0;
    for (int i = 0; i < n*n; i++) {
        uint32_t v = px[i], a = v >> 24;
        if (a < 56) continue;
        intensity += 54u*((v >> 16) & 255u) + 183u*((v >> 8) & 255u) + 19u*(v & 255u);
        weight += a;
    }
    return weight ? (uint8_t)(((uint64_t)intensity * 255u / weight) / 256u) : 128u;
}
