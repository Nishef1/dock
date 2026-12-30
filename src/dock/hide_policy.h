#ifndef DOCK_HIDE_POLICY_H
#define DOCK_HIDE_POLICY_H

#include <stdbool.h>
#include <stdint.h>
typedef struct HideRect { long left, top, right, bottom; } HideRect;

static inline bool hide_intersects(HideRect a, HideRect b, long threshold)
{
    long l = a.left > b.left ? a.left : b.left;
    long t = a.top > b.top ? a.top : b.top;
    long r = a.right < b.right ? a.right : b.right;
    long d = a.bottom < b.bottom ? a.bottom : b.bottom;
    return r - l >= threshold && d - t >= threshold;
}

static inline bool hide_requested(bool auto_hide, bool smart_hide, bool reserve, bool covered)
{
    return auto_hide || (smart_hide && !reserve && covered);
}
static inline bool hide_defer_capture(bool sliding, bool hiding, bool have_matching_background)
{
    return sliding && (hiding || have_matching_background);
}
typedef enum TaskbarAction {
    TASKBAR_LEAVE,
    TASKBAR_ENABLE,
    TASKBAR_RESTORE,
} TaskbarAction;

static inline TaskbarAction taskbar_autohide_action(bool enabled, bool owns_autohide, bool active)
{
    if (enabled && !active) return TASKBAR_ENABLE;
    if (!enabled && owns_autohide && active) return TASKBAR_RESTORE;
    return TASKBAR_LEAVE;
}

#define TASKBAR_LEASE_EVENT L"Local\\DockTaskbarLease"

typedef enum TaskbarWindowAction {
    TASKBAR_WINDOW_LEAVE, TASKBAR_WINDOW_HIDE, TASKBAR_WINDOW_SHOW,
} TaskbarWindowAction;

static inline TaskbarWindowAction taskbar_window_action(bool enabled, bool visible, bool owned)
{
    if (enabled && visible) return TASKBAR_WINDOW_HIDE;
    if (!enabled && !visible && owned) return TASKBAR_WINDOW_SHOW;
    return TASKBAR_WINDOW_LEAVE;
}

static inline bool hover_preview_dismiss(bool visible, bool over_item, bool same_owner)
{
    return visible && over_item && !same_owner;
}

static inline uint64_t hover_preview_delay_left(uint64_t deadline, uint64_t now)
{
    return deadline > now ? deadline - now : 0;
}

static inline bool hover_icon(bool engaged, float along, float across, float cell, float floor, float rest, float grown)
{
    if (engaged) return along >= 0.f && along < cell && across < floor + grown;
    float inset = (cell - rest) * 0.5f;
    return along >= inset && along < cell - inset && across >= floor && across < floor + rest;
}

typedef enum HideEdge { HIDE_EDGE_BOTTOM, HIDE_EDGE_LEFT, HIDE_EDGE_RIGHT } HideEdge;

static inline bool hide_edge_hit(HideRect dock, HideRect screen, HideEdge edge, long x, long y, long depth)
{
    if (depth <= 0 || x < screen.left || x >= screen.right || y < screen.top || y >= screen.bottom)
        return false;
    if (edge == HIDE_EDGE_BOTTOM)
        return x >= dock.left && x < dock.right &&
               (y >= screen.bottom - depth || (y >= dock.bottom - depth && y < dock.bottom));
    if (y < dock.top || y >= dock.bottom) return false;
    if (edge == HIDE_EDGE_LEFT)
        return x < screen.left + depth || (x >= dock.left && x < dock.left + depth);
    return x >= screen.right - depth || (x >= dock.right - depth && x < dock.right);
}

#endif
