#ifndef DOCK_LAUNCHPAD_ICON_QUEUE_H
#define DOCK_LAUNCHPAD_ICON_QUEUE_H
#include <stdbool.h>

static inline bool lp_icon_keep_idle(unsigned current, unsigned touched)
{
    return current - touched < 24u;
}

static inline bool lp_icon_start(unsigned busy, unsigned visible_waiting, bool visible)
{
    return busy == 0 || (busy == 1 && visible && visible_waiting >= 2);
}

static inline bool lp_icon_before(unsigned demand, unsigned touched,
                                  unsigned other_demand, unsigned other_touched, unsigned current)
{
    bool priority = demand == current, other_priority = other_demand == current;
    return priority != other_priority ? priority : touched < other_touched;
}
#endif
