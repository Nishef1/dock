#include "system/sound_motion.h"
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
    return 0;
}
