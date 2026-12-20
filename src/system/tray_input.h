#ifndef LITEDOCK_TRAY_INPUT_H
#define LITEDOCK_TRAY_INPUT_H
#include <stdint.h>
#include <stdbool.h>

static inline bool tray_overflow_available(bool control_available, int hidden_items)
{
    return control_available && hidden_items > 0;
}

static inline bool tray_pointer_stayed(long x, long y, long old_x, long old_y, uint64_t age)
{
    return age <= 1100 && x >= old_x-8 && x <= old_x+8 && y >= old_y-8 && y <= old_y+8;
}

static inline bool tray_context_matches(uint64_t requested, uint64_t actual, bool caption_matches)
{
    return requested && requested == actual && caption_matches;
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
