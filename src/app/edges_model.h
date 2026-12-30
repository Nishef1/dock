#ifndef DOCK_EDGES_MODEL_H
#define DOCK_EDGES_MODEL_H

#include <windows.h>
#include <stdbool.h>
#include "dock/hide_policy.h"

enum { EDGE_MONITORS = 8, EDGE_CORNER_MS = 160, EDGE_FOLLOW_MS = 350 };

static inline int edge_monitor_at(const RECT *monitors, int count, POINT pt)
{
    for (int i = 0; i < count; i++)
        if (PtInRect(&monitors[i], pt)) return i;
    return -1;
}

static inline int edge_corner_at(RECT monitor, POINT pt)
{
    int z = 2;
    bool l = pt.x <= monitor.left + z, r = pt.x >= monitor.right - 1 - z;
    bool t = pt.y <= monitor.top + z, b = pt.y >= monitor.bottom - 1 - z;
    if (t && l) return 1;
    if (t && r) return 2;
    if (b && l) return 3;
    if (b && r) return 4;
    return 0;
}

static inline bool edge_calls_dock(RECT monitor, RECT home, HideEdge edge, POINT pt)
{
    HideRect screen = { monitor.left, monitor.top, monitor.right, monitor.bottom };
    return !EqualRect(&monitor, &home) && !edge_corner_at(monitor, pt) &&
           hide_edge_hit(screen, screen, edge, pt.x, pt.y, 2);
}

#endif
