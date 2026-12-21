#include "volume_hud.h"
#include "ui.h"
#include "app/app.h"
#include "dock/dock.h"
#include "core/common.h"

static struct {
    Canvas  cv;
    HWND    hwnd;
    float   level, alpha, hold, fade, scale;
    int     x, y, w, h;
    bool    visible;
} V;

static bool hud_window(void)
{
    if (V.hwnd) return true;
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.hInstance = app.inst;
    wc.lpfnWndProc = DefWindowProcW;
    wc.lpszClassName = L"LiteDockVolumeHud";
    RegisterClassExW(&wc);
    V.hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW |
                             WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"LiteDockVolumeHud", APP_NAME,
                             WS_POPUP, 0, 0, 1, 1, NULL, NULL, app.inst, NULL);
    return V.hwnd != NULL;
}

static void hud_place(float scale)
{
    RECT rect = {0};
    if (GetWindowRect(dock_hwnd(), &rect) && !IsRectEmpty(&rect)) {
        V.x = rect.left + (rect.right - rect.left) / 2 - V.w / 2;
        V.y = rect.top - V.h - 8 * scale;
    } else {
        MONITORINFO mon = {.cbSize = sizeof mon};
        GetMonitorInfoW(MonitorFromPoint((POINT){GetSystemMetrics(SM_CXSCREEN) / 2,
                                          GetSystemMetrics(SM_CYSCREEN) / 2}, MONITOR_DEFAULTTONEAREST), &mon);
        V.x = (mon.rcMonitor.left + mon.rcMonitor.right) / 2 - V.w / 2;
        V.y = mon.rcMonitor.top + 24;
    }
    SetWindowPos(V.hwnd, HWND_TOPMOST, V.x, V.y, V.w, V.h, SWP_NOACTIVATE);
}

static void hud_draw(void)
{
    Canvas *c = &V.cv;
    canvas_clear(c);
    float s = V.scale, pad = 6 * s;
    canvas_rrect(c, pad, pad, (float)V.w - 2 * pad, (float)V.h - 2 * pad,
                 (V.h - 2 * pad) / 2, col4(.13f, .13f, .15f, .96f), col4(0, 0, 0, 0), 0);
    float cy = pad + (V.h - 2 * pad) / 2;
    ui_draw_glyph(c, GL_VOLUME, pad + 18 * s, cy, (int)lroundf(14 * s), col4(1, 1, 1, .9f));
    float bar_x = pad + 30 * s, bar_w = (float)V.w - 2 * pad - 96 * s, bar_h = 6 * s;
    canvas_rrect(c, bar_x, cy - bar_h / 2, bar_w, bar_h, bar_h / 2,
                 col4(1, 1, 1, .18f), col4(0, 0, 0, 0), 0);
    canvas_rrect(c, bar_x, cy - bar_h / 2, bar_w * V.level, bar_h, bar_h / 2,
                 col4(1, 1, 1, .85f), col4(0, 0, 0, 0), 0);
    wchar_t text[8];
    swprintf(text, 8, L"%d", (int)lroundf(V.level * 100));
    ui_draw_text(c, text, (float)V.w - pad - 8 * s, cy, (int)lroundf(11 * s), FW_NORMAL,
                col4(1, 1, 1, .75f), UI_RIGHT, 0.f);
    canvas_present_alpha(c, V.hwnd, V.x, V.y, (int)(V.alpha * 255));
}

void volume_hud_show(float level, bool mute)
{
    if (!hud_window()) return;
    float scale = (float)win_dpi(NULL) / 96.f;
    V.scale = scale;
    V.w = (int)lroundf(220 * scale);
    V.h = (int)lroundf(34 * scale);
    V.level = mute ? 0.f : fminf(1.f, fmaxf(0.f, level));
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