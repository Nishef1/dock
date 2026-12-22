#ifndef LITEDOCK_TRAY_INPUT_H
#define LITEDOCK_TRAY_INPUT_H
#include <stdint.h>
#include <stdbool.h>
#include <wchar.h>

static inline bool tray_tip_prefix(const wchar_t *name, const wchar_t *tip)
{
    size_t length = wcslen(tip);
    return length && !_wcsnicmp(name, tip, length) && (!name[length] || name[length] == L' ');
}

enum { TRAY_AUTO, TRAY_BAR, TRAY_PANEL };

static inline bool tray_on_bar(int preference, bool hidden, int used, int limit)
{
    if (preference == TRAY_BAR) return true;
    return preference != TRAY_PANEL && !hidden && used < limit;
}

static inline bool tray_pointer_stayed(long x, long y, long old_x, long old_y, uint64_t age)
{
    return age <= 1100 && x >= old_x-8 && x <= old_x+8 && y >= old_y-8 && y <= old_y+8;
}

static inline bool tray_context_matches(uint64_t requested, uint64_t actual, bool caption_matches)
{
    return requested && requested == actual && caption_matches;
}

typedef struct TrayArtworkKey {
    uint64_t id;
    const wchar_t *name;
    long bounds[4];
} TrayArtworkKey;

static inline int tray_artwork_previous(const TrayArtworkKey *items, int count, int index,
                                        const TrayArtworkKey *previous, int previous_count)
{
    const TrayArtworkKey *item = &items[index];
    int candidate = -1;
    int matching_names = 0;
    for (int j = 0; j < previous_count; j++) {
        if (wcscmp(item->name, previous[j].name)) continue;
        if (item->id && item->id == previous[j].id) return j;
        candidate = j;
        matching_names++;
    }
    if (matching_names != 1 || !*item->name || !wcscmp(item->name, L"Windows tray app")) return -1;
    const TrayArtworkKey *old = &previous[candidate];
    for (int j = 0; j < count; j++)
        if (j != index && (items[j].id == old->id || !wcscmp(items[j].name, item->name))) return -1;
    for (int axis = 0; axis < 4; axis++)
        if (item->bounds[axis] != old->bounds[axis]) return -1;
    return candidate;
}

static inline bool tray_context_retry(bool issued, bool shell_visible, bool current)
{
    return !issued && !shell_visible && current;
}

static inline long tray_absolute_axis(long spot, long origin, long span)
{
    if (span < 1) return 0;
    int64_t delta = (int64_t)spot - origin;
    if (delta < 0) delta = 0;
    if (delta >= span) delta = span - 1;
    return (long)((delta * 65536 + 32768) / span);
}

static inline bool tray_axis_matches(long inner_lo, long inner_hi, long outer_lo, long outer_hi)
{
    return inner_hi > inner_lo && outer_hi > outer_lo &&
           (int64_t)inner_lo >= (int64_t)outer_lo - 4 && (int64_t)inner_hi <= (int64_t)outer_hi + 4;
}
static inline bool tray_same_shell(uintptr_t old_window, uint32_t old_pid,
                                   uintptr_t window, uint32_t pid)
{
    return window && pid && window == old_window && pid == old_pid;
}

static inline bool tray_shell_replaced(uintptr_t old_window, uint32_t old_pid,
                                       uintptr_t window, uint32_t pid)
{
    return old_window && old_pid && window && pid && !tray_same_shell(old_window, old_pid, window, pid);
}

typedef struct TrayShrink {
    uint64_t signature;
    bool pending;
} TrayShrink;

static inline bool tray_accept_snapshot(TrayShrink *state, bool authoritative, int previous, int next, uint64_t signature)
{
    if (!authoritative) {
        state->pending = false;
        return false;
    }
    if (next < previous && (!state->pending || state->signature != signature)) {
        state->pending = true;
        state->signature = signature;
        return false;
    }
    state->pending = false;
    return true;
}

#endif
