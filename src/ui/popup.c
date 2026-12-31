#include "popup.h"
#include "render/glass_geometry.h"
#include "menu_geometry.h"
#include "app/app.h"
#include "core/platform.h"
#include "core/motion.h"
#include "shell/shell.h"
#include <windowsx.h>
#include <dwmapi.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

#define MAX_STACK 8
#define WM_POPUP_DIRTY (WM_APP + 41)
#define TIMER_POPUP_GLASS 552

#define MAX_FADE 12

typedef struct PopupFade {
    HWND h;
    Canvas canvas;
    int from, last_alpha, x, y, drift_x, drift_y, last_x, last_y;
    float seconds, progress;
    Canvas zoomed;
    bool shrinks;
    CanvasBox rest, back;
    Image surface;
    POINTFLOAT margin;
    float radius, trim;
    RECT home;
    LARGE_INTEGER last_tick;
    unsigned frames;
    bool finished;
} PopupFade;

static PopupFade g_fade[MAX_FADE];
static int g_nfade;
static struct { HWND window; int center; ULONGLONG when; } g_handoff;

static void capture(Popup *p);

static Popup *g_stack[MAX_STACK];
static int g_depth;
static PVOID volatile g_notify;
static HWND g_return_window;
static bool g_registered;

bool popup_any_open(void) { return g_depth > 0; }

bool popup_covers(HWND window)
{
    RECT bounds;
    if (!g_depth || !window || !GetWindowRect(window, &bounds)) return false;
    for (int i = g_depth - 1; i >= 0; i--) {
        const Popup *p = g_stack[i];
        if (p->place == POP_FULLSCREEN && p->painted && p->shown_alpha == 255 &&
            bounds.left >= p->x && bounds.top >= p->y && bounds.right <= p->x + p->cw &&
            bounds.bottom <= p->y + p->ch) return true;
    }
    return false;
}

void popup_invalidate(void)
{
    HWND h = (HWND)InterlockedCompareExchangePointer(&g_notify, NULL, NULL);
    if (h) PostMessageW(h, WM_POPUP_DIRTY, 0, 0);
}

void popup_recapture(Popup *p)
{
    if (p && p->hwnd && !p->plain && p->surface_style != STYLE_SOLID)
        SetTimer(p->hwnd, TIMER_POPUP_GLASS, 40, NULL);
}

static unsigned g_appearance_version;

void popup_appearance_changed(void)
{
    g_appearance_version++;
    popup_invalidate();
}

static int popup_style(const Popup *p)
{
    return app_surface_style(appearance_popup_style(p->menubar_surface, app.cfg.style, app.cfg.mb_style));
}

static Popup *find(HWND h)
{
    for (int i = 0; i < g_depth; i++)
        if (g_stack[i]->hwnd == h) return g_stack[i];
    return NULL;
}

void popup_cancel_all(void)
{
    for (int i = 0; i < g_depth; i++) g_stack[i]->done = true;
}

static LRESULT CALLBACK popup_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    Popup *p = find(h);
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return (p && p->no_activate) ? MA_NOACTIVATE : MA_ACTIVATE;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE && p && !find((HWND)lp)) popup_cancel_all();
        return 0;
    case WM_TIMER:
        if (wp != TIMER_POPUP_GLASS) break;
        if (!p || p->done) { KillTimer(h, wp); return 0; }
        if (p->resizing || p->ui.down || p->t < 1.f || p->trans_from.px || g_stack[g_depth - 1] != p) return 0;
        KillTimer(h, wp);
        if (!p->plain && popup_style(p) == STYLE_SOLID) return 0;
        image_free(&p->glass_from);
        if (p->painted && p->cv.px && image_alloc(&p->glass_from, p->cw, p->ch)) {
            memcpy(p->glass_from.px, p->cv.px, (size_t)p->cw * (size_t)p->ch * 4u);
            QueryPerformanceCounter(&p->glass_swap_at);
        }
        capture(p);
        image_free(&p->body);
        p->dirty = true;
        return 0;
    case WM_POPUP_DIRTY:
        for (int i = 0; i < g_depth; i++) g_stack[i]->dirty = true;
        return 0;
    case WM_CANCELMODE:
        popup_cancel_all();
        return 0;
    case WM_CLOSE:
        if (p) p->done = true;
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void register_class(void)
{
    if (g_registered) return;
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.hInstance = app.inst;
    wc.lpfnWndProc = popup_proc;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpszClassName = L"DockPopup";
    RegisterClassExW(&wc);
    g_registered = true;
}

void popup_work_area(const RECT *anchor, RECT *work)
{
    HMONITOR mon = MonitorFromRect(anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(mon, &mi);
    *work = mi.rcMonitor;
}

bool popup_elastic(void) { return app.cfg.easing == EASE_FLUID && !system_reduces_motion(); }

static bool zooms(const Popup *p)
{
    return popup_elastic() && !p->plain && !p->instant && !p->glide && p->place != POP_FULLSCREEN;
}

static POINTFLOAT pivot_of(const Popup *p)
{
    float left = p->ox, top = p->oy, w = (float)p->cw - 2.f * p->ox - p->aside * p->s;
    float h = (float)p->ch - 2.f * p->oy;
    switch (p->place) {
    case POP_ABOVE:        return (POINTFLOAT){ left + w * 0.5f, top + h };
    case POP_CENTER:       return (POINTFLOAT){ left + w * 0.5f, top + h * 0.5f };
    case POP_BELOW_CENTER: return (POINTFLOAT){ left + w * 0.5f, top };
    case POP_BELOW_RIGHT:
    case POP_LEFT:         return (POINTFLOAT){ left + w, top };
    default:               return (POINTFLOAT){ left, top };
    }
}

static bool same_box(CanvasBox a, CanvasBox b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }

static CanvasBox source_of(const Popup *p)
{
    float w = (float)p->cw - 2.f * p->ox - p->aside * p->s, h = (float)p->ch - 2.f * p->oy;
    if (p->parent || p->place == POP_CENTER) {
        POINTFLOAT pivot = pivot_of(p);
        return (CanvasBox){ pivot.x + (p->ox - pivot.x) * 0.82f, pivot.y + (p->oy - pivot.y) * 0.82f,
                            w * 0.82f, h * 0.82f };
    }
    float least = 26.f * p->s;
    float sw = fminf(w, fmaxf(least, (float)(p->anchor.right - p->anchor.left)));
    float sh = fminf(h, fmaxf(least, (float)(p->anchor.bottom - p->anchor.top)));
    float cx = (float)(p->anchor.left + p->anchor.right) * 0.5f - (float)p->x;
    float cy = (float)(p->anchor.top + p->anchor.bottom) * 0.5f - (float)p->y;
    return (CanvasBox){ fminf(fmaxf(cx - sw * 0.5f, 0.f), (float)p->cw - sw),
                        fminf(fmaxf(cy - sh * 0.5f, 0.f), (float)p->ch - sh), sw, sh };
}

static CanvasBox panel_of(const Popup *p)
{
    return (CanvasBox){ p->ox, p->oy, (float)p->cw - 2.f * p->ox - p->aside * p->s, (float)p->ch - 2.f * p->oy };
}

static CanvasBox between(CanvasBox a, CanvasBox b, float kx, float ky)
{
    return (CanvasBox){ a.x + (b.x - a.x) * kx, a.y + (b.y - a.y) * ky,
                        a.w + (b.w - a.w) * kx, a.h + (b.h - a.h) * ky };
}

static CanvasBox box_at(const Popup *p, float time)
{
    if (!zooms(p) || time >= 1.f) return panel_of(p);
    float seconds = time * MOTION_MENU_SECONDS;
    return between(source_of(p), panel_of(p), motion_spring_at(seconds, MOTION_MENU_FREQUENCY, MOTION_MENU_DAMPING),
                   motion_spring_at(seconds - MOTION_MENU_STAGGER, MOTION_MENU_FREQUENCY, MOTION_MENU_DAMPING));
}

static float smooth_step(float t)
{
    return t * t * (3.f - 2.f * t);
}

static float reveal_of(float shown)
{
    return smooth_step(fminf(1.f, fmaxf(0.f, (shown - 0.3f) / 0.65f)));
}

static float reveal_at(float time)
{
    return reveal_of(motion_spring_at(time * MOTION_MENU_SECONDS, MOTION_MENU_FREQUENCY, MOTION_MENU_DAMPING));
}

static float alpha_span(const Popup *p)
{
    if (p->glide) return 0.6f;
    if (zooms(p)) return 0.18f;
    return p->place == POP_BELOW_CENTER ? 0.72f : 1.f;
}

static bool present_boxed(Popup *p, int x, int y, int a, CanvasBox box)
{
    bool scaled = !same_box(box, panel_of(p)) &&
                  canvas_morph(&p->zoomed, &p->cv, &p->body, box, p->ox, p->oy, p->aside * p->s,
                               p->radius * p->s, reveal_at(p->t));
    if (!scaled) canvas_free(&p->zoomed);
    if (!canvas_present_alpha(scaled ? &p->zoomed : &p->cv, p->hwnd, x, y, a)) return false;
    p->shown_box = scaled ? box : panel_of(p);
    return true;
}

static float open_travel(const Popup *p)
{
    if (p->plain || p->parent || system_reduces_motion() || zooms(p)) return 0.f;
    return (p->place == POP_BELOW_CENTER ? 13.f : 9.f) * p->s;
}

static void resume_from_fade(Popup *p)
{
    RECT home = { p->x, p->y, p->x + p->cw, p->y + p->ch };
    for (int i = g_nfade - 1; i >= 0; i--) {
        PopupFade *fade = &g_fade[i];
        if (fade->finished || !EqualRect(&fade->home, &home)) continue;
        float share = alpha_span(p);
        float resumed = motion_fade_resume((float)fade->last_alpha / 255.f) * share;
        p->t = fmaxf(p->t, resumed);
        fade->finished = true;
        return;
    }
}

static void layout(Popup *p)
{
    float s = p->s;
    float M = p->plain ? 0.f : roundf(30.f * s);
    int bw = (int)lroundf(p->w * s), bh = (int)lroundf(p->h * s);
    RECT mon, work;
    popup_work_area(&p->anchor, &mon);
    HMONITOR hm = MonitorFromRect(&p->anchor, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(hm, &mi);
    work = mi.rcWork;
    int gap = p->flush_anchor ? 0 : (int)lroundf(p->menubar_surface ? -1.f * s : 2.f * s);
    int bx, by;
    const RECT *a = &p->anchor;
    switch (p->place) {
    case POP_BELOW_RIGHT: bx = a->right - bw; by = a->bottom + gap; break;
    case POP_BELOW_CENTER: {
        int available = mon.right - mon.left - (int)lroundf(12.f*s);
        if (available > 0 && bw > available) { bw = available; p->w = (float)bw / s; }
        bx = (a->left + a->right - bw + (int)lroundf(p->aside * s)) / 2;
        by = a->bottom + gap;
        break;
    }
    case POP_ABOVE:       bx = (a->left + a->right - bw) / 2; by = a->top - gap - bh; break;
    case POP_RIGHT:       bx = a->right + gap; by = a->top - (int)lroundf(6.f * s); break;
    case POP_LEFT:        bx = a->left - gap - bw; by = a->top - (int)lroundf(6.f * s); break;
    case POP_CENTER: {
        int margin = M + (int)lroundf(10.f * s);
        int ww = work.right - work.left, wh = work.bottom - work.top;
        if (ww > 2*margin && bw > ww - 2*margin) bw = ww - 2*margin;
        if (wh > 2*margin && bh > wh - 2*margin) bh = wh - 2*margin;
        p->w = (float)bw / s;
        p->h = (float)bh / s;
        bx = work.left + (ww - bw) / 2;
        by = work.top + (wh - bh) / 2;
        break;
    }
    case POP_FULLSCREEN:  bx = mon.left; by = mon.top; bw = mon.right - mon.left; bh = mon.bottom - mon.top;
                          p->w = (float)bw / s; p->h = (float)bh / s; break;
    default:              bx = a->left; by = a->bottom + gap; break;
    }
    if (p->place != POP_FULLSCREEN) {
        int edge = (int)lroundf(6.f * s);
        if (p->place == POP_RIGHT && bx + bw > mon.right - edge) bx = a->left - gap - bw;
        if (p->place == POP_LEFT && bx < mon.left + edge) bx = a->right + gap;
        if (bx + bw > mon.right - edge) bx = mon.right - edge - bw;
        if (bx < mon.left + edge) bx = mon.left + edge;
        int bottom = (p->place == POP_ABOVE) ? mon.bottom : work.bottom;
        if (by + bh > bottom - edge) by = bottom - edge - bh;
        if (by < mon.top + edge) by = mon.top + edge;
    }
    p->x = bx - (int)M;
    p->y = by - (int)M;
    p->cw = bw + 2 * (int)M;
    p->ch = bh + 2 * (int)M;
    p->ox = M;
    p->oy = M;
}

static int capture_blur(const Popup *p)
{
    float blur = p->plain ? 46.f : appearance_blur(SURFACE_POPUP, popup_style(p), app.cfg.blur);
    return (int)lroundf(blur * p->s);
}

static int capture_divisor(const Popup *p)
{
    return p->place == POP_FULLSCREEN && p->plain ? 4 : p->first_glass ? 2 : 1;
}

static void capture(Popup *p)
{
    HWND ex[MAX_STACK + MAX_FADE + 4];
    int n = app_windows(ex, 4);
    for (int i = 0; i < g_depth && n < MAX_STACK + 4; i++)
        if (g_stack[i]->hwnd) ex[n++] = g_stack[i]->hwnd;
    for (int i = 0; i < g_nfade; i++) ex[n++] = g_fade[i].h;
    GlassBounds body = glass_body_bounds(p->x, p->y, p->cw, p->ch, (int)p->ox, (int)p->oy);
    RECT rc = { body.left, body.top, body.right, body.bottom };
    p->capture_requested = true;
    glass_capture_reduced(&p->glass, rc, capture_blur(p), ex, n, capture_divisor(p));
}

static bool glass_reaches(const Popup *p)
{
    GlassBounds body = glass_body_bounds(p->x, p->y, p->cw, p->ch, (int)p->ox, (int)p->oy);
    const RECT *have = &p->glass.rc;
    return !p->plain && p->trans_from.px && p->glass.clean && body.left >= have->left && body.top >= have->top &&
           body.right <= have->right && body.bottom <= have->bottom;
}

static void remember_return_window(void)
{
    HWND fg = GetForegroundWindow();
    if (!app_owns(fg)) g_return_window = NULL;
    else if (!(GetWindowLongW(fg, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) g_return_window = fg;
}

static void restore_foreground(void)
{
    HWND target = g_return_window && IsWindow(g_return_window) ? g_return_window : app.last_app;
    if (target && IsWindow(target)) SetForegroundWindow(target);
}

bool popup_open(Popup *p)
{
    register_class();
    if (g_depth >= MAX_STACK) return false;
    if (p->menu_surface) p->first_glass = true;
    if (p->radius <= 0.f) p->radius = UI_RADIUS_MENU;
    p->s = (float)win_dpi(NULL) / 96.f;
    p->done = p->back = false;
    p->switch_to = -1;
    p->result = 0;
    p->t = popup_anim_seconds() <= 0.f ? 1.f : 0.f;
    p->painted = false;
    p->tick_deadline = 0;
    p->surface_style = popup_style(p);
    p->appearance_version = g_appearance_version;
    p->capture_requested = false;
    p->shown_alpha = 0;
    p->shown_box = (CanvasBox){ 0 };
    p->shown_at.x = p->shown_at.y = INT_MIN;
    memset(&p->ui, 0, sizeof p->ui);
    p->ui.mx = p->ui.my = -1e6f;
    layout(p);
    if (p->place != POP_BELOW_CENTER && !p->plain && !p->first_glass && app.cfg.fast_popups && p->t < 1.f &&
        !zooms(p))
        p->t = 0.24f;
    resume_from_fade(p);
    DWORD ex = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | (p->no_activate ? WS_EX_NOACTIVATE : 0);
    p->hwnd = CreateWindowExW(ex, L"DockPopup", APP_NAME, WS_POPUP, p->x, p->y, p->cw, p->ch,
                              NULL, NULL, app.inst, NULL);
    if (!p->hwnd) return false;
    float actual = (float)win_dpi(p->hwnd) / 96.f;
    if (fabsf(actual - p->s) > 0.01f) {
        p->s = actual;
        layout(p);
        SetWindowPos(p->hwnd, NULL, p->x, p->y, p->cw, p->ch, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    bool measure_first = p->first_glass && !p->menu_surface && !p->plain;
    if (p->plain || (!measure_first && p->surface_style != STYLE_SOLID &&
                     (!app.cfg.fast_popups || p->first_glass))) capture(p);
    g_stack[g_depth++] = p;
    InterlockedExchangePointer(&g_notify, p->hwnd);
    p->dirty = true;
    p->open_from = p->t;
    QueryPerformanceCounter(&p->opened_at);
    if (!p->plain || p->place != POP_FULLSCREEN) {
        canvas_resize(&p->cv, p->cw, p->ch);
        canvas_clear(&p->cv);
        canvas_present_alpha(&p->cv, p->hwnd, p->x, p->y, 0);
    }
    ShowWindow(p->hwnd, SW_SHOWNOACTIVATE);
    if (!p->plain && p->surface_style != STYLE_SOLID &&
        ((!p->first_glass && app.cfg.fast_popups) ||
         (p->first_glass && !measure_first && !p->glass.clean)))
        SetTimer(p->hwnd, TIMER_POPUP_GLASS, 130, NULL);
    if (!p->no_activate) {
        remember_return_window();
        apps_activate(p->hwnd);
        SetFocus(p->hwnd);
    }
    return true;
}

static void page_end(Popup *p);

void popup_close(Popup *p)
{
    int at = -1;
    for (int i = 0; i < g_depth; i++)
        if (g_stack[i] == p) at = i;
    if (at >= 0) {
        for (int i = at; i < g_depth - 1; i++) g_stack[i] = g_stack[i + 1];
        g_depth--;
    }
    InterlockedExchangePointer(&g_notify, g_depth ? g_stack[g_depth - 1]->hwnd : NULL);
    if (GetCapture() == p->hwnd) ReleaseCapture();
    if (p->hwnd) {
        KillTimer(p->hwnd, TIMER_POPUP_GLASS);
        if (p->trans_at.QuadPart && canvas_present_alpha(&p->cv, p->hwnd, p->x, p->y, p->shown_alpha))
            p->shown_at = (POINT){ p->x, p->y };
        bool fade = !p->instant && p->switch_to < 0 && p->shown_alpha > 0;
        if (fade && !p->parent && GetForegroundWindow() == p->hwnd && g_depth == 0)
            restore_foreground();
        if (fade && p->on_alpha) p->on_alpha(p, -1);
        if (fade) {
            int travel = (int)lroundf(open_travel(p));
            int dx = 0, dy = 0;
            switch (p->place) {
            case POP_ABOVE: dy = travel; break;
            case POP_RIGHT: dx = -travel; break;
            case POP_LEFT: dx = travel; break;
            case POP_FULLSCREEN: break;
            default: dy = -travel; break;
            }
            if (travel && p->shown_at.x != INT_MIN) {
                dx -= p->shown_at.x - p->x;
                dy -= p->shown_at.y - p->y;
            }
            int before = g_nfade;
            popup_fade_out(p->hwnd, &p->cv, p->shown_alpha, popup_anim_seconds(), dx, dy);
            if (g_nfade > before) {
                g_fade[before].home = (RECT){ p->x, p->y, p->x + p->cw, p->y + p->ch };
                g_fade[before].shrinks = zooms(p);
                if (zooms(p)) {
                    g_fade[before].rest = panel_of(p);
                    g_fade[before].back = source_of(p);
                    g_fade[before].seconds = popup_anim_seconds() * MOTION_MENU_CLOSE_SECONDS / 0.2f;
                    g_fade[before].radius = p->radius * p->s;
                    g_fade[before].margin = (POINTFLOAT){ p->ox, p->oy };
                    g_fade[before].trim = p->aside * p->s;
                    g_fade[before].surface = p->body;
                    p->body = (Image){ 0 };
                }
            }
        }
        else if (p->switch_to >= 0 && p->shown_alpha > 0) {
            g_handoff.window = p->hwnd;
            g_handoff.center = p->shown_at.x + p->cw / 2;
            g_handoff.when = GetTickCount64();
            popup_fade_out(p->hwnd, &p->cv, p->shown_alpha, popup_anim_seconds(), 0, 0);
        }
        else DestroyWindow(p->hwnd);
    }
    p->hwnd = NULL;
    canvas_free(&p->cv);
    canvas_free(&p->zoomed);
    glass_free(&p->glass);
    image_free(&p->body);
    image_free(&p->glass_from);
    image_free(&p->before_click);
    page_end(p);
    if (g_depth && !g_stack[g_depth - 1]->no_activate) SetForegroundWindow(g_stack[g_depth - 1]->hwnd);
}


float popup_anim_seconds(void)
{
    float ms = app.cfg.popup_speed;
    if (ms < 1.f) return 0.f;
    return (system_reduces_motion() ? fminf(ms, 120.f) : ms) / 1000.f;
}

float popup_slide_seconds(void)
{
    return system_reduces_motion() ? 0.f : popup_anim_seconds();
}

static float ease_out(float t)
{
    float u = 1.f - t;
    return 1.f - u * u * u;
}

static void advance(Popup *p)
{
    if (p->t >= 1.f) return;
    static LARGE_INTEGER frequency;
    LARGE_INTEGER now;
    if (!frequency.QuadPart) QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&now);
    double elapsed = (double)(now.QuadPart - p->opened_at.QuadPart) / (double)frequency.QuadPart;
    float secs = popup_anim_seconds() * (zooms(p) ? 2.1f : 1.f);
    p->t = secs <= 0.f ? 1.f : fminf(1.f, fmaxf(p->t, p->open_from + (float)(elapsed / secs)));
}

static void pose(Popup *p, int *x, int *y, int *alpha)
{
    float e = p->plain || p->parent ? ease_out(p->t)
            : popup_elastic() && !p->glide ? motion_panel_elastic(p->t) : motion_panel_progress(p->t);
    float d = (1.f - e) * open_travel(p);
    int dx = 0, dy = 0;
    if (p->glide) dx = -(int)lroundf((1.f - e) * p->glide);
    else switch (p->place) {
    case POP_ABOVE: dy = (int)lroundf(d); break;
    case POP_RIGHT: dx = -(int)lroundf(d); break;
    case POP_LEFT:  dx = (int)lroundf(d); break;
    case POP_FULLSCREEN: break;
    default:        dy = -(int)lroundf(d); break;
    }
    *x = p->x + dx;
    *y = p->y + dy;
    *alpha = (int)lroundf(255.f * smooth_step(fminf(1.f, p->t / alpha_span(p))));
}

static void record_presentation(Popup *p, int x, int y, int a)
{
    if (p->on_alpha && a != p->shown_alpha) p->on_alpha(p, a);
    if (p->menu_surface && a > 0 && !p->shown_alpha)
        trace("popup: menu first frame surface=%s eager=%d capture=%d ready=%d",
              p->menubar_surface ? "bar" : "dock", (int)p->first_glass,
              (int)p->capture_requested, (int)p->glass.clean);
    p->shown_at.x = x;
    p->shown_at.y = y;
    p->shown_alpha = a;
}

static void animate_frame(Popup *p)
{
    int x, y, a;
    pose(p, &x, &y, &a);
    CanvasBox box = box_at(p, p->t), rest = panel_of(p);
    if (x == p->shown_at.x && y == p->shown_at.y && a == p->shown_alpha && same_box(box, p->shown_box)) return;
    if (!same_box(box, rest) || !same_box(p->shown_box, rest)) {
        if (!present_boxed(p, x, y, a, box)) {
            p->dirty = true;
            return;
        }
    } else if (a != p->shown_alpha) {
        if (!layered_pose(&p->cv, p->hwnd, x, y, a)) {
            p->dirty = true;
            return;
        }
    } else if (!SetWindowPos(p->hwnd, NULL, x, y, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
        return;
    }
    record_presentation(p, x, y, a);
}

static void page_end(Popup *p)
{
    image_free(&p->trans_from);
    image_free(&p->trans_plain);
    p->trans_wait = false;
    p->trans_at.QuadPart = 0;
}

void popup_crossfade_from_current(Popup *p, int drift_x)
{
    Image *from = &p->before_click;
    if (!p->painted || !from->px || !p->body.px || p->body.w != from->w || p->body.h != from->h ||
        popup_anim_seconds() <= 0.f) return;
    page_end(p);
    if (!image_alloc(&p->trans_plain, from->w, from->h)) return;
    memcpy(p->trans_plain.px, p->body.px, (size_t)from->w * (size_t)from->h * 4u);
    p->trans_from = *from;
    *from = (Image){0};
    p->trans_home = (RECT){ p->x, p->y, p->x + p->cw, p->y + p->ch };
    p->trans_dir = drift_x < 0 ? 1 : drift_x > 0 ? -1 : 0;
    p->trans_wait = true;
    p->t = 1.f;
    image_free(&p->glass_from);
    p->dirty = true;
}

static bool page_frame(Popup *p)
{
    float seconds = popup_anim_seconds() * MOTION_PAGE_STRETCH;
    float time = p->trans_at.QuadPart || seconds <= 0.f ? 1.f : 0.f;
    if (p->trans_at.QuadPart && seconds > 0.f) {
        LARGE_INTEGER now, frequency;
        QueryPerformanceFrequency(&frequency);
        QueryPerformanceCounter(&now);
        time = (float)((double)(now.QuadPart - p->trans_at.QuadPart) / (double)frequency.QuadPart) / seconds;
    } else QueryPerformanceCounter(&p->trans_at);
    if (time >= 1.f || !p->body.px || p->body.w != p->cw || p->body.h != p->ch) {
        page_end(p);
        return false;
    }
    RECT home = { p->x, p->y, p->x + p->cw, p->y + p->ch }, all;
    UnionRect(&all, &home, &p->trans_home);
    float e = motion_panel_progress(time), reach = MOTION_PAGE_TRAVEL * p->s * (float)p->trans_dir;
    CanvasBox to = panel_of(p), from = { p->ox, p->oy, (float)p->trans_from.w - 2.f * p->ox - p->aside * p->s,
                                         (float)p->trans_from.h - 2.f * p->oy };
    to.x += (float)(home.left - all.left);
    to.y += (float)(home.top - all.top);
    from.x += (float)(p->trans_home.left - all.left);
    from.y += (float)(p->trans_home.top - all.top);
    CanvasBox panel = between(from, to, e, e);
    int top = (int)lroundf(panel.y - p->oy);
    CanvasPage page[2] = {
        { p->trans_from.px, p->trans_plain.px, p->trans_from.w, p->trans_from.h, top,
          panel.x - p->ox - reach * e, motion_page_leave(e) },
        { p->cv.px, p->body.px, p->cw, p->ch, top, panel.x - p->ox + reach * (1.f - e), motion_page_enter(e) }
    };
    if (!canvas_pages(&p->zoomed, all.right - all.left, all.bottom - all.top, page, panel, p->ox,
                      p->radius * p->s, e)) {
        page_end(p);
        return false;
    }
    bool ok = canvas_present_alpha(&p->zoomed, p->hwnd, all.left, all.top, 255);
    app_frame_submission(p->hwnd, ok);
    if (!ok) {
        page_end(p);
        return false;
    }
    p->painted = true;
    record_presentation(p, all.left, all.top, 255);
    return true;
}

static void glide_from_previous(Popup *p)
{
    HWND previous = g_handoff.window;
    g_handoff.window = NULL;
    if (!previous || !p->bar || p->parent || system_reduces_motion() || GetTickCount64() - g_handoff.when > 400) return;
    float reach = 26.f * p->s;
    p->glide = clampf((float)(p->x + p->cw / 2 - g_handoff.center), -reach, reach);
    for (int i = 0; i < g_nfade; i++)
        if (g_fade[i].h == previous) g_fade[i].drift_x = (int)lroundf(p->glide);
}

void popup_fade_out(HWND h, Canvas *canvas, int from_alpha, float seconds, int drift_x, int drift_y)
{
    if (!h) return;
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    SetWindowLongPtrW(h, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
    if (seconds <= 0.f || g_nfade >= MAX_FADE || from_alpha <= 0 || !canvas || !canvas->dc) {
        DestroyWindow(h);
        return;
    }
    RECT at;
    LARGE_INTEGER now;
    if (!GetWindowRect(h, &at) || !QueryPerformanceCounter(&now)) {
        DestroyWindow(h);
        return;
    }
    g_fade[g_nfade++] = (PopupFade){
        .h = h, .canvas = *canvas, .from = from_alpha, .last_alpha = from_alpha,
        .x = at.left, .y = at.top, .last_x = at.left, .last_y = at.top,
        .drift_x = drift_x, .drift_y = drift_y, .seconds = seconds * 0.85f, .last_tick = now,
    };
    memset(canvas, 0, sizeof *canvas);
    app_wake();
}

bool popup_fading(void) { return g_nfade > 0; }

bool popup_moving(void)
{
    return g_nfade > 0 || (g_depth && (g_stack[g_depth - 1]->t < 1.f || g_stack[g_depth - 1]->trans_from.px));
}

void popup_fade_tick(void)
{
    if (!g_nfade) return;
    static LARGE_INTEGER f;
    LARGE_INTEGER now;
    if ((!f.QuadPart && !QueryPerformanceFrequency(&f)) || !QueryPerformanceCounter(&now)) return;
    for (int i = 0; i < g_nfade;) {
        PopupFade *fade = &g_fade[i];
        if (fade->finished || !IsWindow(fade->h)) {
            if (trace_time_us())
                trace("popup fade: closed hwnd=%llu frames=%u final-alpha=%d",
                      (unsigned long long)(uintptr_t)fade->h, fade->frames, fade->last_alpha);
            DestroyWindow(fade->h);
            canvas_free(&fade->canvas);
            canvas_free(&fade->zoomed);
            image_free(&fade->surface);
            *fade = g_fade[--g_nfade];
            continue;
        }
        float dt = (float)((double)(now.QuadPart - fade->last_tick.QuadPart) / (double)f.QuadPart);
        fade->last_tick = now;
        fade->progress = motion_panel_close_step(fade->progress, dt, fade->seconds);
        float travel = fade->shrinks ? motion_menu_close(fade->progress) : motion_panel_close_travel(fade->progress);
        float trailing = motion_menu_close(fade->progress - MOTION_MENU_STAGGER / MOTION_MENU_CLOSE_SECONDS);
        float left = fade->shrinks ? 1.f - smooth_step(fminf(1.f, fmaxf(0.f, (travel - 0.7f) / 0.27f)))
                                   : motion_panel_close_alpha(fade->progress);
        int alpha = (int)lroundf((float)fade->from * left);
        int x = fade->x + (int)lroundf((float)fade->drift_x * travel);
        int y = fade->y + (int)lroundf((float)fade->drift_y * travel);
        bool final = fade->progress >= 1.f || (fade->shrinks && !alpha);
        if (final || fade->shrinks || alpha != fade->last_alpha || x != fade->last_x || y != fade->last_y) {
            bool scaled = fade->shrinks &&
                          canvas_morph(&fade->zoomed, &fade->canvas, &fade->surface,
                                       between(fade->rest, fade->back, trailing, travel),
                                       fade->margin.x, fade->margin.y, fade->trim, fade->radius,
                                       reveal_of(1.f - travel));
            bool submitted = scaled ? canvas_present_alpha(&fade->zoomed, fade->h, x, y, alpha)
                                    : layered_pose(&fade->canvas, fade->h, x, y, alpha);
            app_frame_submission(fade->h, submitted);
            if (submitted) {
                fade->last_alpha = alpha;
                fade->last_x = x;
                fade->last_y = y;
                fade->frames++;
            }
        }
        fade->finished = final;
        i++;
    }
}


static void restore_rect(Canvas *c, const Image *body, const RECT *r)
{
    int x0 = r->left < 0 ? 0 : r->left, x1 = r->right > c->w ? c->w : r->right;
    int y0 = r->top < 0 ? 0 : r->top, y1 = r->bottom > c->h ? c->h : r->bottom;
    if (x1 <= x0) return;
    for (int y = y0; y < y1; y++)
        memcpy(c->px + (size_t)y * (size_t)c->w + (size_t)x0, body->px + (size_t)y * (size_t)c->w + (size_t)x0,
               (size_t)(x1 - x0) * 4u);
}

static void menu_marker(Popup *p, Canvas *c)
{
    bool above = p->place == POP_ABOVE;
    if (p->parent || (!above && p->place != POP_BELOW && p->place != POP_BELOW_RIGHT)) return;
    float s = p->s, w = p->w * s;
    float anchor = (float)(p->anchor.left + (p->anchor.right - p->anchor.left) / 2 - p->x) - p->ox;
    float center = p->ox + menu_tail_center(anchor, w, (p->radius - 1.f) * s);
    int edge = above ? (int)roundf(p->oy + p->h * s) : (int)p->oy;
    int from = above ? edge - 2 : edge + 1;
    int len = (int)roundf(6.f * s);
    for (int d = 0; d < len; d++) {
        int to = above ? edge + d : edge - 1 - d;
        if (to < 0 || to >= c->h || from < 0 || from >= c->h) break;
        float half = menu_tail_width((float)d + 0.5f, (float)len, 8.5f * s);
        for (int x = (int)floorf(center - half); x < (int)ceilf(center + half); x++) {
            if (x < 0 || x >= c->w) continue;
            float a = menu_bound(half + 0.5f - fabsf((float)x + 0.5f - center), 0.f, 1.f);
            uint32_t v = c->px[(size_t)from * (size_t)c->w + (size_t)x], t = 0;
            uint32_t *dest = &c->px[(size_t)to * (size_t)c->w + (size_t)x];
            for (unsigned shift = 0; shift < 32; shift += 8) {
                unsigned k = (unsigned)lroundf((float)((v >> shift) & 255u) * a +
                                              (float)((*dest >> shift) & 255u) * (1.f - a));
                t |= k << shift;
            }
            *dest = t;
        }
    }
}

static void render(Popup *p)
{
    if (p->appearance_version != g_appearance_version) {
        int previous_style = p->surface_style;
        p->surface_style = popup_style(p);
        p->appearance_version = g_appearance_version;
        image_free(&p->body);
        if (!p->plain && p->surface_style != STYLE_SOLID) {
            int divisor = capture_divisor(p);
            int radius = (capture_blur(p) + divisor / 2) / divisor;
            if (previous_style != p->surface_style || radius != p->glass.blur) {
                capture(p);
                if (!p->glass.clean) SetTimer(p->hwnd, TIMER_POPUP_GLASS, 130, NULL);
            }
        }
    }
    advance(p);
    image_free(&p->before_click);
    if (p->ui.released && p->painted && p->cv.px && image_alloc(&p->before_click, p->cv.w, p->cv.h))
        memcpy(p->before_click.px, p->cv.px, (size_t)p->cv.w * (size_t)p->cv.h * 4u);
    float w0 = p->w, h0 = p->h;
    bool partial = false;
    for (int pass = 0; pass < 2; pass++) {
        if (!canvas_resize(&p->cv, p->cw, p->ch)) return;
        Canvas *c = &p->cv;
        size_t bytes = (size_t)p->cw * (size_t)p->ch * 4u;
        partial = false;
        if (p->body.px && p->body.w == p->cw && p->body.h == p->ch) {
            GdiFlush();
            if (p->painted && p->nclip > 0) {
                partial = true;
                for (int i = 0; i < p->nclip && i < 4; i++) restore_rect(c, &p->body, &p->clip[i]);
            } else {
                memcpy(c->px, p->body.px, bytes);
            }
        } else {
            canvas_clear(c);
            if (!p->plain)
                ui_panel_styled(c, &p->glass, p->x, p->y, p->ox, p->oy, (p->w - p->aside) * p->s,
                                p->h * p->s, p->radius * p->s, p->s, p->surface_style);
            else if (p->body_draw)
                p->body_draw(p, c);
            if (p->menu_surface) menu_marker(p, c);
            image_free(&p->body);
            if (image_alloc(&p->body, p->cw, p->ch)) memcpy(p->body.px, c->px, bytes);
        }
        Ui *u = &p->ui;
        u->c = c;
        u->s = p->s;
        ui_theme(&u->th, app.dark);
        u->hot = 0;
        u->again = false;
        u->poll = false;
        u->moving = false;
        u->consumed = false;
        u->caret = 0;
        u->steady = HOVER_EVERYWHERE;
        bool input = u->pressed || u->released || u->context_click || u->wheel != 0.f || u->key || u->nchars;
        p->draw(p, u);
        if (input) u->steady = HOVER_NOWHERE;
        bool resized = fabsf(p->w - w0) >= 0.5f || fabsf(p->h - h0) >= 0.5f;
        bool first_surface = !p->painted && p->first_glass && !p->glass.when &&
                             p->surface_style != STYLE_SOLID;
        if (!resized && !first_surface) break;
        if (resized) layout(p);
        image_free(&p->body);
        if (glass_reaches(p)) {
            p->capture_requested = true;
        } else if (p->plain || (p->surface_style != STYLE_SOLID && (!app.cfg.fast_popups || p->first_glass))) {
            capture(p);
            if (first_surface) trace("popup: first glass after layout %dx%d ready=%d", p->cw, p->ch, (int)p->glass.clean);
            if (p->first_glass && !p->plain && !p->glass.clean)
                SetTimer(p->hwnd, TIMER_POPUP_GLASS, 130, NULL);
        } else if (p->surface_style != STYLE_SOLID) {
            p->glass.clean = false;
            SetTimer(p->hwnd, TIMER_POPUP_GLASS, 130, NULL);
        }
        w0 = p->w;
        h0 = p->h;
        u->pressed = u->released = u->context_click = false;
    }
    Ui *u = &p->ui;
    u->pressed = u->released = false;
    u->context_click = false;
    u->wheel = 0.f;
    u->key = 0;
    u->key_control = false;
    u->nchars = 0;
    image_free(&p->before_click);
    if (!p->painted) {
        glide_from_previous(p);
        QueryPerformanceCounter(&p->opened_at);
        p->t = p->open_from;
    }
    if (p->glass_from.px) {
        static LARGE_INTEGER frequency;
        LARGE_INTEGER now;
        if (!frequency.QuadPart) QueryPerformanceFrequency(&frequency);
        QueryPerformanceCounter(&now);
        float k = (float)((double)(now.QuadPart - p->glass_swap_at.QuadPart) / (double)frequency.QuadPart) / 0.18f;
        if (k >= 1.f) {
            image_free(&p->glass_from);
        } else {
            unsigned keep = (unsigned)lroundf(256.f * (1.f - smooth_step(k)));
            int cols = p->glass_from.w < p->cw ? p->glass_from.w : p->cw;
            int rows = p->glass_from.h < p->ch ? p->glass_from.h : p->ch;
            for (int row = 0; row < rows; row++) {
                const uint32_t *from = p->glass_from.px + (size_t)row * (size_t)p->glass_from.w;
                uint32_t *to = p->cv.px + (size_t)row * (size_t)p->cw;
                for (int col = 0; col < cols; col++) {
                    uint32_t a = from[col], b = to[col], out = 0;
                    for (unsigned shift = 0; shift < 32; shift += 8) {
                        unsigned va = (a >> shift) & 255u, vb = (b >> shift) & 255u;
                        out |= ((va * keep + vb * (256u - keep)) >> 8) << shift;
                    }
                    to[col] = out;
                }
            }
            partial = false;
        }
    }
    if (p->trans_from.px) {
        if (p->trans_wait) {
            p->trans_wait = false;
            p->dirty = true;
            return;
        }
        if (page_frame(p)) {
            p->dirty = p->glass_from.px != NULL;
            return;
        }
        partial = false;
    }
    int x, y, a;
    pose(p, &x, &y, &a);
    CanvasBox box = box_at(p, p->t), rest = panel_of(p);
    if (partial && x == p->shown_at.x && y == p->shown_at.y && same_box(box, rest) && same_box(p->shown_box, rest)) {
        bool ok = true;
        for (int i = 0; i < p->nclip && i < 4; i++) ok &= canvas_present_rect(&p->cv, p->hwnd, x, y, a, &p->clip[i]);
        app_frame_submission(p->hwnd, ok);
    } else {
        bool ok = present_boxed(p, x, y, a, box);
        app_frame_submission(p->hwnd, ok);
        if (!ok) {
            p->dirty = true;
            return;
        }
        p->painted = true;
    }
    record_presentation(p, x, y, a);
    p->dirty = p->glass_from.px != NULL;
}


static bool resize_input(Popup *p, const MSG *m)
{
    if (!(p->min_w > 0.f && p->min_h > 0.f)) return false;
    if (p->resizing) {
        if (m->message == WM_LBUTTONUP || GetCapture() != p->hwnd) {
            p->resizing = false;
            if (GetCapture() == p->hwnd) ReleaseCapture();
            if (p->surface_style != STYLE_SOLID) SetTimer(p->hwnd, TIMER_POPUP_GLASS, 80, NULL);
            p->dirty = true;
            return m->message == WM_LBUTTONUP;
        }
        if (m->message == WM_MOUSEMOVE) {
            POINT now = m->pt;
            float w = menu_drag_span(p->resize_w, (now.x - p->resize_origin.x)/p->s, p->resize_x, p->min_w, p->max_w);
            float h = menu_drag_span(p->resize_h, (now.y - p->resize_origin.y)/p->s, p->resize_y, p->min_h, p->max_h);
            if (fabsf(w - p->w) >= 0.5f || fabsf(h - p->h) >= 0.5f) {
                float old_w = p->w, old_h = p->h;
                p->w = w; p->h = h;
                layout(p);
                if (fabsf(old_w - p->w) >= 0.5f) p->size_axes |= 1u;
                if (fabsf(old_h - p->h) >= 0.5f) p->size_axes |= 2u;
                if (old_w != p->w || old_h != p->h) {
                    image_free(&p->body);
                    p->dirty = true;
                }
            }
            return true;
        }
        return m->message == WM_RBUTTONUP || m->message == WM_MOUSEWHEEL;
    }
    if (m->message != WM_MOUSEMOVE && m->message != WM_LBUTTONDOWN) return false;
    float x = (float)GET_X_LPARAM(m->lParam) - p->ox, y = (float)GET_Y_LPARAM(m->lParam) - p->oy;
    float w = p->w*p->s, h = p->h*p->s, zone = 9.f*p->s;
    if (x < 0.f || y < 0.f || x >= w || y >= h) return false;
    int dx = x <= zone ? -1 : x >= w-zone ? 1 : 0;
    int dy = y <= zone ? -1 : y >= h-zone ? 1 : 0;
    if (!dx && !dy) return false;
    SetCursor(LoadCursorW(NULL, dx && dy ? (dx == dy ? IDC_SIZENWSE : IDC_SIZENESW) : dx ? IDC_SIZEWE : IDC_SIZENS));
    if (m->message == WM_MOUSEMOVE) return false;
    SetCapture(p->hwnd);
    if (GetCapture() != p->hwnd) return false;
    p->resize_origin = m->pt;
    trace("popup: resize captured axes=%d,%d size=%.0fx%.0f", dx, dy, p->w, p->h);
    p->resize_x = dx; p->resize_y = dy;
    p->resize_w = p->w; p->resize_h = p->h;
    p->resizing = true;
    p->ui.active = 0;
    p->ui.mx = p->ui.my = -1e6f;
    p->ui.pressed = p->ui.released = p->ui.down = false;
    return true;
}

static void feed(Popup *p, const MSG *m)
{
    MSG moved;
    if (p->trans_at.QuadPart && m->message >= WM_MOUSEFIRST && m->message <= WM_MOUSELAST && m->message != WM_MOUSEWHEEL) {
        moved = *m;
        moved.lParam = MAKELPARAM(m->pt.x - p->x, m->pt.y - p->y);
        m = &moved;
    }
    if (resize_input(p, m)) return;
    Ui *u = &p->ui;
    switch (m->message) {
    case WM_MOUSEMOVE:
        if (!p->tracking) {
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, p->hwnd, 0 };
            TrackMouseEvent(&tme);
            p->tracking = true;
        }
        if (!p->dirty && !u->down && hover_contains(&u->steady, (float)GET_X_LPARAM(m->lParam),
                                                   (float)GET_Y_LPARAM(m->lParam))) return;
        u->mx = (float)GET_X_LPARAM(m->lParam);
        u->my = (float)GET_Y_LPARAM(m->lParam);
        if (p->place == POP_FULLSCREEN && p->plain && !u->down) return;
        break;
    case WM_MOUSELEAVE:
        p->tracking = false;
        if (!u->down) u->mx = u->my = -1e6f;
        break;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        u->mx = (float)GET_X_LPARAM(m->lParam);
        u->my = (float)GET_Y_LPARAM(m->lParam);
        u->context_click = false;
        u->down = u->pressed = true;
        SetCapture(p->hwnd);
        break;
    case WM_LBUTTONUP:
        u->mx = (float)GET_X_LPARAM(m->lParam);
        u->my = (float)GET_Y_LPARAM(m->lParam);
        u->context_click = false;
        u->down = false;
        u->released = true;
        if (GetCapture() == p->hwnd) ReleaseCapture();
        break;
    case WM_RBUTTONUP:
        u->mx = (float)GET_X_LPARAM(m->lParam);
        u->my = (float)GET_Y_LPARAM(m->lParam);
        u->context_click = true;
        if (!p->separate_context_click) u->pressed = u->released = true;
        break;
    case WM_MOUSEWHEEL:
        u->wheel += (float)GET_WHEEL_DELTA_WPARAM(m->wParam) / 120.f;
        break;
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        u->key = (int)m->wParam;
        u->key_control = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
        break;
    case WM_CHAR:
        if (m->wParam == 22) u->nchars = clipboard_append(NULL, u->chars, u->nchars, 63);
        else if (u->nchars < 63) u->chars[u->nchars++] = (wchar_t)m->wParam;
        break;
    default:
        return;
    }
    p->dirty = true;
}

static bool is_button_down(UINT m)
{
    return m == WM_LBUTTONDOWN || m == WM_RBUTTONDOWN || m == WM_MBUTTONDOWN ||
           m == WM_NCLBUTTONDOWN || m == WM_NCRBUTTONDOWN || m == WM_NCMBUTTONDOWN;
}

static bool is_mouse(UINT m)
{
    return (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || m == WM_MOUSELEAVE;
}

static bool margin_over_bar(const Popup *p, POINT pt)
{
    const Popup *root = g_stack[0];
    RECT panel = { p->x + (int)p->ox, p->y + (int)p->oy, p->x + p->cw - (int)p->ox, p->y + p->ch - (int)p->oy };
    return root->bar && root->bar_hit && !PtInRect(&panel, pt) && root->bar_hit(pt, root->bar_ctx) >= 0;
}

static void bar_switch(const MSG *m, bool click)
{
    Popup *root = g_stack[0];
    if (!root->bar || !root->bar_hit) {
        if (click) popup_cancel_all();
        return;
    }
    int el = root->bar_hit(m->pt, root->bar_ctx);
    if (el >= 0 && el != root->bar_current) {
        root->switch_to = el;
        popup_cancel_all();
    } else if (click) {
        popup_cancel_all();
    }
}

static bool wheel_to_bar(const MSG *m)
{
    const Popup *root = g_stack[0];
    POINT pt = { GET_X_LPARAM(m->lParam), GET_Y_LPARAM(m->lParam) };
    if (!root->bar || !root->bar_hit || root->bar_hit(pt, root->bar_ctx) < 0) return false;
    SendMessageW(root->bar, m->message, m->wParam, m->lParam);
    return true;
}

static void pump(void)
{
    MSG m;
    while (g_depth && !g_stack[g_depth - 1]->done && PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
        if (m.message == WM_QUIT) {
            PostQuitMessage((int)m.wParam);
            popup_cancel_all();
            return;
        }
        Popup *top = g_stack[g_depth - 1];
        Popup *tgt = find(m.hwnd);
        if (tgt && (is_button_down(m.message) || m.message == WM_MOUSEMOVE) && margin_over_bar(tgt, m.pt))
            tgt = NULL;
        if (is_button_down(m.message)) {
            if (!tgt) {
                bar_switch(&m, true);
                continue;
            }
            for (int i = g_depth - 1; i >= 0 && g_stack[i] != tgt; i--) {
                g_stack[i]->done = true;
                g_stack[i]->back = true;
            }
        }
        if (is_mouse(m.message)) {
            if (m.message == WM_MOUSEWHEEL && wheel_to_bar(&m)) continue;
            if (tgt) {
                feed(tgt, &m);
                continue;
            }
            if (m.message == WM_MOUSEMOVE) bar_switch(&m, false);
            if (m.message == WM_MOUSEWHEEL) { feed(top, &m); continue; }
        } else if (m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN) {
            if (m.wParam == VK_ESCAPE) {
                top->done = true;
                top->back = g_depth > 1;
                continue;
            }
            if (!top->ordered_keys || m.wParam != VK_RETURN) TranslateMessage(&m);
            feed(top, &m);
            if (top->ordered_keys && (m.wParam == VK_RETURN || m.wParam == VK_TAB ||
                (m.wParam >= VK_PRIOR && m.wParam <= VK_DOWN) || top->ui.key_control)) return;
            continue;
        } else if (m.message == WM_CHAR || m.message == WM_SYSCHAR) {
            feed(top, &m);
            continue;
        } else if (m.message == WM_KEYUP || m.message == WM_SYSKEYUP) {
            continue;
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
}

static bool redraw_tick(Popup *p)
{
    if (!p->tick_draw || p->dirty || !p->painted || p->t < 1.f ||
        p->shown_alpha != 255 || p->glass_from.px || p->trans_from.px || !p->body.px ||
        p->body.w != p->cv.w || p->body.h != p->cv.h) return false;
    RECT r = p->tick_rect;
    if (r.left >= r.right || r.top >= r.bottom) return false;
    GdiFlush();
    restore_rect(&p->cv, &p->body, &r);
    if (!p->tick_draw(p, &p->ui)) return false;
    app_frame_submission(p->hwnd, canvas_present_rect(&p->cv, p->hwnd, p->shown_at.x, p->shown_at.y, p->shown_alpha, &r));
    return true;
}

bool popup_step(Popup *p)
{
    if (p->done || !p->hwnd) return false;
    if (motion_tick_due(GetTickCount64(), p->tick_ms > 0 ? (unsigned)p->tick_ms : 0, &p->tick_deadline) &&
        !redraw_tick(p)) p->dirty = true;
    if (p->dirty) render(p);
    else if (p->trans_from.px) p->dirty = !page_frame(p);
    else if (p->t < 1.f) { advance(p); animate_frame(p); }
    if (p->done) return false;

    if (p->parent && p->parent->hwnd) {
        static ULONGLONG away_since;
        POINT pt;
        GetCursorPos(&pt);
        RECT mine = { p->x + (int)p->ox, p->y + (int)p->oy, p->x + p->cw - (int)p->ox, p->y + p->ch - (int)p->oy };
        RECT par = { p->parent->x, p->parent->y, p->parent->x + p->parent->cw, p->parent->y + p->parent->ch };
        if (!PtInRect(&mine, pt) && PtInRect(&par, pt) && !PtInRect(&p->keep, pt)) {
            if (!away_since) away_since = GetTickCount64();
            else if (GetTickCount64() - away_since > 280) { p->done = p->back = true; away_since = 0; return false; }
        } else {
            away_since = 0;
        }
    }

    bool anim = p->t < 1.f || p->vsync || p->ui.moving || p->glass_from.px || p->trans_from.px || p->ui.again || app_busy();
    if (anim) {
        app_frame_now();
        frame_sync(app.cfg.frame_rate);
    } else {
        DWORD timeout = p->ui.poll ? 33u :
                        p->ui.caret ? UI_CARET_MS - (DWORD)(GetTickCount64() % UI_CARET_MS) : INFINITE;
        if (p->tick_ms > 0) {
            uint64_t now = GetTickCount64();
            if (!p->tick_deadline) p->tick_deadline = now + (unsigned)p->tick_ms;
            DWORD wait = p->tick_deadline > now ? (DWORD)(p->tick_deadline-now) : 0;
            if (wait < timeout) timeout = wait;
        }
        if (p->parent && timeout > 60u) timeout = 60u;
        DWORD r = MsgWaitForMultipleObjectsEx(0, NULL, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (r == WAIT_TIMEOUT && p->parent) p->dirty = true;
    }
    if (p->ui.again || p->ui.poll || p->ui.moving || (p->ui.caret && p->ui.caret != ui_caret_phase())) p->dirty = true;
    pump();
    return !p->done;
}

void popup_set_bar(Popup *p, const PopupBar *bar)
{
    if (!p || !bar) return;
    p->bar = bar->hwnd;
    p->bar_hit = bar->hit;
    p->bar_ctx = bar->ctx;
    p->bar_current = bar->current;
}

int popup_run(Popup *p)
{
    if (!popup_open(p)) return 0;
    while (popup_step(p)) {}
    popup_close(p);
    return p->result;
}
