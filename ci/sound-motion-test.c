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
    assert(motion_page_leave(0.f) == 1.f && motion_page_leave(0.5f) == 0.f);
    assert(motion_page_enter(0.3f) == 0.f && motion_page_enter(1.f) == 1.f);
    float eased = motion_approach(0.f, 1.f, 1.f / 30.f, 18.f);
    assert(eased > 0.f && eased < 0.6f);
    assert(motion_approach(0.998f, 1.f, 0.016f, 18.f) == 1.f);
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
    assert(motion_rubber_band(5.f, 0.f, 10.f, 100.f) == 5.f);
    float past = motion_rubber_band(60.f, 0.f, 10.f, 100.f), further = motion_rubber_band(1000.f, 0.f, 10.f, 100.f);
    assert(past > 10.f && past < 60.f && further > past && further < 110.f);
    assert(motion_rubber_band(20.f, 0.f, 10.f, 100.f) - 10.f > (past - motion_rubber_band(50.f, 0.f, 10.f, 100.f)));
    assert(fabsf(motion_rubber_band(-50.f, 0.f, 10.f, 100.f) + (past - 10.f)) < 0.001f);
    assert(motion_rubber_band(50.f, 0.f, 10.f, 0.f) == 10.f);
    assert(motion_project(10.f, 0.f, 0.998f) == 10.f);
    assert(fabsf(motion_project(10.f, 1000.f, 0.99f) - 109.f) < 0.01f);
    assert(motion_project(10.f, 1000.f, 0.f) == 10.f);
    MotionElastic elastic = {0};
    assert(motion_elastic_push(&elastic, 40.f, 100.f) == 40.f && elastic.raw == 0.f);
    assert(motion_elastic_push(&elastic, 130.f, 100.f) == 100.f && elastic.raw == 30.f);
    assert(motion_elastic_push(&elastic, 120.f, 100.f) == 100.f && elastic.raw == 50.f);
    assert(motion_elastic_offset(&elastic, 12.f) > 0.f && motion_elastic_offset(&elastic, 12.f) < 12.f);
    assert(motion_elastic_push(&elastic, -10.f, 100.f) == 0.f && elastic.raw == -10.f);
    assert(motion_elastic_push(&elastic, 30.f, 100.f) == 30.f && elastic.raw == 0.f);
    motion_elastic_push(&elastic, 140.f, 100.f);
    int settle = 0;
    while (motion_elastic_settle(&elastic, 1.f/60.f) && settle < 600) settle++;
    assert(settle > 2 && settle < 600 && elastic.raw == 0.f && elastic.velocity == 0.f);
    float press = 1.f, press_speed = 0.f, lowest = 1.f;
    for (int i = 0; i < 240; i++) {
        motion_spring_preset(&press, &press_speed, 0.f, 1.f/120.f, 0.24f, MOTION_ELASTIC, 0.004f);
        lowest = fminf(lowest, press);
    }
    assert(press == 0.f && lowest < -0.02f && lowest > -0.2f);
    press = 1.f; press_speed = 0.f; lowest = 1.f;
    for (int i = 0; i < 240; i++) {
        motion_spring_preset(&press, &press_speed, 0.f, 1.f/120.f, 0.24f, MOTION_UI, 0.004f);
        lowest = fminf(lowest, press);
    }
    assert(press == 0.f && lowest >= 0.f);
    assert(motion_panel_elastic(0.f) == 0.f && motion_panel_elastic(1.f) == 1.f);
    float peak = 0.f;
    for (int i = 0; i <= 100; i++) peak = fmaxf(peak, motion_panel_elastic(i / 100.f));
    assert(peak > 1.15f && peak < 1.25f);
    float crest = 0.f;
    for (int i = 0; i <= 420; i++) crest = fmaxf(crest, motion_spring_at(i / 1000.f, MOTION_MENU_FREQUENCY, MOTION_MENU_DAMPING));
    assert(motion_spring_at(0.f, MOTION_MENU_FREQUENCY, MOTION_MENU_DAMPING) == 0.f && crest > 1.01f && crest < 1.02f);
    assert(fabsf(motion_spring_at(MOTION_MENU_SECONDS, MOTION_MENU_FREQUENCY, MOTION_MENU_DAMPING) - 1.f) < 0.01f);
    assert(fabs(motion_frame_due(1.0, 1.001, 0.01) - 1.01) < 1e-9);
    assert(fabs(motion_frame_due(0.0, 5.0, 0.01) - 5.01) < 1e-9);
    assert(motion_glide(0.f, 0.2f) == 0.f && motion_glide(1.f, 0.2f) == 1.f);
    assert(fabsf(motion_glide(0.5f, 0.2f) - 0.5f) < 0.0001f && motion_glide(0.05f, 0.2f) < 0.05f);
    for (int i = 1; i <= 100; i++) assert(motion_glide(i / 100.f, 0.2f) >= motion_glide((i - 1) / 100.f, 0.2f));
    assert(motion_menu_close(0.f) == 0.f && motion_menu_close(1.f) == 1.f);
    for (int i = 1; i <= 100; i++) assert(motion_menu_close(i / 100.f) >= motion_menu_close((i - 1) / 100.f));
    assert(motion_slice(10.f, 300.f, 500.f, 40.f) == 10.f);
    assert(motion_slice(290.f, 300.f, 500.f, 40.f) == 490.f);
    assert(motion_slice(150.f, 300.f, 500.f, 40.f) == 250.f);
    assert(motion_slice(30.f, 60.f, 500.f, 40.f) <= 40.f && motion_slice(60.f, 60.f, 500.f, 40.f) == 500.f);
    for (int i = 0; i <= 10; i++) {
        float opacity = i / 10.f, t = motion_fade_resume(opacity);
        assert(fabsf(t * t * (3.f - 2.f * t) - opacity) < 0.001f);
    }
    for (int i = 0; i < MOTION_POOF_PUFFS; i++) {
        MotionPuff born = motion_poof(i, 0.f), half = motion_poof(i, MOTION_POOF_SECONDS * 0.5f);
        MotionPuff gone = motion_poof(i, MOTION_POOF_SECONDS);
        assert(born.alpha > half.alpha && half.alpha > 0.f && gone.alpha == 0.f && gone.radius > born.radius);
        assert(fabsf(gone.x) + gone.radius < 1.f && fabsf(gone.y) + gone.radius < 1.f);
    }
    return 0;
}
