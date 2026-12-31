#ifndef DOCK_SOUND_MOTION_H
#define DOCK_SOUND_MOTION_H
#include <math.h>
#include <stdbool.h>

static inline float motion_approach(float shown, float level, float seconds, float rate)
{
    if (fabsf(level - shown) < 0.004f) return level;
    return shown + (level - shown) * (1.f - expf(-rate * fmaxf(0.f, seconds)));
}

static inline float sound_motion(float shown, float level, float seconds, bool direct)
{
    return direct || seconds >= 0.2f ? level : motion_approach(shown, level, seconds, 30.f);
}

static inline float sound_wave_alpha(float level, int wave)
{
    return fminf(1.f, fmaxf(0.f, level * 4.f - (float)wave));
}

#endif
