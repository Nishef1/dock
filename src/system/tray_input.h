#ifndef LITEDOCK_TRAY_INPUT_H
#define LITEDOCK_TRAY_INPUT_H
#include <stdint.h>
#include <stdbool.h>

static inline bool tray_pointer_stayed(long x, long y, long old_x, long old_y, uint64_t age)
{
    return age <= 1100 && x >= old_x-8 && x <= old_x+8 && y >= old_y-8 && y <= old_y+8;
}

static inline long tray_absolute_axis(long spot, long origin, long span)
{
    if (span < 1) return 0;
    int64_t delta = (int64_t)spot - origin;
    if (delta < 0) delta = 0;
    if (delta >= span) delta = span - 1;
    return (long)((delta * 65536 + 32768) / span);
}
#endif
