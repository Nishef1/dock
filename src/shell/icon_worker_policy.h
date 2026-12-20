#ifndef DOCK_ICON_WORKER_POLICY_H
#define DOCK_ICON_WORKER_POLICY_H
#include <stdbool.h>

static inline bool icon_worker_size_valid(unsigned size)
{
    return size == 32u || size == 64u || size == 128u || size == 256u;
}

static inline unsigned icon_worker_expected_levels(unsigned size)
{
    if (!icon_worker_size_valid(size)) return 0;
    unsigned levels = 1;
    for (; size > 16u; size /= 2u) levels++;
    return levels;
}
#endif
