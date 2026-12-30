#ifndef DOCK_WINDOW_LAYOUT_H
#define DOCK_WINDOW_LAYOUT_H

#include <windows.h>
#include <stdbool.h>
#include <stdio.h>
#include <wchar.h>

enum {
    LAYOUT_LEFT = 0, LAYOUT_RIGHT, LAYOUT_TOP, LAYOUT_BOTTOM, LAYOUT_FILL, LAYOUT_CENTER,
    LAYOUT_TOP_LEFT, LAYOUT_TOP_RIGHT, LAYOUT_BOTTOM_LEFT, LAYOUT_BOTTOM_RIGHT, LAYOUT_COUNT
};

enum { ARRANGE_THIRDS = 0, ARRANGE_SIDE, ARRANGE_MAX = 3 };

static inline RECT window_layout_cell(RECT work, int column, int columns, int row, int rows)
{
    LONG w = work.right - work.left, h = work.bottom - work.top;
    RECT cell = { work.left + w * column / columns, work.top + h * row / rows,
                  work.left + w * (column + 1) / columns, work.top + h * (row + 1) / rows };
    return cell;
}

static inline RECT window_layout_rect(int layout, RECT work, RECT current)
{
    switch (layout) {
    case LAYOUT_LEFT:         return window_layout_cell(work, 0, 2, 0, 1);
    case LAYOUT_RIGHT:        return window_layout_cell(work, 1, 2, 0, 1);
    case LAYOUT_TOP:          return window_layout_cell(work, 0, 1, 0, 2);
    case LAYOUT_BOTTOM:       return window_layout_cell(work, 0, 1, 1, 2);
    case LAYOUT_TOP_LEFT:     return window_layout_cell(work, 0, 2, 0, 2);
    case LAYOUT_TOP_RIGHT:    return window_layout_cell(work, 1, 2, 0, 2);
    case LAYOUT_BOTTOM_LEFT:  return window_layout_cell(work, 0, 2, 1, 2);
    case LAYOUT_BOTTOM_RIGHT: return window_layout_cell(work, 1, 2, 1, 2);
    case LAYOUT_CENTER: {
        LONG w = current.right - current.left, h = current.bottom - current.top;
        LONG room_w = work.right - work.left, room_h = work.bottom - work.top;
        if (w > room_w) w = room_w;
        if (h > room_h) h = room_h;
        RECT centered = { work.left + (room_w - w) / 2, work.top + (room_h - h) / 2, 0, 0 };
        centered.right = centered.left + w;
        centered.bottom = centered.top + h;
        return centered;
    }
    default:                  return work;
    }
}

static inline int window_layout_arrange(int arrangement, RECT work, int windows, RECT out[ARRANGE_MAX])
{
    int n = windows < ARRANGE_MAX ? windows : ARRANGE_MAX;
    if (n < 2) return 0;
    if (arrangement == ARRANGE_THIRDS) {
        for (int i = 0; i < n; i++) out[i] = window_layout_cell(work, i, 3, 0, 1);
        return n;
    }
    out[0] = window_layout_cell(work, 0, 2, 0, 1);
    if (n == 2) out[1] = window_layout_cell(work, 1, 2, 0, 1);
    else {
        out[1] = window_layout_cell(work, 1, 2, 0, 2);
        out[2] = window_layout_cell(work, 1, 2, 1, 2);
    }
    return n;
}

static inline RECT window_layout_transfer(RECT window, RECT from, RECT to)
{
    LONG from_w = from.right - from.left, from_h = from.bottom - from.top;
    LONG to_w = to.right - to.left, to_h = to.bottom - to.top;
    if (from_w <= 0 || from_h <= 0) return to;
    LONG w = MulDiv(window.right - window.left, to_w, from_w);
    LONG h = MulDiv(window.bottom - window.top, to_h, from_h);
    if (w > to_w) w = to_w;
    if (h > to_h) h = to_h;
    LONG x = to.left + MulDiv(window.left - from.left, to_w, from_w);
    LONG y = to.top + MulDiv(window.top - from.top, to_h, from_h);
    if (x > to.right - w) x = to.right - w;
    if (y > to.bottom - h) y = to.bottom - h;
    if (x < to.left) x = to.left;
    if (y < to.top) y = to.top;
    RECT moved = { x, y, x + w, y + h };
    return moved;
}

enum { SAVED_NORMAL = 0, SAVED_MAXIMIZED, SAVED_MINIMIZED };
enum { SAVED_WINDOWS = 40, SAVED_LINE = MAX_PATH + 80 };

typedef struct SavedWindow {
    RECT     bounds;
    int      state;
    unsigned title;
    wchar_t  exe[MAX_PATH];
} SavedWindow;

static inline unsigned saved_title(const wchar_t *text)
{
    unsigned hash = 2166136261u;
    while (*text) hash = (hash ^ (unsigned)*text++) * 16777619u;
    return hash;
}

static inline void saved_window_write(const SavedWindow *window, wchar_t line[SAVED_LINE])
{
    swprintf(line, SAVED_LINE, L"%ld,%ld,%ld,%ld,%d,%u,%ls", window->bounds.left, window->bounds.top,
             window->bounds.right, window->bounds.bottom, window->state, window->title, window->exe);
}

static inline bool saved_window_read(const wchar_t *line, SavedWindow *out)
{
    int path = 0;
    if (swscanf(line, L"%ld,%ld,%ld,%ld,%d,%u,%n", &out->bounds.left, &out->bounds.top, &out->bounds.right,
                &out->bounds.bottom, &out->state, &out->title, &path) != 6 || !path || !line[path]) return false;
    if (out->bounds.right <= out->bounds.left || out->bounds.bottom <= out->bounds.top || out->state < SAVED_NORMAL ||
        out->state > SAVED_MINIMIZED || wcslen(line + path) >= MAX_PATH) return false;
    wcscpy(out->exe, line + path);
    return true;
}

static inline void saved_windows_pair(const SavedWindow *saved, int count, const SavedWindow *open, int windows,
                                      int pair[SAVED_WINDOWS])
{
    bool taken[SAVED_WINDOWS] = {0};
    for (int i = 0; i < count; i++) pair[i] = -1;
    for (int exact = 1; exact >= 0; exact--)
        for (int i = 0; i < count; i++)
            for (int k = 0; k < windows && pair[i] < 0; k++)
                if (!taken[k] && !_wcsicmp(saved[i].exe, open[k].exe) && (!exact || saved[i].title == open[k].title)) {
                    taken[k] = true;
                    pair[i] = k;
                }
}

#endif
