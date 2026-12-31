#ifndef DOCK_MENU_GEOMETRY_H
#define DOCK_MENU_GEOMETRY_H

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
    float separation = new_group ? spacing : extra;
    return menu_bound(separation, 0.f, remaining > 0.f ? remaining : 0.f);
}
typedef enum BarFamily {
    BAR_FAMILY_NONE, BAR_FAMILY_TRAY, BAR_FAMILY_STATS, BAR_FAMILY_AI,
    BAR_FAMILY_STATUS, BAR_FAMILY_TOOLS, BAR_FAMILY_ICONS
} BarFamily;

static inline float menu_bar_item_gap(float unit, BarFamily previous, BarFamily next,
                                      float previous_pad, float next_pad, float extra, float remaining)
{
    float visual = 2.f * unit;
    if (previous != BAR_FAMILY_NONE && previous == next)
        visual = previous == BAR_FAMILY_TRAY ? 1.25f * unit + extra : 1.5f * unit;
    return menu_bound(visual - (previous_pad + next_pad) * 0.5f, 0.f, remaining > 0.f ? remaining : 0.f);
}

static inline float menu_bar_gap_scale(float available, float content, float gaps)
{
    return gaps > 0.f ? menu_bound((available - content) / gaps, 0.f, 1.f) : 1.f;
}

static inline float menu_bar_control_width(float icon, float gap, float scale)
{
    float min_width = 28.f * scale;
    float width = icon + gap;
    return width < min_width ? min_width : width;
}

static inline float menu_bar_pair_width(float first, float second, float gap)
{
    return first + second + (first > 0.f && second > 0.f ? gap : 0.f);
}

enum { BAR_POSITION_LEFT, BAR_POSITION_CENTER, BAR_POSITION_RIGHT };

typedef struct MenuBarBands {
    float left_start, left_end, right_start, right_end;
    float start[3];
} MenuBarBands;

static inline MenuBarBands menu_bar_bands(float width, float inset, float left, float center, float right)
{
    inset = menu_bound(inset, 0.f, width * 0.5f);
    float end = width - inset;
    float room = end - inset;
    left = menu_bound(left, 0.f, room);
    right = menu_bound(right, 0.f, room - left);
    center = menu_bound(center, 0.f, room - left - right);
    float center_start = menu_bound((width - center) * 0.5f, inset + left, end - right - center);
    MenuBarBands b = {inset, end, inset, end, {inset, center_start, end - right}};
    float start = inset + left, finish = end - right;
    b.left_start = left > 0.f ? menu_bound(start + inset, start, center > 0.f ? center_start : finish) : start;
    b.right_end = right > 0.f ? menu_bound(finish - inset, center > 0.f ? center_start + center : b.left_start, finish) : finish;
    b.left_end = b.right_end;
    b.right_start = b.left_start;
    if (center > 0.f) {
        b.left_end = menu_bound(center_start - inset, b.left_start, center_start);
        b.right_start = menu_bound(center_start + center + inset, center_start + center, b.right_end);
    }
    return b;
}

static inline bool menu_bar_media_bands(MenuBarBands *b, float width, float inset, float grouped, float media)
{
    float left = (width - media) * 0.5f;
    float right = left + media;
    float group_start = left - grouped - (grouped > 0.f ? inset : 0.f);
    if (media <= 0.f || group_start < b->left_start + inset || right > b->right_end - inset) return false;
    b->start[1] = group_start;
    b->left_end = group_start - inset;
    b->right_start = right + inset;
    return true;
}
static inline float menu_bar_metric_padding(float gap, float scale)
{
    return menu_bound(gap * 0.5f, 3.f*scale, 8.f*scale);
}

static inline float menu_drag_span(float start, float delta, int edge, float min, float max)
{
    return edge ? menu_bound(start + 2.f*delta*(float)edge, min, max) : start;
}

#endif
