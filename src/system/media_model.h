#ifndef DOCK_MEDIA_MODEL_H
#define DOCK_MEDIA_MODEL_H
#include <stdint.h>
#include <stdbool.h>
#define MEDIA_SECOND INT64_C(10000000)

static inline int64_t media_elapsed(int64_t position, int64_t start, int64_t end,
                                   int64_t age, double rate, bool running)
{
    double clock = (double)position;
    if (running && age > 0 && rate >= -16.0 && rate <= 16.0)
        clock += (double)age * rate;
    if (clock <= (double)start) return 0;
    if (end > start && clock >= (double)end) return end - start;
    return clock >= (double)INT64_MAX ? INT64_MAX - start : (int64_t)clock - start;
}

static inline int64_t media_seek(int64_t start, int64_t end, int64_t left, int64_t right, double ratio)
{
    if (start < 0 || end <= start || !(ratio >= 0.0 && ratio <= 1.0)) return -1;
    if (left < start) left = start;
    if (right > end) right = end;
    if (left >= right) return -1;
    double pos = (double)start + ((double)end - (double)start) * ratio;
    if (pos <= (double)left) return left;
    if (pos >= (double)right) return right;
    return (int64_t)pos;
}
#endif
