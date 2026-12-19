#ifndef LITEDOCK_HIDE_POLICY_H
#define LITEDOCK_HIDE_POLICY_H

#include <stdbool.h>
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
#endif
