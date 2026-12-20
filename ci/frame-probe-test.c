#include "app/frame_probe_model.h"
#undef NDEBUG
#include <assert.h>

int main(void)
{
    FrameProbeSample sample = {.started = 1000};
    assert(!frame_probe_percentile(&sample, 95));
    frame_probe_sample(&sample, 2000, 1);
    frame_probe_sample(&sample, 9000, 0);
    frame_probe_sample(&sample, 18000, 1);
    frame_probe_sample(&sample, 62000, 1);
    frame_probe_sample(&sample, 81000, 1);
    assert(sample.frames == 4 && sample.gaps == 3 && sample.failures == 1);
    qsort(sample.slots, sample.gaps, sizeof *sample.slots, frame_probe_compare);
    assert(frame_probe_percentile(&sample, 50) == 19000);
    assert(frame_probe_percentile(&sample, 95) == 44000);
    for (unsigned i = 0; i < FRAME_PROBE_MAX_GAPS; i++)
        frame_probe_sample(&sample, 82000 + i, 1);
    assert(sample.gaps == FRAME_PROBE_MAX_GAPS && sample.frames == FRAME_PROBE_MAX_GAPS + 4u);
    return 0;
}
