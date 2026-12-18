#ifndef LITEDOCK_ICON_ALPHA_H
#define LITEDOCK_ICON_ALPHA_H
#include <stdint.h>

static inline uint32_t icon_alpha(uint32_t black, uint32_t white)
{
    unsigned low[3], difference = 0;
    for (unsigned i = 0; i < 3; i++) {
        unsigned shift = i * 8, a = (black >> shift) & 255u, b = (white >> shift) & 255u;
        low[i] = a;
        unsigned d = b >= a ? b - a : 0;
        if (d > difference) difference = d;
    }
    unsigned alpha = 255u - difference;
    for (unsigned i = 0; i < 3; i++) if (low[i] > alpha) low[i] = alpha;
    return (alpha << 24) | (low[2] << 16) | (low[1] << 8) | low[0];
}
#endif
