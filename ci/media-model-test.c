#include "system/media_model.h"
#include "core/motion.h"
#undef NDEBUG
#include <assert.h>
int main(void)
{
    MediaCandidate sessions[] = {{2, true}, {3, false}, {4, true}};
    int manual = -1;
    assert(media_choose(sessions, 3, 0, 1, &manual, 0) == 2);
    sessions[2].playing = false;
    assert(media_choose(sessions, 3, 2, 1, &manual, 0) == 0);
    manual = 1;
    assert(media_choose(sessions, 3, 0, 0, &manual, 4) == 1);
    sessions[2] = (MediaCandidate){5, true};
    assert(media_choose(sessions, 3, 1, 0, &manual, 4) == 2 && manual == -1);
    const int64_t s = MEDIA_SECOND;
    assert(media_elapsed(12*s, 10*s, 40*s, 2*s, 1.5, true) == 5*s);
    assert(media_elapsed(12*s, 10*s, 40*s, 2*s, 1.5, false) == 2*s);
    assert(media_elapsed(39*s, 10*s, 40*s, 7*s, 1.0, true) == 30*s);
    assert(media_elapsed(12*s, 10*s, 40*s, 0, 1.0, true) == 2*s);
    assert(media_seek(10*s, 40*s, 14*s, 35*s, 0.0) == 14*s);
    assert(media_seek(10*s, 40*s, 14*s, 35*s, 1.0) == 35*s);
    assert(media_seek(10*s, 40*s, 14*s, 35*s, 0.5) == 25*s);
    assert(media_seek(0, 0, 0, 0, 0.5) == -1);
    assert(media_seek(0, 40*s, 14*s, 14*s, 0.5) == -1);
    assert(media_bar_visible(MEDIA_STATUS_PLAYING, false, 0, 7000));
    assert(!media_bar_visible(MEDIA_STATUS_PLAYING, true, 6000, 7000));
    assert(!media_bar_visible(MEDIA_STATUS_STOPPED, false, 6000, 7000));
    assert(!media_bar_visible(MEDIA_STATUS_PAUSED, false, 0, 7000));
    assert(media_bar_visible(MEDIA_STATUS_PAUSED, false, 1000, 6999));
    assert(!media_bar_visible(MEDIA_STATUS_PAUSED, false, 1000, 7000));
    assert(media_timeline_interval(true, true, 15*s, 13*s, 1.0, 300) == 40);
    assert(media_timeline_interval(false, true, 15*s, 13*s, 1.0, 300) == 0);
    assert(media_timeline_interval(true, true, 15*s, 15*s, 1.0, 300) == 0);
    assert(media_timeline_interval(true, true, 15*s, 15*s, -1.0, 300) == 40);
    assert(media_timeline_interval(true, true, 0, 13*s, 1.0, 300) == 500);
    assert(media_timeline_interval(true, false, 0, 0, 1.0, 300) == 0);
    assert(media_timeline_interval(true, true, 300*s, 13*s, 1.0, 300) == 250);
    uint64_t deadline = 0;
    assert(!motion_tick_due(100, 40, &deadline) && deadline == 140);
    for (uint64_t now = 101; now < 140; now++) assert(!motion_tick_due(now, 40, &deadline));
    assert(motion_tick_due(140, 40, &deadline) && deadline == 180);
    assert(motion_tick_due(300, 40, &deadline) && deadline == 340);
    assert(!motion_tick_due(301, 0, &deadline) && deadline == 0);
    return 0;
}
