#include "volume_hud.h"
#include "ui.h"
#include "popup.h"
#include "flags.h"
#include "app/app.h"
#include "dock/dock.h"
#include "core/common.h"
#include "core/motion.h"
#include "core/platform.h"
#include "system/media.h"
#include <math.h>
#include <wchar.h>

enum { HUD_LEVEL, HUD_LAYOUT, HUD_MESSAGE, HUD_MEDIA };
enum { HUD_MARGIN = 30, HUD_WIDTH = 300, HUD_HEIGHT = 52, HUD_GLASS_MS = 400 };

static struct {
    Canvas  cv, zoomed;
    Image   surface;
    Glass   glass;
    RECT    captured;
    HWND    hwnd;
    float   level, presence, velocity, hold, scale;
    int     x, y, w, h, kind, style;
    bool    visible, dirty, dark;
    const wchar_t *glyph, *action;
    wchar_t country[4], title[200], detail[120];
} V;

static void hud_place(float scale)
{
    MONITORINFO mon = {.cbSize = sizeof mon};
    GetMonitorInfoW(MonitorFromWindow(dock_hwnd(), MONITOR_DEFAULTTOPRIMARY), &mon);
    RECT shelf;
    bool above = dock_bottom_shelf(&shelf);
    int center = above ? (shelf.left + shelf.right) / 2 : (mon.rcWork.left + mon.rcWork.right) / 2;
    int bottom = above ? shelf.top : mon.rcWork.bottom;
    V.x = center - V.w / 2;
    V.y = bottom - V.h + (int)lroundf((HUD_MARGIN - 10) * scale);
    SetWindowPos(V.hwnd, HWND_TOPMOST, V.x, V.y, V.w, V.h, SWP_NOACTIVATE);
}

static int hud_style(void)
{
    return app_surface_style(appearance_popup_style(false, app.cfg.style, app.cfg.mb_style));
}

static void hud_capture(void)
{
    int style = hud_style();
    RECT rc = { V.x, V.y, V.x + V.w, V.y + V.h };
    bool kept = V.visible && V.glass.clean && EqualRect(&rc, &V.captured) &&
                !glass_due(&V.glass, HUD_GLASS_MS, GetTickCount64());
    if (style == STYLE_SOLID || kept) return;
    HWND exclude[16];
    int n = app_windows(exclude, (int)ARRAYSIZE(exclude) - 1);
    exclude[n++] = V.hwnd;
    int blur = (int)lroundf(appearance_blur(SURFACE_POPUP, style, app.cfg.blur) * V.scale);
    if (glass_capture_reduced(&V.glass, rc, blur, exclude, n, 2) || !V.glass.clean) image_free(&V.surface);
    V.captured = rc;
}

static void draw_level(Canvas *c, const UiTheme *theme, float x, float w, float cy, float s)
{
    ui_draw_glyph(c, V.glyph, x + 28 * s, cy, (int)lroundf(22 * s), theme->text);
    float bar_x = x + 52 * s, bar_w = w - 116 * s, bar_h = 10 * s;
    canvas_rrect(c, bar_x, cy - bar_h / 2, bar_w, bar_h, bar_h / 2,
                 theme->track, (Rgba){0.f, 0.f, 0.f, 0.f}, 0);
    if (V.level > 0.f)
        canvas_rrect(c, bar_x, cy - bar_h / 2, fmaxf(bar_h, bar_w * V.level), bar_h, bar_h / 2,
                     theme->accent, (Rgba){0.f, 0.f, 0.f, 0.f}, 0);
    wchar_t text[8];
    swprintf(text, 8, L"%d", (int)lroundf(V.level * 100));
    ui_draw_text(c, text, x + w - 20 * s, cy, (int)lroundf(17 * s), FW_SEMIBOLD,
                 theme->text, UI_RIGHT, 0.f);
}

static void draw_message(Canvas *c, const UiTheme *theme, float x, float w, float cy, float s)
{
    ui_draw_glyph(c, V.glyph, x + 28 * s, cy, (int)lroundf(20 * s), theme->text);
    float left = x + 52 * s, room = w - 72 * s;
    if (V.detail[0]) {
        ui_draw_text(c, V.title, left, cy - 9 * s, (int)lroundf(14 * s), FW_SEMIBOLD, theme->text, UI_LEFT, room);
        ui_draw_text(c, V.detail, left, cy + 10 * s, (int)lroundf(12 * s), FW_NORMAL, theme->text2, UI_LEFT, room);
    } else
        ui_draw_text(c, V.title, left, cy, (int)lroundf(16 * s), FW_SEMIBOLD, theme->text, UI_LEFT, room);
}

static CanvasBox hud_box(float zoom)
{
    float w = HUD_WIDTH * V.scale * zoom, h = HUD_HEIGHT * V.scale * zoom;
    return (CanvasBox){ ((float)V.w - w) * 0.5f, ((float)V.h - h) * 0.5f, w, h };
}

static bool hud_surface(const CanvasBox *box)
{
    int style = hud_style();
    size_t bytes = (size_t)V.w * (size_t)V.h * sizeof *V.cv.px;
    if (V.surface.px && V.surface.w == V.w && V.surface.h == V.h && V.style == style && V.dark == app.dark) {
        GdiFlush();
        memcpy(V.cv.px, V.surface.px, bytes);
        return true;
    }
    canvas_clear(&V.cv);
    ui_panel_styled(&V.cv, &V.glass, V.x, V.y, box->x, box->y, box->w, box->h, box->h / 2, V.scale, style);
    image_free(&V.surface);
    if (!image_alloc(&V.surface, V.w, V.h)) return false;
    GdiFlush();
    memcpy(V.surface.px, V.cv.px, bytes);
    V.style = style;
    V.dark = app.dark;
    return true;
}

static void hud_render(void)
{
    Canvas *c = &V.cv;
    CanvasBox box = hud_box(1.f);
    float s = V.scale, x = box.x, w = box.w, cy = box.y + box.h / 2;
    UiTheme theme;
    ui_theme(&theme, app.dark);
    hud_surface(&box);
    if (V.kind == HUD_LAYOUT) {
        flag_draw(c, V.country, x + 14 * s, cy - 20 * s, 60 * s, 40 * s, theme.text);
        ui_draw_text(c, V.title, x + 88 * s, cy, (int)lroundf(16 * s), FW_SEMIBOLD,
                     theme.text, UI_LEFT, w - 108 * s);
    } else if (V.kind == HUD_LEVEL) draw_level(c, &theme, x, w, cy, s);
    else draw_message(c, &theme, x, w, cy, s);
    V.dirty = false;
}

static void hud_draw(void)
{
    if (V.dirty) hud_render();
    float presence = clampf(V.presence, 0.f, 1.f);
    CanvasBox box = hud_box(system_reduces_motion() ? 1.f : 0.86f + 0.14f * V.presence), rest = hud_box(1.f);
    bool scaled = box.w != rest.w && canvas_morph(&V.zoomed, &V.cv, &V.surface, box, rest.x, rest.y, 0.f,
                                                  rest.h / 2, presence);
    if (!scaled) canvas_free(&V.zoomed);
    canvas_present_alpha(scaled ? &V.zoomed : &V.cv, V.hwnd, V.x, V.y, (int)lroundf(presence * 255));
}

static void hud_present(void)
{
    if (!V.hwnd && !(V.hwnd = win_overlay(L"DockVolumeHud", 0))) return;
    float scale = (float)win_dpi(NULL) / 96.f;
    V.scale = scale;
    V.w = (int)lroundf((HUD_WIDTH + 2 * HUD_MARGIN) * scale);
    V.h = (int)lroundf((HUD_HEIGHT + 2 * HUD_MARGIN) * scale);
    V.hold = 1.4f;
    V.dirty = true;
    hud_place(scale);
    if (!canvas_resize(&V.cv, V.w, V.h)) return;
    hud_capture();
    if (!V.visible) {
        V.presence = V.velocity = 0.f;
        V.visible = true;
        hud_draw();
        ShowWindow(V.hwnd, SW_SHOWNOACTIVATE);
    }
    app_wake();
}

static void show_level(const wchar_t *glyph, float level)
{
    V.kind = HUD_LEVEL;
    V.glyph = glyph;
    V.level = fminf(1.f, fmaxf(0.f, level));
    hud_present();
}

void volume_hud_show(float level, bool mute)
{
    show_level(mute ? GL_MUTE : GL_VOLUME, mute ? 0.f : level);
}

void volume_hud_show_brightness(float level)
{
    show_level(GL_SUN, level);
}

void volume_hud_show_layout(const wchar_t *country, const wchar_t *name)
{
    V.kind = HUD_LAYOUT;
    wcsncpy(V.country, country, ARRAYSIZE(V.country) - 1);
    wcsncpy(V.title, name, ARRAYSIZE(V.title) - 1);
    hud_present();
}

void volume_hud_show_message(const wchar_t *glyph, const wchar_t *title)
{
    V.kind = HUD_MESSAGE;
    V.glyph = glyph;
    wcsncpy(V.title, title, ARRAYSIZE(V.title) - 1);
    V.detail[0] = 0;
    hud_present();
}

static bool read_track(const MediaState *state)
{
    bool known = state->ready && state->title[0];
    const wchar_t *title = known ? state->title : V.action;
    const wchar_t *detail = known ? state->artist : L"";
    if (!wcscmp(V.title, title) && !wcscmp(V.detail, detail)) return false;
    wcsncpy(V.title, title, ARRAYSIZE(V.title) - 1);
    wcsncpy(V.detail, detail, ARRAYSIZE(V.detail) - 1);
    return true;
}

static MediaState media_read;

void volume_hud_show_media(DWORD key)
{
    media_state(&media_read);
    V.kind = HUD_MEDIA;
    if (key == VK_MEDIA_NEXT_TRACK) {
        V.glyph = GL_NEXT;
        V.action = L"Next track";
    } else if (key == VK_MEDIA_PREV_TRACK) {
        V.glyph = GL_PREV;
        V.action = L"Previous track";
    } else {
        bool pausing = key == VK_MEDIA_STOP || (media_read.ready && media_read.playing);
        V.glyph = pausing ? GL_PAUSE : GL_PLAY;
        V.action = pausing ? L"Pause" : L"Play";
    }
    read_track(&media_read);
    hud_present();
}

void volume_hud_frame(float dt)
{
    if (!V.hwnd || !V.visible) return;
    if (V.hold > 0.f) V.hold -= dt;
    bool leaving = V.hold <= 0.f;
    bool elastic = !leaving && !system_reduces_motion() && app.cfg.easing != EASE_SMOOTH;
    bool moving = motion_spring_preset(&V.presence, &V.velocity, leaving ? 0.f : 1.f, dt,
                                       popup_anim_seconds(), elastic ? MOTION_ELASTIC : MOTION_UI, 0.004f);
    if (leaving && !moving) {
        ShowWindow(V.hwnd, SW_HIDE);
        V.visible = false;
        V.hold = 0.f;
        canvas_free(&V.cv);
        canvas_free(&V.zoomed);
        image_free(&V.surface);
        glass_free(&V.glass);
        return;
    }
    if (V.kind == HUD_MEDIA) {
        media_state(&media_read);
        if (read_track(&media_read)) V.dirty = true;
    }
    if (moving || V.dirty) hud_draw();
}

bool volume_hud_busy(void) { return V.visible; }
