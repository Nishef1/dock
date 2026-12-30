#ifndef DOCK_SWITCHER_MODEL_H
#define DOCK_SWITCHER_MODEL_H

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

static inline int switcher_columns(int count, float cell, float room)
{
    int fit = cell > 0.f ? (int)(room / cell) : 1;
    if (fit < 1) fit = 1;
    return count < fit ? (count > 0 ? count : 1) : fit;
}

#endif
