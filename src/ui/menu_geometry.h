#ifndef LITEDOCK_MENU_GEOMETRY_H
#define LITEDOCK_MENU_GEOMETRY_H

#include <stdbool.h>

static inline float menu_bound(float v, float lo, float hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static inline float menu_scroll_limit(float viewport, float content)
{
    return content > viewport ? content - viewport : 0.f;
}

static inline float menu_visible_offset(float y, float row, float offset, float viewport, float content)
{
    if (y < offset) offset = y;
    else if (y + row > offset + viewport) offset = y + row - viewport;
    return menu_bound(offset, 0.f, menu_scroll_limit(viewport, content));
}

static inline float menu_tail_center(float x, float width, float inset)
{
    if (2.f * inset >= width) return width * 0.5f;
    return menu_bound(x, inset, width - inset);
}

static inline float menu_tail_width(float depth, float length, float half_width)
{
    return half_width * (1.f - menu_bound(depth / length, 0.f, 1.f));
}
static inline float menu_bar_separation(float spacing, bool new_group, float extra, float remaining)
{
    float separation = new_group ? spacing * 0.5f : extra;
    return separation <= remaining ? separation : 0.f;
}
#endif
