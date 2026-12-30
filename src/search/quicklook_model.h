#ifndef DOCK_QUICKLOOK_MODEL_H
#define DOCK_QUICKLOOK_MODEL_H

#include <stdbool.h>
#include <wchar.h>

enum { LOOK_TYPING_MS = 1000 };

static inline int look_line_count(const wchar_t *text)
{
    int lines = 0;
    while (*text) {
        lines++;
        const wchar_t *end = wcschr(text, L'\n');
        if (!end) break;
        text = end + 1;
    }
    return lines;
}

static inline const wchar_t *look_line(const wchar_t *text, wchar_t *shown, int cap)
{
    int n = 0;
    for (; *text && *text != L'\n'; text++) {
        if (*text == L'\t') for (int i = 0; i < 4 && n < cap - 1; i++) shown[n++] = L' ';
        else if (*text != L'\r' && n < cap - 1) shown[n++] = *text;
    }
    shown[n] = 0;
    return *text ? text + 1 : text;
}

static inline float look_scroll(float at, float by, int lines, int room)
{
    float last = lines > room ? (float)(lines - room) : 0.f, next = at + by;
    return next < 0.f ? 0.f : next > last ? last : next;
}

static inline bool look_starts(bool file_view, bool modified, unsigned long since_typing)
{
    return file_view && !modified && since_typing >= LOOK_TYPING_MS;
}

#endif
