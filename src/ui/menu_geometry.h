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
enum { BAR_CLOCK_LEFT, BAR_CLOCK_CENTER, BAR_CLOCK_RIGHT };

typedef struct MenuBarBands {
    float left_start, left_end, right_start, right_end, clock_start;
} MenuBarBands;

static inline MenuBarBands menu_bar_clock_bands(float width, float inset, float clock_width, int alignment)
{
    inset = menu_bound(inset, 0.f, width * 0.5f);
    float right = width - inset;
    MenuBarBands b = {inset, right, inset, right, inset};
    if (clock_width <= 0.f) return b;
    clock_width = menu_bound(clock_width, 0.f, right - inset);
    if (alignment == BAR_CLOCK_LEFT) {
        b.left_start = b.right_start = menu_bound(inset + clock_width + inset, inset, right);
    } else if (alignment == BAR_CLOCK_RIGHT) {
        b.clock_start = right - clock_width;
        b.left_end = b.right_end = menu_bound(b.clock_start - inset, inset, right);
    } else {
        b.clock_start = (width - clock_width) * 0.5f;
        b.left_end = menu_bound(b.clock_start - inset, inset, right);
        b.right_start = menu_bound(b.clock_start + clock_width + inset, inset, right);
    }
    return b;
}

#endif
