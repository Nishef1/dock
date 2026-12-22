#include "volume_hud.h"
#include "ui.h"
#include "flags.h"
#include "app/app.h"
#include "dock/dock.h"
#include "core/common.h"
#include "core/platform.h"
#include <math.h>
#include <wchar.h>

static struct {
    Canvas  cv;
    HWND    hwnd;
    float   level, alpha, hold, scale;
    int     x, y, w, h;
    bool    visible, mute, layout;
    wchar_t country[4], name[96];
} V;

enum { HUD_SHADOW = 18 };

static void hud_place(float scale)
{
    MONITORINFO mon = {.cbSize = sizeof mon};
    GetMonitorInfoW(MonitorFromWindow(dock_hwnd(), MONITOR_DEFAULTTOPRIMARY), &mon);
    RECT shelf;
    bool above = dock_bottom_shelf(&shelf);
    int center = above ? (shelf.left + shelf.right) / 2 : (mon.rcWork.left + mon.rcWork.right) / 2;
    int bottom = above ? shelf.top : mon.rcWork.bottom;
    V.x = center - V.w / 2;
    V.y = bottom - V.h + (int)lroundf((HUD_SHADOW - 10) * scale);
    SetWindowPos(V.hwnd, HWND_TOPMOST, V.x, V.y, V.w, V.h, SWP_NOACTIVATE);
}

static void draw_level(Canvas *c, const UiTheme *theme, float pad, float w, float cy)
{
    float s = V.scale;
    ui_draw_glyph(c, V.mute ? GL_MUTE : GL_VOLUME, pad + 28 * s, cy, (int)lroundf(22 * s), theme->text);
    float bar_x = pad + 52 * s, bar_w = w - 116 * s, bar_h = 10 * s;
    canvas_rrect(c, bar_x, cy - bar_h / 2, bar_w, bar_h, bar_h / 2,
                 theme->track, (Rgba){0.f, 0.f, 0.f, 0.f}, 0);
    if (V.level > 0.f)
        canvas_rrect(c, bar_x, cy - bar_h / 2, fmaxf(bar_h, bar_w * V.level), bar_h, bar_h / 2,
                     theme->accent, (Rgba){0.f, 0.f, 0.f, 0.f}, 0);
    wchar_t text[8];
    swprintf(text, 8, L"%d", (int)lroundf(V.level * 100));
    ui_draw_text(c, text, pad + w - 20 * s, cy, (int)lroundf(17 * s), FW_SEMIBOLD,
                 theme->text, UI_RIGHT, 0.f);
}

static void hud_draw(void)
{
    Canvas *c = &V.cv;
    canvas_clear(c);
    float s = V.scale, pad = HUD_SHADOW * s, w = (float)V.w - 2 * pad, h = (float)V.h - 2 * pad;
    float cy = pad + h / 2;
    UiTheme theme;
    ui_theme(&theme, app.dark);
    canvas_rrect_shadow(c, pad, pad, w, h, h / 2, 12 * s, 4 * s, 0.45f);
    Rgba fill = app.dark ? (Rgba){0.11f, 0.11f, 0.13f, 0.98f} : (Rgba){0.98f, 0.98f, 0.99f, 0.98f};
    canvas_rrect(c, pad, pad, w, h, h / 2, fill, theme.sep, fmaxf(1.f, s));
    if (V.layout) {
        flag_draw(c, V.country, pad + 14 * s, cy - 20 * s, 60 * s, 40 * s, theme.text);
        ui_draw_text(c, V.name, pad + 88 * s, cy, (int)lroundf(16 * s), FW_SEMIBOLD,
                     theme.text, UI_LEFT, w - 108 * s);
    } else draw_level(c, &theme, pad, w, cy);
    canvas_present_alpha(c, V.hwnd, V.x, V.y, (int)(V.alpha * 255));
}

static void hud_present(void)
{
    if (!V.hwnd && !(V.hwnd = win_overlay(L"LiteDockVolumeHud"))) return;
    float scale = (float)win_dpi(NULL) / 96.f;
    V.scale = scale;
    V.w = (int)lroundf((300 + 2 * HUD_SHADOW) * scale);
    V.h = (int)lroundf((52 + 2 * HUD_SHADOW) * scale);
    V.hold = 1.4f;
    hud_place(scale);
    if (!canvas_resize(&V.cv, V.w, V.h)) return;
    if (!V.visible) {
        V.alpha = 0.f;
        ShowWindow(V.hwnd, SW_SHOWNOACTIVATE);
        V.visible = true;
    }
    hud_draw();
}

void volume_hud_show(float level, bool mute)
{
    V.layout = false;
    V.mute = mute;
    V.level = mute ? 0.f : fminf(1.f, fmaxf(0.f, level));
    hud_present();
}

void volume_hud_show_layout(const wchar_t *country, const wchar_t *name)
{
    V.layout = true;
    wcsncpy(V.country, country, ARRAYSIZE(V.country) - 1);
    wcsncpy(V.name, name, ARRAYSIZE(V.name) - 1);
    hud_present();
}

void volume_hud_frame(float dt)
{
    if (!V.hwnd || !V.visible) return;
    if (V.hold > 0.f) {
        V.hold -= dt;
        V.alpha = fminf(1.f, V.alpha + dt * 4.f);
    } else {
        V.alpha = fmaxf(0.f, V.alpha - dt * 2.2f);
    }
    hud_draw();
    if (V.alpha <= 0.f) {
        ShowWindow(V.hwnd, SW_HIDE);
        V.visible = false;
        V.hold = 0.f;
    }
}

bool volume_hud_busy(void) { return V.visible; }