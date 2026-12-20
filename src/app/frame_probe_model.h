#ifndef DOCK_FRAME_PROBE_MODEL_H
#define DOCK_FRAME_PROBE_MODEL_H

#include <stdint.h>
#include <stdlib.h>

enum { FRAME_PROBE_MAX_GAPS = 2048 };

typedef struct FrameProbeSample {
    uint64_t started, last, slots[FRAME_PROBE_MAX_GAPS];
    unsigned frames, gaps, failures;
} FrameProbeSample;

static inline void frame_probe_sample(FrameProbeSample *sample, uint64_t now, int submitted)
{
    if (!submitted) { sample->failures++; return; }
    if (sample->frames && sample->gaps < FRAME_PROBE_MAX_GAPS && now >= sample->last)
        sample->slots[sample->gaps++] = now - sample->last;
    sample->last = now;
    sample->frames++;
}

static inline int frame_probe_compare(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : x > y;
}

static inline uint64_t frame_probe_percentile(const FrameProbeSample *sample, unsigned percentile)
{
    if (!sample->gaps) return 0;
    unsigned rank = (sample->gaps * percentile + 99u) / 100u;
    if (!rank) rank = 1;
    if (rank > sample->gaps) rank = sample->gaps;
    return sample->slots[rank-1];
}

#endif
