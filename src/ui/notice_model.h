#ifndef LITEDOCK_NOTICE_MODEL_H
#define LITEDOCK_NOTICE_MODEL_H
#include <stdint.h>
#include <stdbool.h>

typedef struct NoticePose { float opacity, shift; } NoticePose;

static inline NoticePose notice_pose(float time, bool closing)
{
    float t = time < 0.f ? 0.f : time > 1.f ? 1.f : time;
    float inv = 1.f - t;
    float opacity = closing ? 1.f - t*t : 1.f - inv*inv*inv;
    return (NoticePose){opacity, 1.f - opacity};
}

static inline uint32_t notice_new_volumes(uint32_t already_seen, uint32_t arrived, bool remote)
{
    return remote ? 0u : (arrived & ~already_seen & UINT32_C(0x03ffffff));
}
#endif
