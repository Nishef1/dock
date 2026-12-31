#ifndef DOCK_MOTION_H
#define DOCK_MOTION_H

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

typedef struct MotionPreset { float rate, damping; } MotionPreset;

static const MotionPreset MOTION_UI = { 8.f, 1.f };
static const MotionPreset MOTION_ELASTIC = { 5.65486678f, 0.62f };
static const MotionPreset MOTION_MOMENTUM = { 6.5f, 0.8f };

#define MOTION_RUBBER 0.55f

static inline bool motion_spring_preset(float *value, float *velocity, float target, float dt,
                                        float duration, MotionPreset preset, float tolerance)
{
    return motion_spring(value, velocity, target, dt, preset.rate / fmaxf(0.01f, duration),
                         preset.damping, tolerance);
}

static inline float motion_rubber_band(float value, float low, float high, float dimension)
{
    if (value >= low && value <= high) return value;
    float edge = value < low ? low : high;
    float distance = fabsf(value - edge) * MOTION_RUBBER;
    if (dimension <= 0.f) return edge;
    float pulled = distance * dimension / (dimension + distance);
    return value < low ? edge - pulled : edge + pulled;
}

static inline float motion_project(float current, float velocity, float deceleration)
{
    if (deceleration <= 0.f) return current;
    deceleration = fminf(deceleration, 0.999f);
    return current + velocity / 1000.f * deceleration / (1.f - deceleration);
}

typedef struct MotionElastic { float raw, velocity; } MotionElastic;

static inline float motion_elastic_push(MotionElastic *elastic, float target, float limit)
{
    float clamped = fminf(fmaxf(target, 0.f), fmaxf(limit, 0.f));
    float excess = target - clamped;
    elastic->raw = excess == 0.f || elastic->raw * excess < 0.f ? excess : elastic->raw + excess;
    elastic->velocity = 0.f;
    return clamped;
}

static inline float motion_elastic_offset(const MotionElastic *elastic, float dimension)
{
    return motion_rubber_band(elastic->raw, 0.f, 0.f, dimension);
}

static inline bool motion_elastic_settle(MotionElastic *elastic, float dt)
{
    if (elastic->raw == 0.f && elastic->velocity == 0.f) return false;
    return motion_spring(&elastic->raw, &elastic->velocity, 0.f, dt, 20.f, 1.f, 0.5f);
}

static inline float motion_glide(float progress, float ramp)
{
    float peak = 1.f / (1.f - ramp);
    if (progress <= 0.f) return 0.f;
    if (progress >= 1.f) return 1.f;
    if (progress < ramp) return peak * progress * progress / (2.f * ramp);
    if (progress > 1.f - ramp) return 1.f - peak * (1.f - progress) * (1.f - progress) / (2.f * ramp);
    return peak * (progress - ramp * 0.5f);
}

static inline float motion_panel_elastic(float time)
{
    if (time <= 0.f) return 0.f;
    if (time >= 1.f) return 1.f;
    float end = 1.f - expf(-5.f) * cosf(9.f);
    return (1.f - expf(-5.f * time) * cosf(9.f * time)) / end;
}

#define MOTION_MENU_SECONDS   0.42f
#define MOTION_MENU_FREQUENCY 18.f
#define MOTION_MENU_DAMPING   0.8f
#define MOTION_MENU_STAGGER   0.02f
#define MOTION_MENU_CLOSE_SECONDS   0.4f
#define MOTION_MENU_CLOSE_FREQUENCY 17.f

static inline float motion_spring_at(float seconds, float frequency, float damping)
{
    float value = 0.f, velocity = 0.f;
    if (seconds > 0.f) motion_spring(&value, &velocity, 1.f, seconds, frequency, damping, 0.f);
    return value;
}

static inline float motion_menu_close(float progress)
{
    float seconds = fminf(1.f, fmaxf(0.f, progress)) * MOTION_MENU_CLOSE_SECONDS;
    return motion_spring_at(seconds, MOTION_MENU_CLOSE_FREQUENCY, 1.f) /
           motion_spring_at(MOTION_MENU_CLOSE_SECONDS, MOTION_MENU_CLOSE_FREQUENCY, 1.f);
}

static inline float motion_slice(float at, float extent, float source, float corner)
{
    float edge = fminf(corner, extent * 0.5f);
    float scale = edge > 0.f ? corner / edge : 1.f;
    if (at < edge) return at * scale;
    if (at > extent - edge) return source - (extent - at) * scale;
    float span = extent - 2.f * edge;
    return corner + (at - edge) * (span > 0.f ? (source - 2.f * corner) / span : 0.f);
}

static inline float motion_fade_resume(float opacity)
{
    float low = 0.f, high = 1.f;
    for (int i = 0; i < 20; i++) {
        float middle = (low + high) * 0.5f;
        if (middle * middle * (3.f - 2.f * middle) < opacity) low = middle;
        else high = middle;
    }
    return (low + high) * 0.5f;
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

#define MOTION_PAGE_STRETCH 2.4f
#define MOTION_PAGE_TRAVEL  44.f

static inline float motion_page_leave(float progress)
{
    float left = 1.f - fminf(1.f, fmaxf(0.f, progress / 0.5f));
    return left * left * (3.f - 2.f * left);
}

static inline float motion_page_enter(float progress)
{
    float shown = fminf(1.f, fmaxf(0.f, (progress - 0.3f) / 0.7f));
    return shown * shown * (3.f - 2.f * shown);
}

#define MOTION_POOF_SECONDS 0.42f
#define MOTION_POOF_PUFFS   9

typedef struct MotionPuff { float x, y, radius, alpha; } MotionPuff;

static inline MotionPuff motion_poof(int index, float seconds)
{
    float time = fminf(1.f, fmaxf(0.f, seconds / MOTION_POOF_SECONDS)), left = 1.f - time;
    float spread = 1.f - left * left * left, turn = (float)index * 2.39996323f;
    float reach = (index ? 0.20f + 0.05f * (float)(index % 3) : 0.f) * (0.55f + 0.9f * spread);
    return (MotionPuff){ cosf(turn) * reach, sinf(turn) * reach,
                         (index ? 0.17f : 0.24f) * (0.75f + 0.55f * spread), left * left * 0.85f };
}

static inline double motion_frame_due(double due, double now, double period)
{
    double next = due + period;
    return next < now - period || next > now + period ? now + period : next;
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
