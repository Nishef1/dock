#ifndef DOCK_NOTICE_MODEL_H
#define DOCK_NOTICE_MODEL_H
#include <stdint.h>
#include <stdbool.h>
#include <math.h>
#include <string.h>
#include "core/motion.h"

typedef struct NoticePose { float opacity, shift; } NoticePose;
typedef struct NoticePoint { int x, y; } NoticePoint;
typedef struct NoticeRect { int left, top, right, bottom; } NoticeRect;

enum {
    NOTICE_TOP_RIGHT, NOTICE_TOP_LEFT, NOTICE_TOP_CENTER,
    NOTICE_BOTTOM_RIGHT, NOTICE_BOTTOM_LEFT, NOTICE_BOTTOM_CENTER
};
enum { NOTICE_FROM_EDGE, NOTICE_FROM_TOP, NOTICE_FROM_BOTTOM, NOTICE_FROM_LEFT, NOTICE_FROM_RIGHT };

static inline NoticePoint notice_origin(NoticeRect area, int width, int height, int margin, int position)
{
    bool left = position == NOTICE_TOP_LEFT || position == NOTICE_BOTTOM_LEFT;
    bool center = position == NOTICE_TOP_CENTER || position == NOTICE_BOTTOM_CENTER;
    bool bottom = position >= NOTICE_BOTTOM_RIGHT && position <= NOTICE_BOTTOM_CENTER;
    int x = left ? area.left + margin : center ? area.left + (area.right - area.left - width) / 2
                                                   : area.right - width - margin;
    int y = bottom ? area.bottom - height - margin : area.top + margin;
    return (NoticePoint){x, y};
}

static inline int notice_stack_y(int edge_y, int position, int offset)
{
    return edge_y + (position >= NOTICE_BOTTOM_RIGHT ? -offset : offset);
}

static inline NoticePoint notice_offset(int position, int direction)
{
    if (direction == NOTICE_FROM_EDGE) {
        switch (position) {
        case NOTICE_TOP_LEFT: case NOTICE_BOTTOM_LEFT: direction = NOTICE_FROM_LEFT; break;
        case NOTICE_TOP_CENTER: direction = NOTICE_FROM_TOP; break;
        case NOTICE_BOTTOM_CENTER: direction = NOTICE_FROM_BOTTOM; break;
        default: direction = NOTICE_FROM_RIGHT; break;
        }
    }
    switch (direction) {
    case NOTICE_FROM_TOP: return (NoticePoint){0, -1};
    case NOTICE_FROM_BOTTOM: return (NoticePoint){0, 1};
    case NOTICE_FROM_LEFT: return (NoticePoint){-1, 0};
    default: return (NoticePoint){1, 0};
    }
}

static inline NoticePose notice_pose(float time, bool closing, bool elastic)
{
    float t = time < 0.f ? 0.f : time > 1.f ? 1.f : time;
    float inv = 1.f - t;
    float opacity = closing ? 1.f - t*t : 1.f - inv*inv*inv;
    return (NoticePose){opacity, elastic && !closing ? 1.f - motion_panel_elastic(t) : 1.f - opacity};
}

static inline uint32_t notice_new_volumes(uint32_t already_seen, uint32_t arrived, bool remote)
{
    return remote ? 0u : (arrived & ~already_seen & UINT32_C(0x03ffffff));
}
static inline bool notice_new_id(const uint32_t *before, unsigned old_count, uint32_t id)
{
    for (unsigned i = 0; i < old_count; i++)
        if (before[i] == id) return false;
    return true;
}

static inline bool notice_new_ids(const uint32_t *before, unsigned old_count,
                                  const uint32_t *after, unsigned new_count)
{
    for (unsigned i = 0; i < new_count; i++)
        if (notice_new_id(before, old_count, after[i])) return true;
    return false;
}

static inline bool notice_should_banner(bool new_id, bool enabled, bool center_open, bool fullscreen)
{
    return new_id && enabled && !center_open && !fullscreen;
}

static inline bool notice_tag_has(const char *start, const char *end, const char *needle)
{
    const char *hit = strstr(start, needle);
    return hit && hit < end;
}

static inline bool notice_xml_has_actions(const char *xml)
{
    if (!xml) return false;
    if (strstr(xml, "<input") || strstr(xml, "scenario=\"incomingCall\"") ||
        strstr(xml, "scenario=\"alarm\"")) return true;
    for (const char *at = strstr(xml, "<action "); at; at = strstr(at + 1, "<action ")) {
        const char *end = strchr(at, '>');
        if (!end) return true;
        if (notice_tag_has(at, end, "placement=\"contextMenu\"")) continue;
        if (notice_tag_has(at, end, "activationType=\"system\"") &&
            notice_tag_has(at, end, "arguments=\"dismiss\"")) continue;
        if (notice_tag_has(at, end, "activationType=\"background\"") &&
            notice_tag_has(at, end, "arguments=\"3|")) continue;
        return true;
    }
    return false;
}

typedef struct NoticeAge { unsigned value; char unit; } NoticeAge;

static inline NoticeAge notice_age(uint64_t now, uint64_t time)
{
    uint64_t minutes = now > time ? (now - time) / UINT64_C(600000000) : 0;
    if (!time || !minutes) return (NoticeAge){0, time ? 'n' : 0};
    if (minutes < 60) return (NoticeAge){(unsigned)minutes, 'm'};
    if (minutes < 60 * 24) return (NoticeAge){(unsigned)(minutes / 60), 'h'};
    return (NoticeAge){(unsigned)(minutes / (60 * 24)), 'd'};
}

#define NOTICE_RING_SECONDS 1.4f
#define NOTICE_BADGE_SECONDS .42f

static inline float notice_badge_remaining(float ring)
{
    float left = 1.f - (1.f - ring) * NOTICE_RING_SECONDS / NOTICE_BADGE_SECONDS;
    return left > 0.f ? left : 0.f;
}

static inline float notice_bell_angle(float ring)
{
    if (ring <= 0.f || ring >= 1.f) return 0.f;
    return .42f * ring * ring * sinf((1.f - ring) * 6.2831853f * 4.f);
}

static inline float notice_badge_radius(float remaining)
{
    if (remaining >= 1.f) return 0.f;
    if (remaining <= 0.f) return 1.f;
    if (remaining < .6f) return 1.f + remaining * .65f;
    return 1.39f * (1.f - remaining) / .4f;
}
#endif
