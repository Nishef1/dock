#ifndef DOCK_SPOTLIGHT_LAYOUT_H
#define DOCK_SPOTLIGHT_LAYOUT_H

#include <stdbool.h>
#include <wchar.h>

#define SP_FIELD_DIP 68.f
#define SP_FILTER_DIP 32.f
#define SP_ROW_DIP 38.f
#define SP_SECTION_DIP 22.f
#define SP_FOOTER_DIP 40.f
#define SP_TILE_DIP 96.f

static inline bool spotlight_same_target(const wchar_t *pressed, const wchar_t *shown)
{
    return pressed[0] && !wcscmp(pressed, shown);
}

static inline bool spotlight_windows_options(bool internal_action, const wchar_t *path)
{
    return !internal_action && path && path[0] && !wcsstr(path, L"://");
}

static inline float spotlight_width(float work, float wanted)
{
    float margin = work >= 256.f ? 32.f : 0.f;
    return work - margin < wanted ? work - margin : wanted;
}

static inline bool spotlight_filters(bool has_query, int mode)
{
    return has_query || mode != 0;
}

static inline float spotlight_home_height(int rows)
{
    return SP_FIELD_DIP + SP_FOOTER_DIP + SP_SECTION_DIP + rows*SP_TILE_DIP + 12.f;
}

static inline int spotlight_home_columns(float width)
{
    int tight = (int)((width - 24.f) / 96.f), wide = (int)((width - 24.f) / 120.f);
    int columns = wide > 5 ? wide : tight > 5 ? 5 : tight;
    return columns < 1 ? 1 : columns;
}

static inline int spotlight_home_rows(float height, int columns, int cap)
{
    int rows = (int)((height - spotlight_home_height(0)) / SP_TILE_DIP);
    if (rows > cap / columns) rows = cap / columns;
    return rows < 1 ? 1 : rows;
}

static inline int spotlight_grid_move(int selected, int count, int columns, int dx, int dy)
{
    if (count <= 0) return 0;
    int row = selected / columns + dy;
    if (row < 0 || row > (count - 1) / columns) return selected;
    int next = selected + dy*columns + dx;
    return next < 0 ? 0 : next >= count ? count - 1 : next;
}
static inline int spotlight_row_cap(float height)
{
    float chrome = SP_FIELD_DIP + SP_FILTER_DIP + SP_SECTION_DIP * 2.f + SP_FOOTER_DIP + 18.f;
    int cap = height > chrome ? (int)((height - chrome) / SP_ROW_DIP) : 0;
    return cap < 1 ? 1 : cap;
}

static inline float spotlight_result_name_width(float width, bool detail)
{
    float available = width - 65.f;
    return detail ? available * 0.59f : available;
}

static inline int spotlight_action_move(int focus, int count, int dx, int dy)
{
    if (count < 1 || focus >= count) return -1;
    if (focus < 0) return dx > 0 ? 0 : -1;
    if (dx < 0) return focus % 2 ? focus - 1 : -1;
    if (dx > 0) return focus % 2 || focus + 1 >= count ? focus : focus + 1;
    int next = focus + 2 * dy;
    return next >= 0 && next < count ? next : focus;
}

#endif
