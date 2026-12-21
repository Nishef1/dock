#include "system/sound_motion.h"
#include "core/motion.h"
#undef NDEBUG
#include <assert.h>
int main(void)
{
    float up = sound_motion(0.2f, 0.8f, 0.016f, false);
    float down = sound_motion(0.8f, 0.2f, 0.016f, false);
    assert(up > 0.2f && up < 0.8f);
    assert(down > 0.2f && down < 0.8f);
    assert(sound_motion(0.2f, 0.8f, 0.016f, true) == 0.8f);
    assert(sound_motion(0.8f, 0.0f, 0.25f, false) == 0.0f);
    assert(sound_wave_alpha(0.0f, 0) == 0.f);
    assert(sound_wave_alpha(0.5f, 0) == 1.f);
    assert(sound_wave_alpha(0.5f, 1) == 1.f);
    assert(sound_wave_alpha(0.5f, 2) == 0.f);
    assert(sound_wave_alpha(0.7f, 2) > 0.f && sound_wave_alpha(0.7f, 2) < 1.f);
    assert(sound_wave_alpha(1.f, 2) == 1.f);
    float fast = 0.f, slow = 0.f, vf = 0.f, vs = 0.f;
    for (int i = 0; i < 30; i++) {
        float before = fast;
        motion_spring(&fast, &vf, 1.f, 1.f/240.f, 36.f, 1.f, 0.0001f);
        assert(fast >= before && fast <= 1.f);
    }
    for (int i = 0; i < 5; i++)
        motion_spring(&slow, &vs, 1.f, 1.f/40.f, 36.f, 1.f, 0.0001f);
    assert(fabsf(fast - slow) < 0.0001f);
    assert(!motion_spring(&fast, &vf, 1.f, 4.f, 36.f, 1.f, 0.0001f));
    assert(fast == 1.f && vf == 0.f);
    assert(motion_panel_progress(0.f) == 0.f && motion_panel_progress(1.f) == 1.f);
    assert(motion_panel_progress(0.5f) > 0.85f && motion_panel_progress(0.9f) < 1.f);
    assert(motion_panel_close_step(0.f, 0.016f, 0.f) == 1.f);
    float close = motion_panel_close_step(0.f, 0.3f, 0.2f);
    assert(fabsf(close - 1.f / 6.f) < 0.0001f);
    assert(motion_panel_close_step(0.f, 0.016f, 0.01f) == 1.f);
    assert(motion_panel_close_alpha(0.f) == 1.f && motion_panel_close_alpha(1.f) == 0.f);
    assert(motion_panel_close_travel(0.f) == 0.f && motion_panel_close_travel(1.f) == 1.f);
    assert(motion_panel_close_travel(0.1f) > 0.1f);
    assert(motion_panel_close_travel(0.5f) > 0.5f);
    assert(motion_panel_close_alpha(0.9f) < 0.02f);
    for (int i = 1; i <= 100; i++) {
        float t = i / 100.f, prior = (i - 1) / 100.f;
        assert(motion_panel_close_travel(t) >= motion_panel_close_travel(prior));
        assert(motion_panel_close_alpha(t) <= motion_panel_close_alpha(prior));
        assert(fabsf(motion_panel_close_alpha(t) + motion_panel_close_travel(t) - 1.f) < 0.0001f);
    }
    return 0;
}
