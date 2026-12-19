/*
 * popup.c - glass popups with a small modal loop (see popup.h).
 *
 * Input is routed by window: every open popup keeps its own Ui state, so a
 * submenu and its parent menu both see the pointer. Clicks on any other of
 * our windows close the popups; clicks on another app deactivate the top
 * popup, which closes them too.
 */
#include "popup.h"
#include "menu_geometry.h"
#include "app/app.h"
#include "core/platform.h"
#include <windowsx.h>
#include <dwmapi.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

#define MAX_STACK 8
#define WM_POPUP_DIRTY (WM_APP + 41)
#define TIMER_POPUP_GLASS 552

static void capture(Popup *p);

static Popup *g_stack[MAX_STACK];
static int g_depth;
static volatile HWND g_notify;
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
    HWND h = g_notify;
    if (h) PostMessageW(h, WM_POPUP_DIRTY, 0, 0);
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
        if (p->ui.down || p->t < 1.f || g_stack[g_depth - 1] != p) return 0;
        KillTimer(h, wp);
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
    wc.lpszClassName = L"LiteDockPopup";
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

/* where the window goes, from the anchor and the body size */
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
    int gap = (int)lroundf(5.f * s);
    int bx, by;
    const RECT *a = &p->anchor;
    switch (p->place) {
    case POP_BELOW_RIGHT: bx = a->right - bw; by = a->bottom + gap; break;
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
        if (p->place == POP_RIGHT && bx + bw > mon.right - edge) bx = a->left - gap - bw;   /* flip */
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

static LONGLONG profile_tick(void)
{
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return now.QuadPart;
}

static double profile_ms(LONGLONG ticks)
{
    LARGE_INTEGER freq;
    if (!QueryPerformanceFrequency(&freq) || !freq.QuadPart) return 0.0;
    return (double)ticks * 1000.0 / (double)freq.QuadPart;
}

static void capture(Popup *p)
{
    LONGLONG began = p->profile_start ? profile_tick() : 0;
    HWND ex[MAX_STACK + 4];
    int n = app_windows(ex, 4);
    for (int i = 0; i < g_depth && n < MAX_STACK + 4; i++)
        if (g_stack[i]->hwnd) ex[n++] = g_stack[i]->hwnd;
    RECT rc = { p->x, p->y, p->x + p->cw, p->y + p->ch };
    int blur = (int)lroundf((p->plain ? 46.f : p->menu_surface ? 34.f : 30.f) * p->s);
    glass_capture_reduced(&p->glass, rc, blur, ex, n, p->place == POP_FULLSCREEN && p->plain ? 4 : 1);
    if (began) {
        LONGLONG elapsed = profile_tick() - began;
        if (elapsed > p->profile_glass_max) p->profile_glass_max = elapsed;
        p->profile_glass_captures++;
    }
}

bool popup_open(Popup *p)
{
    if (p->profile_name && GetEnvironmentVariableW(L"LITEDOCK_TRACE", NULL, 0))
        p->profile_start = profile_tick();
    register_class();
    if (g_depth >= MAX_STACK) return false;
    if (p->radius <= 0.f) p->radius = 12.f;
    p->s = (float)win_dpi(NULL) / 96.f;
    p->done = p->back = false;
    p->switch_to = -1;
    p->result = 0;
    p->t = popup_anim_seconds() <= 0.f ? 1.f : 0.f;
    p->painted = false;
    p->shown_alpha = 0;
    p->shown_at.x = p->shown_at.y = INT_MIN;
    memset(&p->ui, 0, sizeof p->ui);
    p->ui.mx = p->ui.my = -1e6f;
    layout(p);
    if (!p->plain && app.cfg.fast_popups && p->t < 1.f) p->t = 0.24f;
    DWORD ex = WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | (p->no_activate ? WS_EX_NOACTIVATE : 0);
    p->hwnd = CreateWindowExW(ex, L"LiteDockPopup", APP_NAME, WS_POPUP, p->x, p->y, p->cw, p->ch,
                              NULL, NULL, app.inst, NULL);
    if (!p->hwnd) return false;
    float actual = (float)win_dpi(p->hwnd) / 96.f;
    if (fabsf(actual - p->s) > 0.01f) {
        p->s = actual;
        layout(p);
        SetWindowPos(p->hwnd, NULL, p->x, p->y, p->cw, p->ch, SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (p->plain || !app.cfg.fast_popups) capture(p);
    g_stack[g_depth++] = p;
    g_notify = p->hwnd;
    p->dirty = true;
    p->open_from = p->t;
    QueryPerformanceCounter(&p->opened_at);
    /* first frame fully transparent, then show and fade in */
    if (!p->plain || p->place != POP_FULLSCREEN) {
        canvas_resize(&p->cv, p->cw, p->ch);
        canvas_clear(&p->cv);
        canvas_present_alpha(&p->cv, p->hwnd, p->x, p->y, 0);
    }
    ShowWindow(p->hwnd, SW_SHOWNOACTIVATE);
    if (!p->plain && app.cfg.fast_popups && app.cfg.style != 4)
        SetTimer(p->hwnd, TIMER_POPUP_GLASS, 130, NULL);
    if (!p->no_activate) {
        SetForegroundWindow(p->hwnd);
        SetFocus(p->hwnd);
    }
    return true;
}

void popup_close(Popup *p)
{
    if (p->profile_start && p->profile_first)
        trace("popup perf: %s first_render_ms=%.2f render_max_ms=%.2f renders=%u open_steps=%u open_gap_max_ms=%.2f glass_max_ms=%.2f captures=%u",
              p->profile_name, profile_ms(p->profile_first - p->profile_start), profile_ms(p->profile_render_max),
              p->profile_renders, p->profile_open_steps, profile_ms(p->profile_gap_max),
              profile_ms(p->profile_glass_max), p->profile_glass_captures);
    int at = -1;
    for (int i = 0; i < g_depth; i++)
        if (g_stack[i] == p) at = i;
    if (at >= 0) {
        for (int i = at; i < g_depth - 1; i++) g_stack[i] = g_stack[i + 1];
        g_depth--;
    }
    g_notify = g_depth ? g_stack[g_depth - 1]->hwnd : NULL;
    if (GetCapture() == p->hwnd) ReleaseCapture();
    if (p->hwnd) {
        KillTimer(p->hwnd, TIMER_POPUP_GLASS);
        /* a menu or panel fades out; switching to the next menu bar menu and
           closing a submenu are instant, as on a Mac */
        bool fade = !p->parent && p->switch_to < 0 && p->shown_alpha > 0;
        if (fade && GetForegroundWindow() == p->hwnd && g_depth == 0 && app.last_app && IsWindow(app.last_app))
            SetForegroundWindow(app.last_app);
        if (fade && p->on_alpha) p->on_alpha(p, -1);   /* the owner fades its layers too */
        if (fade) popup_fade_out(p->hwnd, &p->cv, p->shown_alpha, popup_anim_seconds() * 0.75f);
        else DestroyWindow(p->hwnd);
    }
    p->hwnd = NULL;
    canvas_free(&p->cv);
    glass_free(&p->glass);
    image_free(&p->body);
    /* keep the keyboard with the parent */
    if (g_depth && !g_stack[g_depth - 1]->no_activate) SetForegroundWindow(g_stack[g_depth - 1]->hwnd);
}

/* ---------- animation ---------- */

float popup_anim_seconds(void)
{
    float ms = app.cfg.popup_speed;
    return ms < 1.f ? 0.f : ms / 1000.f;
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
    float secs = popup_anim_seconds();
    p->t = secs <= 0.f ? 1.f : fminf(1.f, fmaxf(p->t, p->open_from + (float)(elapsed / secs)));
}

/* window position and opacity at the current point of the open animation:
   it fades in and settles a few pixels towards where it opened from */
static void pose(Popup *p, int *x, int *y, int *alpha)
{
    float e = ease_out(p->t);
    float d = (p->plain || p->parent) ? 0.f : (1.f - e) * 7.f * p->s;
    int dx = 0, dy = 0;
    switch (p->place) {
    case POP_ABOVE: dy = (int)lroundf(d); break;
    case POP_RIGHT: dx = -(int)lroundf(d); break;
    case POP_LEFT:  dx = (int)lroundf(d); break;
    case POP_FULLSCREEN: break;
    default:        dy = -(int)lroundf(d); break;
    }
    *x = p->x + dx;
    *y = p->y + dy;
    *alpha = (int)lroundf(255.f * fminf(1.f, e * 1.15f));
}

static void animate_frame(Popup *p)
{
    int x, y, a;
    pose(p, &x, &y, &a);
    if (x == p->shown_at.x && y == p->shown_at.y && a == p->shown_alpha) return;
    if (a != p->shown_alpha) {
        if (!layered_pose(&p->cv, p->hwnd, x, y, a)) {
            p->dirty = true;
            return;
        }
    } else if (!SetWindowPos(p->hwnd, NULL, x, y, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
        return;
    }
    if (p->on_alpha && a != p->shown_alpha) p->on_alpha(p, a);
    p->shown_at.x = x;
    p->shown_at.y = y;
    p->shown_alpha = a;
}

/* ---------- fading out ---------- */

#define MAX_FADE 12
static struct { HWND h; Canvas canvas; int from, last_alpha; float secs; LARGE_INTEGER t0; } g_fade[MAX_FADE];
static int g_nfade;

void popup_fade_out(HWND h, Canvas *canvas, int from_alpha, float seconds)
{
    if (!h) return;
    LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
    SetWindowLongPtrW(h, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
    if (seconds <= 0.f || g_nfade >= MAX_FADE || from_alpha <= 0 || !canvas || !canvas->dc) {
        DestroyWindow(h);
        return;
    }
    g_fade[g_nfade].h = h;
    g_fade[g_nfade].canvas = *canvas;
    memset(canvas, 0, sizeof *canvas);
    g_fade[g_nfade].from = g_fade[g_nfade].last_alpha = from_alpha;
    g_fade[g_nfade].secs = seconds;
    QueryPerformanceCounter(&g_fade[g_nfade].t0);
    g_nfade++;
    app_wake();
}

bool popup_fading(void) { return g_nfade > 0; }

void popup_fade_tick(void)
{
    if (!g_nfade) return;
    static LARGE_INTEGER f;
    LARGE_INTEGER now;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&now);
    for (int i = 0; i < g_nfade;) {
        float t = (float)((double)(now.QuadPart - g_fade[i].t0.QuadPart) / (double)f.QuadPart) / g_fade[i].secs;
        if (t >= 1.f) {
            DestroyWindow(g_fade[i].h);
            canvas_free(&g_fade[i].canvas);
            g_fade[i] = g_fade[--g_nfade];
            continue;
        }
        float e = 1.f - t * t;
        int alpha = (int)lroundf((float)g_fade[i].from * e);
        if (alpha != g_fade[i].last_alpha &&
            layered_pose(&g_fade[i].canvas, g_fade[i].h, INT_MIN, INT_MIN, alpha))
            g_fade[i].last_alpha = alpha;
        i++;
    }
}

/* ---------- drawing ---------- */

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
    float center = p->ox + menu_tail_center(anchor, w, (p->radius + 12.f) * s);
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
    advance(p);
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
                ui_panel(c, &p->glass, p->x, p->y, p->ox, p->oy, p->w * p->s, p->h * p->s,
                         p->radius * p->s, p->s, app.dark, app.cfg.style == 4 ? 4 : p->menu_surface ? 1 : 0);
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
        u->consumed = false;
        p->draw(p, u);
        if (fabsf(p->w - w0) < 0.5f && fabsf(p->h - h0) < 0.5f) break;
        /* the content asked for another size: move, re-capture, draw again */
        layout(p);
        image_free(&p->body);
        if (p->plain || !app.cfg.fast_popups) capture(p);
        else if (app.cfg.style != 4) {
            p->glass.clean = false;
            SetTimer(p->hwnd, TIMER_POPUP_GLASS, 130, NULL);
        }
        w0 = p->w;
        h0 = p->h;
        u->pressed = u->released = false;
    }
    Ui *u = &p->ui;
    u->pressed = u->released = false;
    u->wheel = 0.f;
    u->key = 0;
    u->key_control = false;
    u->nchars = 0;
    int x, y, a;
    pose(p, &x, &y, &a);
    if (partial && x == p->shown_at.x && y == p->shown_at.y) {
        for (int i = 0; i < p->nclip && i < 4; i++) canvas_present_rect(&p->cv, p->hwnd, x, y, a, &p->clip[i]);
    } else {
        canvas_present_alpha(&p->cv, p->hwnd, x, y, a);
        p->painted = true;
    }
    if (p->on_alpha && a != p->shown_alpha) p->on_alpha(p, a);
    p->shown_at.x = x;
    p->shown_at.y = y;
    p->shown_alpha = a;
    p->dirty = false;
}

/* ---------- input ---------- */

static void paste(Ui *u)
{
    if (!OpenClipboard(NULL)) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    const wchar_t *t = h ? (const wchar_t *)GlobalLock(h) : NULL;
    for (int i = 0; t && t[i] && u->nchars < 63; i++)
        if (t[i] >= 32) u->chars[u->nchars++] = t[i];
    if (h) GlobalUnlock(h);
    CloseClipboard();
}

static void feed(Popup *p, const MSG *m)
{
    Ui *u = &p->ui;
    switch (m->message) {
    case WM_MOUSEMOVE:
        u->mx = (float)GET_X_LPARAM(m->lParam);
        u->my = (float)GET_Y_LPARAM(m->lParam);
        if (!p->tracking) {
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, p->hwnd, 0 };
            TrackMouseEvent(&tme);
            p->tracking = true;
        }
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
        u->down = u->pressed = true;
        SetCapture(p->hwnd);
        break;
    case WM_LBUTTONUP:
        u->mx = (float)GET_X_LPARAM(m->lParam);
        u->my = (float)GET_Y_LPARAM(m->lParam);
        u->down = false;
        u->released = true;
        if (GetCapture() == p->hwnd) ReleaseCapture();
        break;
    case WM_RBUTTONUP:
        u->pressed = u->released = true;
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
        if (m->wParam == 22) paste(u);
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

static void bar_switch(const MSG *m, bool click)
{
    Popup *root = g_stack[0];
    if (!root->bar || m->hwnd != root->bar || !root->bar_hit) {
        if (click) popup_cancel_all();
        return;
    }
    POINT pt = { GET_X_LPARAM(m->lParam), GET_Y_LPARAM(m->lParam) };
    ClientToScreen(m->hwnd, &pt);
    int el = root->bar_hit(pt, root->bar_ctx);
    if (el >= 0 && el != root->bar_current) {
        root->switch_to = el;
        popup_cancel_all();
    } else if (click) {
        popup_cancel_all();          /* the same item again closes it */
    }
}

static void pump(void)
{
    MSG m;
    while (g_depth && PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
        if (m.message == WM_QUIT) {
            PostQuitMessage((int)m.wParam);
            popup_cancel_all();
            return;
        }
        Popup *top = g_stack[g_depth - 1];
        Popup *tgt = find(m.hwnd);
        if (is_button_down(m.message)) {
            if (!tgt) {
                bar_switch(&m, true);
                continue;                    /* the click only closes the popups */
            }
            for (int i = g_depth - 1; i >= 0 && g_stack[i] != tgt; i--) {
                g_stack[i]->done = true;     /* a click in a parent closes its children */
                g_stack[i]->back = true;
            }
        }
        if (is_mouse(m.message)) {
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
            TranslateMessage(&m);
            feed(top, &m);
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

bool popup_step(Popup *p)
{
    if (p->done || !p->hwnd) return false;
    LONGLONG began = p->profile_start ? profile_tick() : 0;
    if (began && p->t < 1.f) {
        if (p->profile_prev_open) {
            LONGLONG delta = began - p->profile_prev_open;
            if (delta > p->profile_gap_max) p->profile_gap_max = delta;
        }
        p->profile_prev_open = began;
        p->profile_open_steps++;
    }
    if (p->dirty) {
        render(p);
        if (began && p->painted) {
            LONGLONG ended = profile_tick();
            if (!p->profile_first) p->profile_first = ended;
            if (ended - began > p->profile_render_max) p->profile_render_max = ended - began;
            p->profile_renders++;
        }
    } else if (p->t < 1.f) { advance(p); animate_frame(p); }
    if (p->done) return false;

    /* a submenu closes when the pointer rests on another row of its parent */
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

    bool anim = p->t < 1.f || p->vsync || app_busy();
    if (anim) {
        app_frame_now();
        /* DwmFlush paces us to the display's refresh; pad the frame only when
           it came back almost at once. GetTickCount64 cannot be used here:
           its ~15.6 ms granularity is coarser than a single frame on fast
           displays, so it never moves during DwmFlush and a whole extra tick
           of sleep gets added to every frame - half the refresh rate. */
        static LARGE_INTEGER freq;
        if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
        LARGE_INTEGER t0, t1;
        QueryPerformanceCounter(&t0);
        if (FAILED(DwmFlush())) {
            Sleep(8);
        } else {
            QueryPerformanceCounter(&t1);
            if ((double)(t1.QuadPart - t0.QuadPart) / (double)freq.QuadPart < 0.0005) Sleep(1);
        }
    } else {
        DWORD timeout = p->ui.again ? 33u : p->tick_ms > 0 ? (DWORD)p->tick_ms : INFINITE;
        if (p->parent && timeout > 60u) timeout = 60u;
        DWORD r = MsgWaitForMultipleObjectsEx(0, NULL, timeout, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (r == WAIT_TIMEOUT) p->dirty = true;
    }
    if (p->ui.again) p->dirty = true;
    pump();
    return !p->done;
}

int popup_run(Popup *p)
{
    if (!popup_open(p)) return 0;
    while (popup_step(p)) {}
    popup_close(p);
    return p->result;
}
