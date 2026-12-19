#ifndef DOCK_SOUND_MOTION_H
#define DOCK_SOUND_MOTION_H
#include <math.h>
#include <stdbool.h>

static inline float sound_motion(float shown, float level, float seconds, bool direct)
{
    if (direct || seconds >= 0.2f || fabsf(level - shown) < 0.004f) return level;
    return shown + (level - shown) * (1.f - expf(-30.f * fmaxf(0.f, seconds)));
}
static inline float sound_wave_alpha(float level, int wave)
{
    return fminf(1.f, fmaxf(0.f, level * 4.f - (float)wave));
}

#endif
