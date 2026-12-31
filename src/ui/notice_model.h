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
static inline bool notice_is_digit_w(wchar_t c, wchar_t *ascii)
{
    if (c >= L'0' && c <= L'9') { *ascii = c; return true; }
    if (c >= 0x06F0 && c <= 0x06F9) { *ascii = (wchar_t)(L'0' + (c - 0x06F0)); return true; }
    if (c >= 0x0660 && c <= 0x0669) { *ascii = (wchar_t)(L'0' + (c - 0x0660)); return true; }
    return false;
}

static inline bool notice_has_otp_cue(const wchar_t *text)
{
    static const wchar_t *const cues[] = {
        L"code", L"otp", L"verify", L"verification", L"passcode", L"pin", L"token",
        L"auth", L"login", L"sign-in", L"signin", L"2fa",
        L"\x06A9\x062F", L"\x0643\x062F", L"\x062A\x0627\x06CC\x06CC\x062F", L"\x062A\x0623\x06CC\x06CC\x062F",
        L"\x0631\x0645\x0632", L"\x0648\x0631\x0648\x062F"
    };
    for (size_t k = 0; k < sizeof cues / sizeof cues[0]; k++) {
        size_t len = wcslen(cues[k]);
        for (const wchar_t *p = text; *p; p++) {
            size_t i = 0;
            while (i < len && p[i]) {
                wchar_t a = p[i], b = cues[k][i];
                if (a >= L'A' && a <= L'Z') a = (wchar_t)(a + 32);
                if (a != b) break;
                i++;
            }
            if (i == len) return true;
        }
    }
    return false;
}

static inline bool notice_find_otp(const wchar_t *title, const wchar_t *body, wchar_t out[12])
{
    if (out) out[0] = 0;
    const wchar_t *parts[2] = { title ? title : L"", body ? body : L"" };
    if (!notice_has_otp_cue(parts[0]) && !notice_has_otp_cue(parts[1])) return false;
    for (int s = 0; s < 2; s++) {
        const wchar_t *p = parts[s];
        while (*p) {
            wchar_t d = 0;
            if (!notice_is_digit_w(*p, &d)) { p++; continue; }
            if (p > parts[s] && (p[-1] == L'$' || p[-1] == L'+' || p[-1] == L',' || p[-1] == L'.')) {
                while (*p && notice_is_digit_w(*p, &d)) p++;
                continue;
            }
            wchar_t buf[16];
            int n = 0;
            while (p[n] && notice_is_digit_w(p[n], &d)) {
                if (n < 15) buf[n] = d;
                n++;
            }
            buf[n < 15 ? n : 15] = 0;
            bool after_bad = p[n] == L'$' || p[n] == L'%' || p[n] == L':' || p[n] == L'/' ||
                             (p[n] == L'.' && notice_is_digit_w(p[n + 1], &d));
            bool before_bad = p > parts[s] && (p[-1] == L':' || p[-1] == L'/' ||
                              ((p[-1] >= L'A' && p[-1] <= L'Z') || (p[-1] >= L'a' && p[-1] <= L'z')));
            bool after_alpha = p[n] && ((p[n] >= L'A' && p[n] <= L'Z') || (p[n] >= L'a' && p[n] <= L'z'));
            if (n >= 4 && n <= 8 && !after_bad && !before_bad && !after_alpha) {
                if (out) { memcpy(out, buf, (size_t)(n + 1) * sizeof(wchar_t)); }
                return true;
            }
            p += n;
        }
    }
    return false;
}

#endif
