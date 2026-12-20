#ifndef DOCK_MEDIA_MODEL_H
#define DOCK_MEDIA_MODEL_H
#include <stdint.h>
#include <stdbool.h>
#define MEDIA_SECOND INT64_C(10000000)
enum { MEDIA_STATUS_STOPPED = 3, MEDIA_STATUS_PLAYING = 4, MEDIA_STATUS_PAUSED = 5 };

typedef struct MediaCandidate {
    uint64_t started;
    bool playing;
} MediaCandidate;

static inline int media_choose(const MediaCandidate *list, int count, int previous, int system,
                               int *manual, uint64_t selected_at)
{
    int best = 0;
    for (int i = 0; i < count; i++) {
        if (*manual >= 0 && i != *manual && list[i].playing && list[i].started > selected_at) *manual = -1;
        MediaCandidate a = list[i], b = list[best];
        if (a.playing != b.playing) {
            if (a.playing) best = i;
        } else if (a.playing && a.started != b.started) {
            if (a.started > b.started) best = i;
        } else if (i == previous || (best != previous && i == system) ||
                   (best != previous && best != system && a.started > b.started)) {
            best = i;
        }
    }
    return count ? (*manual >= 0 ? *manual : best) : -1;
}

static inline int64_t media_elapsed(int64_t position, int64_t start, int64_t end,
                                   int64_t age, double rate, bool running)
{
    double clock = (double)position;
    if (running && age > 0 && rate >= -16.0 && rate <= 16.0)
        clock += (double)age * rate;
    if (clock <= (double)start) return 0;
    if (end > start && clock >= (double)end) return end - start;
    return clock >= (double)INT64_MAX ? INT64_MAX - start : (int64_t)clock - start;
}

static inline int64_t media_seek(int64_t start, int64_t end, int64_t left, int64_t right, double ratio)
{
    if (start < 0 || end <= start || !(ratio >= 0.0 && ratio <= 1.0)) return -1;
    if (left < start) left = start;
    if (right > end) right = end;
    if (left >= right) return -1;
    double pos = (double)start + ((double)end - (double)start) * ratio;
    if (pos <= (double)left) return left;
    if (pos >= (double)right) return right;
    return (int64_t)pos;
}

static inline bool media_bar_visible(int status, bool ended, uint64_t last_playing, uint64_t now)
{
    return !ended && (status == MEDIA_STATUS_PLAYING ||
                      (status == MEDIA_STATUS_PAUSED && last_playing && now - last_playing < 6000));
}
static inline int media_timeline_interval(bool playing, bool have_time, int64_t duration, int64_t elapsed,
                                          double rate, float track_px)
{
    if (!playing || !have_time || !(rate >= -16.0 && rate <= 16.0) || rate == 0 ||
        (rate < 0 && elapsed <= 0) || (rate > 0 && duration > 0 && elapsed >= duration)) return 0;
    if (duration <= 0 || !(track_px > 0)) return 500;
    double speed = rate < 0 ? -rate : rate;
    double ms = (double)duration * 600.0 / (MEDIA_SECOND * (double)track_px * speed);
    return ms < 40.0 ? 40 : ms > 250.0 ? 250 : (int)ms;
}
#endif
