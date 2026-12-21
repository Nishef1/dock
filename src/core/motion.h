#ifndef LITEDOCK_MOTION_H
#define LITEDOCK_MOTION_H

#include <math.h>
#include <stdbool.h>
#include <stdint.h>

static inline bool motion_spring(float *value, float *velocity, float target, float dt,
                                 float frequency, float damping, float tolerance)
{
    float distance = *value - target;
    float next, speed;
    if (damping >= 1.f) {
        float slope = *velocity + frequency * distance;
        float decay = expf(-frequency * dt);
        next = (distance + slope * dt) * decay;
        speed = (slope - frequency * (distance + slope * dt)) * decay;
    } else {
        float decay_rate = damping * frequency;
        float wave = frequency * sqrtf(1.f - damping*damping);
        float cosine = cosf(wave * dt), sine = sinf(wave * dt);
        float slope = (*velocity + decay_rate * distance) / wave;
        float decay = expf(-decay_rate * dt);
        next = (distance * cosine + slope * sine) * decay;
        speed = wave * (-distance * sine + slope * cosine) * decay - decay_rate * next;
    }
    if (fabsf(next) <= tolerance && fabsf(speed) <= tolerance * frequency) {
        *value = target;
        *velocity = 0.f;
        return false;
    }
    *value = target + next;
    *velocity = speed;
    return true;
}

static inline float motion_panel_progress(float time)
{
    if (time <= 0.f) return 0.f;
    if (time >= 1.f) return 1.f;
    return (1.f - (1.f + 8.f * time) * expf(-8.f * time)) / (1.f - 9.f * expf(-8.f));
}

static inline float motion_panel_close_step(float progress, float dt, float seconds)
{
    if (seconds <= 0.f) return 1.f;
    float max_step = fmaxf(0.025f, seconds / 6.f);
    return fminf(1.f, progress + fminf(max_step, fmaxf(0.f, dt)) / seconds);
}

static inline float motion_panel_close_alpha(float progress)
{
    float left = 1.f - progress;
    return left * left * (1.f + 0.5f * progress);
}

static inline float motion_panel_close_travel(float progress)
{
    return 1.f - motion_panel_close_alpha(progress);
}

static inline bool motion_tick_due(uint64_t now, unsigned interval, uint64_t *deadline)
{
    if (!interval) { *deadline = 0; return false; }
    if (!*deadline) { *deadline = now+interval; return false; }
    if (now < *deadline) return false;
    *deadline = now+interval;
    return true;
}

#endif
