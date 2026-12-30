#ifndef DOCK_SWITCHER_MODEL_H
#define DOCK_SWITCHER_MODEL_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

enum { SWITCHER_CAP = 48, SWITCHER_RECENT = 32, SWITCHER_QUERY = 48 };

static inline void switcher_note(uintptr_t *recent, int *count, int cap, uintptr_t window)
{
    if (!window || cap <= 0) return;
    int at = 0;
    while (at < *count && recent[at] != window) at++;
    if (at == *count) {
        if (*count < cap) (*count)++;
        else at = cap - 1;
    }
    memmove(recent + 1, recent, (size_t)at * sizeof *recent);
    recent[0] = window;
}

static inline int switcher_order(const uintptr_t *stacked, int nstacked, const uintptr_t *recent,
                                 int nrecent, int *out, int cap)
{
    int n = 0;
    for (int r = 0; r < nrecent && n < cap; r++)
        for (int i = 0; i < nstacked; i++)
            if (stacked[i] == recent[r]) { out[n++] = i; break; }
    for (int i = 0; i < nstacked && n < cap; i++) {
        bool placed = false;
        for (int k = 0; k < n && !placed; k++) placed = out[k] == i;
        if (!placed) out[n++] = i;
    }
    return n;
}

static inline bool switcher_contains(const wchar_t *text, const wchar_t *part, size_t length)
{
    for (; *text; text++) {
        size_t i = 0;
        while (i < length && text[i] && towlower(text[i]) == towlower(part[i])) i++;
        if (i == length) return true;
    }
    return !length;
}

static inline bool switcher_matches(const wchar_t *app, const wchar_t *title, const wchar_t *query)
{
    while (*query) {
        while (*query == L' ') query++;
        size_t length = 0;
        while (query[length] && query[length] != L' ') length++;
        if (length && !switcher_contains(app, query, length) && !switcher_contains(title, query, length))
            return false;
        query += length;
    }
    return true;
}

static inline int switcher_step(int selected, int delta, int count)
{
    if (count <= 0) return 0;
    int next = (selected + delta) % count;
    return next < 0 ? next + count : next;
}

static inline int switcher_start(int count, bool current_is_first, int direction)
{
    if (count <= 1) return 0;
    if (direction < 0) return count - 1;
    return current_is_first ? 1 : 0;
}

static inline bool switcher_text_equal(const wchar_t *a, const wchar_t *b)
{
    while (*a && towlower(*a) == towlower(*b)) {
        a++;
        b++;
    }
    return towlower(*a) == towlower(*b);
}

static inline bool switcher_same_app(const wchar_t *aumid, const wchar_t *exe,
                                     const wchar_t *other_aumid, const wchar_t *other_exe)
{
    if (aumid[0] || other_aumid[0]) return switcher_text_equal(aumid, other_aumid);
    return exe[0] && switcher_text_equal(exe, other_exe);
}

static inline float switcher_icon_cell(float room, int count, float natural, float least)
{
    if (count <= 0 || (float)count * natural <= room) return natural;
    float cell = floorf(room / (float)count);
    return cell < least ? least : cell;
}

typedef struct SwitcherPlacement {
    long box[4], window[4];
    bool minimized, placed;
} SwitcherPlacement;

static inline bool switcher_window_changed(const SwitcherPlacement *last, const SwitcherPlacement *now)
{
    return !last->placed || last->minimized != now->minimized ||
           last->window[2] - last->window[0] != now->window[2] - now->window[0] ||
           last->window[3] - last->window[1] != now->window[3] - now->window[1];
}

static inline bool switcher_place_due(const SwitcherPlacement *last, const SwitcherPlacement *now)
{
    return switcher_window_changed(last, now) || memcmp(last->box, now->box, sizeof now->box) != 0;
}

typedef struct SwitcherSlot {
    float x, w;
    int   row;
} SwitcherSlot;

static inline int switcher_flow(SwitcherSlot *slots, int count, float room, float *widest)
{
    int rows = 0;
    *widest = 0.f;
    for (int first = 0, end = 0; first < count; first = end, rows++) {
        float width = 0.f;
        while (end < count && (end == first || width + slots[end].w <= room)) width += slots[end++].w;
        float x = -width * 0.5f;
        for (int i = first; i < end; i++) {
            slots[i].x = x;
            slots[i].row = rows;
            x += slots[i].w;
        }
        if (width > *widest) *widest = width;
    }
    return rows;
}

static inline int switcher_vertical(const SwitcherSlot *slots, int count, int selected, int direction)
{
    if (selected < 0 || selected >= count) return selected;
    int wanted = slots[selected].row + direction, best = selected;
    float center = slots[selected].x + slots[selected].w * 0.5f, nearest = -1.f;
    for (int i = 0; i < count; i++) {
        if (slots[i].row != wanted) continue;
        float distance = fabsf(slots[i].x + slots[i].w * 0.5f - center);
        if (nearest < 0.f || distance < nearest) {
            nearest = distance;
            best = i;
        }
    }
    return best;
}

#endif
