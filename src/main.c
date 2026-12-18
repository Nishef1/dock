/*
 * main.c - LiteDock: window, input, layout, animation and the frame loop.
 *
 * Two top-level windows make up the dock:
 *   backdrop  a plain popup the size of the dock's shelf that DWM blurs
 *             (Windows 10/11 blur or acrylic behind), clipped to rounded corners;
 *   dock      a per-pixel-alpha layered window, owned by the backdrop so it
 *             always sits right above it, where everything is drawn.
 *
 * The loop is event driven. While something moves we render once per display
 * refresh (DwmFlush paces us to vsync, 60/120/144 Hz alike); the moment all
 * animations settle we block in MsgWaitForMultipleObjects and use no CPU.
 */
#include "dock.h"
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <math.h>
#include <string.h>
#include <wchar.h>
#include <stdio.h>

#define WM_APP_APPBAR   (WM_APP + 1)
#define TIMER_SCAN      1
#define TIMER_HIDE      2
#define TIMER_RELOAD    3
#define TIMER_AUTOHIDE0 4

#define BOUNCE_DUR      0.9f
#define PI_F            3.14159265f

enum {
    ID_OPEN = 100, ID_SHOWFOLDER, ID_PIN, ID_UNPIN, ID_QUIT_APP,
    ID_AUTOHIDE, ID_MAGNIFY, ID_STARTUP, ID_EDIT, ID_RELOAD, ID_EXIT
};

/* undocumented but stable since Windows 10: blur / acrylic behind a window */
typedef struct AccentPolicy { int state; int flags; DWORD gradient; int anim; } AccentPolicy;
typedef struct WinCompAttrData { int attrib; PVOID data; SIZE_T size; } WinCompAttrData;
typedef BOOL (WINAPI *SetWindowCompositionAttributeFn)(HWND, WinCompAttrData *);

typedef struct Slot {
    int   item;        /* index into items, -1 for the automatic separator */
    bool  sep;
    float presence;
    float base_x, base_w;
    float x, w;        /* magnified slot */
    float size;        /* icon size inside the slot */
} Slot;

typedef struct Theme {
    Rgba shelf, border, dot, sep, pill, pill_border, text;
    float shadow;
} Theme;

static struct {
    HINSTANCE inst;
    HWND      hwnd, backdrop;
    Config    cfg;
    Item      items[DOCK_MAX_ITEMS];
    int       count;
    Canvas    cv;

    float scale;
    RECT  mon, work;
    int   win_x, win_y, win_w, win_h;
    int   icon_px;

    /* metrics in physical pixels */
    float B, M, gap, pad, shelf_h, radius, sep_w, margin, label_h, bounce_h, shadow;

    /* interaction + animation */
    bool  hovering, tracking, menu_open, animating, dirty;
    float mouse_x, hover_amt, hide_amt, hide_target;
    int   hot, pressed;
    bool  fs_hidden;

    /* last layout */
    Slot  slots[DOCK_MAX_ITEMS + 1];
    int   nslots;
    float shelf_x, shelf_w;

    Theme theme;
    bool  dark;

    /* backdrop window state */
    bool  bd_visible;
    int   bd_x, bd_y, bd_w, bd_h;

    /* app bar (reserve_space) */
    bool  appbar;
    RECT  appbar_rc;

    /* config file watching */
    wchar_t  cfg_path[MAX_PATH];
    wchar_t  cfg_dir[MAX_PATH];
    FILETIME cfg_time;
    HANDLE   dir_change;

    /* label cache */
    Mask    label;
    wchar_t label_text[128];

    UINT  msg_shellhook, msg_taskbar;
    HWINEVENTHOOK hook_fg, hook_loc;
    LARGE_INTEGER freq, last;
} g;

static void update_geometry(void);
static void render(void);

/* ---------- small helpers ---------- */

static UINT dpi_for_window(HWND h)
{
    typedef UINT (WINAPI *Fn)(HWND);
    static Fn fn;
    static bool tried;
    if (!tried) {
        tried = true;
        fn = (Fn)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    }
    if (fn && h) {
        UINT d = fn(h);
        if (d) return d;
    }
    HDC dc = GetDC(NULL);
    int d = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(NULL, dc);
    return (UINT)(d > 0 ? d : 96);
}

static void enable_per_monitor_dpi(void)
{
    typedef BOOL (WINAPI *Fn)(HANDLE);
    Fn fn = (Fn)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext");
    if (fn && fn((HANDLE)(INT_PTR)-4)) return;   /* PER_MONITOR_AWARE_V2 */
    SetProcessDPIAware();
}

static bool system_is_dark(void)
{
    DWORD v = 1, sz = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, NULL, &v, &sz) == ERROR_SUCCESS)
        return v == 0;
    return false;
}

static float approach(float v, float target, float dt, float tau)
{
    float k = 1.f - expf(-dt / tau);
    v += (target - v) * k;
    if (fabsf(target - v) < 0.002f) return target;
    g.animating = true;
    return v;
}

static float bounce_offset(float t)
{
    if (t < 0.f || t >= BOUNCE_DUR) return 0.f;
    float per = BOUNCE_DUR * 0.5f;
    int k = (int)(t / per);
    float f = (t - (float)k * per) / per;
    float amp = k == 0 ? 1.f : 0.42f;
    return amp * 4.f * f * (1.f - f);           /* a ballistic arc */
}

static bool is_shell_path(const wchar_t *p)
{
    return _wcsnicmp(p, L"shell:", 6) == 0 || (p[0] == L':' && p[1] == L':');
}

/* ---------- theme ---------- */

static void update_theme(void)
{
    g.dark = g.cfg.theme == THEME_DARK || (g.cfg.theme == THEME_AUTO && system_is_dark());
    bool glass = g.cfg.backdrop != BACKDROP_NONE;
    Theme *t = &g.theme;
    if (g.dark) {
        t->shelf       = (Rgba){ 0.11f, 0.11f, 0.12f, glass ? 0.42f : 0.82f };
        t->border      = (Rgba){ 1.f, 1.f, 1.f, 0.16f };
        t->dot         = (Rgba){ 1.f, 1.f, 1.f, 0.80f };
        t->sep         = (Rgba){ 1.f, 1.f, 1.f, 0.22f };
        t->pill        = (Rgba){ 0.15f, 0.15f, 0.16f, 0.94f };
        t->pill_border = (Rgba){ 1.f, 1.f, 1.f, 0.12f };
        t->text        = (Rgba){ 0.96f, 0.96f, 0.97f, 1.f };
        t->shadow      = 0.32f;
    } else {
        t->shelf       = (Rgba){ 1.f, 1.f, 1.f, glass ? 0.30f : 0.74f };
        t->border      = (Rgba){ 0.f, 0.f, 0.f, 0.11f };
        t->dot         = (Rgba){ 0.08f, 0.08f, 0.09f, 0.72f };
        t->sep         = (Rgba){ 0.f, 0.f, 0.f, 0.18f };
        t->pill        = (Rgba){ 0.97f, 0.97f, 0.97f, 0.95f };
        t->pill_border = (Rgba){ 0.f, 0.f, 0.f, 0.12f };
        t->text        = (Rgba){ 0.10f, 0.10f, 0.11f, 1.f };
        t->shadow      = 0.20f;
    }

    /* backdrop: blur / acrylic behind, no Windows 11 corner rounding or border */
    SetWindowCompositionAttributeFn fn = (SetWindowCompositionAttributeFn)(void *)
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute");
    if (fn && g.backdrop) {
        AccentPolicy ap = { 0, 0, 0, 0 };
        ap.state = g.cfg.backdrop == BACKDROP_ACRYLIC ? 4 : (g.cfg.backdrop == BACKDROP_BLUR ? 3 : 0);
        ap.gradient = g.dark ? 0x30201E1Eu : 0x30F4F2F2u;   /* AABBGGRR tint for acrylic */
        WinCompAttrData d = { 19 /* WCA_ACCENT_POLICY */, &ap, sizeof ap };
        fn(g.backdrop, &d);
    }
    if (g.backdrop) {
        DWORD pref = 1;                 /* DWMWCP_DONOTROUND */
        DwmSetWindowAttribute(g.backdrop, 33, &pref, sizeof pref);
        COLORREF none = 0xFFFFFFFEu;    /* DWMWA_COLOR_NONE */
        DwmSetWindowAttribute(g.backdrop, 34, &none, sizeof none);
    }
    g.label_text[0] = 0;                /* re-render the label in new colours */
    g.dirty = true;
}

/* ---------- metrics and layout ---------- */

static void compute_metrics(void)
{
    float s = g.scale;
    g.B        = roundf(g.cfg.icon_size * s);
    g.M        = g.cfg.magnify ? roundf(g.cfg.max_size * s) : g.B;
    g.gap      = g.cfg.spacing * s;
    g.pad      = roundf(g.B * 0.15f + 3.f * s);
    g.shelf_h  = g.B + 2.f * g.pad;
    g.radius   = roundf(g.shelf_h * 0.30f);
    g.sep_w    = roundf(14.f * s);
    g.margin   = roundf(g.cfg.bottom_margin * s);
    g.label_h  = roundf(26.f * s);
    g.bounce_h = roundf(g.B * 0.55f);
    g.shadow   = roundf(16.f * s);
}

static void build_slots(void)
{
    g.nslots = 0;
    bool any_pinned_app = false, auto_sep = false;
    float unpinned_presence = 0.f;
    for (int i = 0; i < g.count; i++)
        if (!g.items[i].pinned && g.items[i].presence > unpinned_presence)
            unpinned_presence = g.items[i].presence;

    for (int i = 0; i < g.count; i++) {
        Item *it = &g.items[i];
        if (it->presence <= 0.001f) continue;
        if (!it->pinned && !auto_sep && any_pinned_app) {
            auto_sep = true;
            Slot *s = &g.slots[g.nslots++];
            memset(s, 0, sizeof *s);
            s->item = -1;
            s->sep = true;
            s->presence = unpinned_presence;
        }
        if (it->pinned && it->kind == ITEM_APP) any_pinned_app = true;
        Slot *s = &g.slots[g.nslots++];
        memset(s, 0, sizeof *s);
        s->item = i;
        s->sep = it->kind == ITEM_SEPARATOR;
        s->presence = it->presence;
    }
}

static float falloff(float d, float range)
{
    if (d >= range) return 0.f;
    return 0.5f * (1.f + cosf(PI_F * d / range));
}

/*
 * Lay the slots out around `center`. With magnification the icon under the
 * cursor stays under the cursor (the point of the dock below the pointer is
 * kept fixed) and the neighbours are pushed outward, like macOS.
 * Returns the shelf's left edge and width.
 */
static void layout(float center, float hover, float mouse_x, bool clamp,
                   float *shelf_x, float *shelf_w)
{
    float hpad = g.pad - g.gap * 0.5f;
    float inner0 = 0.f;
    for (int i = 0; i < g.nslots; i++) {
        Slot *s = &g.slots[i];
        s->base_w = s->sep ? g.sep_w * s->presence : (g.B + g.gap) * s->presence;
        inner0 += s->base_w;
    }
    float W0 = inner0 + 2.f * hpad;
    float X0 = center - W0 * 0.5f;

    float x = X0 + hpad, inner = 0.f;
    float range = g.cfg.magnify_range * (g.B + g.gap);
    bool magnify = hover > 0.f && g.M > g.B;
    for (int i = 0; i < g.nslots; i++) {
        Slot *s = &g.slots[i];
        s->base_x = x;
        x += s->base_w;
        if (s->sep) {
            s->w = s->base_w;
            s->size = 0.f;
        } else {
            float f = magnify ? falloff(fabsf(mouse_x - (s->base_x + s->base_w * 0.5f)), range) * hover : 0.f;
            s->size = (g.B + (g.M - g.B) * f) * s->presence;
            s->w = s->size + g.gap * s->presence;
        }
        inner += s->w;
    }
    float W = inner + 2.f * hpad;

    float start = X0;
    if (magnify) {
        float rel = mouse_x - (X0 + hpad), acc_b = 0.f, acc_m = 0.f, mapped;
        if (rel <= 0.f) {
            mapped = rel;
        } else {
            mapped = acc_m + rel;     /* past the end: shift by the full growth */
            for (int i = 0; i < g.nslots; i++) {
                Slot *s = &g.slots[i];
                if (rel < acc_b + s->base_w) {
                    float t = s->base_w > 0.f ? (rel - acc_b) / s->base_w : 0.f;
                    mapped = acc_m + t * s->w;
                    break;
                }
                acc_b += s->base_w;
                acc_m += s->w;
                mapped = acc_m + (rel - acc_b);
            }
        }
        start = mouse_x - mapped - hpad;
    }
    if (clamp) {
        float lo = g.shadow, hi = (float)g.win_w - W - g.shadow;
        if (hi < lo) start = ((float)g.win_w - W) * 0.5f;
        else start = clampf(start, lo, hi);
    }

    x = start + hpad;
    for (int i = 0; i < g.nslots; i++) {
        g.slots[i].x = x;
        x += g.slots[i].w;
    }
    *shelf_x = start;
    *shelf_w = W;
}

/* widest the dock can get while magnified, so the window never needs resizing mid-hover */
static float needed_width(void)
{
    /* plan for every item fully present; keep the live layout intact */
    static Slot keep[DOCK_MAX_ITEMS + 1];
    int keep_n = g.nslots;
    memcpy(keep, g.slots, sizeof(Slot) * (size_t)keep_n);
    float saved[DOCK_MAX_ITEMS];
    for (int i = 0; i < g.count; i++) {
        saved[i] = g.items[i].presence;
        g.items[i].presence = 1.f;
    }
    build_slots();
    float sx, sw;
    layout(0.f, 0.f, 0.f, false, &sx, &sw);
    float left = sx, right = sx + sw, overhang = 0.f;
    if (g.M > g.B) {
        float step = g.B * 0.25f;
        for (float u = left - g.B; u <= right + g.B; u += step) {
            layout(0.f, 1.f, u, false, &sx, &sw);
            overhang = fmaxf(overhang, fmaxf(left - sx, (sx + sw) - right));
        }
    }
    for (int i = 0; i < g.count; i++) g.items[i].presence = saved[i];
    memcpy(g.slots, keep, sizeof(Slot) * (size_t)keep_n);
    g.nslots = keep_n;
    return (right - left) + 2.f * overhang + 2.f * g.shadow + 4.f;
}

static int hit_test(int x)
{
    for (int i = 0; i < g.nslots; i++) {
        const Slot *s = &g.slots[i];
        if (s->sep || s->item < 0) continue;
        if ((float)x >= s->x && (float)x < s->x + s->w) return s->item;
    }
    return -1;
}

/* ---------- icons ---------- */

static void load_missing_icons(void)
{
    for (int i = 0; i < g.count; i++) {
        Item *it = &g.items[i];
        if (it->kind != ITEM_APP || it->has_icon) continue;
        it->has_icon = icon_load(it->path, g.icon_px, &it->icon);
    }
}

static void reload_all_icons(void)
{
    for (int i = 0; i < g.count; i++) {
        icon_free(&g.items[i].icon);
        g.items[i].has_icon = false;
    }
    load_missing_icons();
}

/* ---------- app bar: optionally keep maximised windows clear of the dock ---------- */

static void appbar_update(void)
{
    bool want = g.cfg.reserve_space && !g.cfg.autohide;
    APPBARDATA abd;
    memset(&abd, 0, sizeof abd);
    abd.cbSize = sizeof abd;
    abd.hWnd = g.hwnd;
    if (want && !g.appbar) {
        abd.uCallbackMessage = WM_APP_APPBAR;
        g.appbar = SHAppBarMessage(ABM_NEW, &abd) != 0;
    } else if (!want && g.appbar) {
        SHAppBarMessage(ABM_REMOVE, &abd);
        g.appbar = false;
    }
    if (!g.appbar) return;
    int reserve = (int)(g.shelf_h + 2.f * g.margin);
    abd.uEdge = ABE_BOTTOM;
    abd.rc = g.mon;
    abd.rc.top = abd.rc.bottom - reserve;
    SHAppBarMessage(ABM_QUERYPOS, &abd);
    abd.rc.top = abd.rc.bottom - reserve;
    SHAppBarMessage(ABM_SETPOS, &abd);
    g.appbar_rc = abd.rc;
}

/* ---------- geometry ---------- */

static void update_geometry(void)
{
    POINT origin = { 0, 0 };
    HMONITOR hm = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi;
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(hm, &mi);
    g.mon = mi.rcMonitor;
    g.work = mi.rcWork;

    g.scale = (float)dpi_for_window(g.hwnd) / 96.f;
    compute_metrics();

    int want_px = (int)ceilf(g.M);
    if (want_px != g.icon_px) {
        g.icon_px = want_px;
        reload_all_icons();
    } else {
        load_missing_icons();
    }

    appbar_update();
    if (g.appbar) {     /* our reservation shrinks the work area; sit inside it */
        GetMonitorInfoW(hm, &mi);
        g.work = mi.rcWork;
    }

    int mw = g.mon.right - g.mon.left;
    int w = (int)ceilf(needed_width());
    if (w > mw) w = mw;
    int h = (int)ceilf(g.margin + g.shelf_h + (g.M - g.B) + g.bounce_h + 10.f * g.scale + g.label_h + 6.f * g.scale);
    int bottom = g.appbar ? g.appbar_rc.bottom : g.work.bottom;
    int x = (g.mon.left + g.mon.right) / 2 - w / 2;
    int y = bottom - h;

    g.mouse_x -= (float)(x - g.win_x);   /* keep the pointer anchored across a move */
    g.win_x = x;
    g.win_y = y;
    g.win_w = w;
    g.win_h = h;
    canvas_resize(&g.cv, w, h);
    g.dirty = true;
}

/* ---------- backdrop window ---------- */

static void place_backdrop(float x, float y, float w, float h, bool show)
{
    if (g.cfg.backdrop == BACKDROP_NONE || g.fs_hidden || w < 4.f || h < 4.f) show = false;
    if (!show) {
        if (g.bd_visible) {
            ShowWindow(g.backdrop, SW_HIDE);
            g.bd_visible = false;
        }
        return;
    }
    /* inset by a pixel so the blur never peeks past the anti-aliased edge */
    int L = g.win_x + (int)lroundf(x) + 1;
    int T = g.win_y + (int)lroundf(y) + 1;
    int W = (int)lroundf(w) - 2;
    int H = (int)lroundf(h) - 2;
    bool resized = W != g.bd_w || H != g.bd_h;
    if (resized) {
        int d = (int)(g.radius * 2.f) - 2;
        HRGN rgn = CreateRoundRectRgn(0, 0, W + 1, H + 1, d, d);
        SetWindowRgn(g.backdrop, rgn, FALSE);
    }
    if (resized || !g.bd_visible || L != g.bd_x || T != g.bd_y) {
        SetWindowPos(g.backdrop, NULL, L, T, W, H,
                     SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER |
                     (g.bd_visible ? 0 : SWP_SHOWWINDOW));
    }
    g.bd_x = L; g.bd_y = T; g.bd_w = W; g.bd_h = H;
    g.bd_visible = true;
}

/* ---------- rendering ---------- */

static void render(void)
{
    Canvas *c = &g.cv;
    if (!c->px) return;
    canvas_clear(c);
    build_slots();

    float sx, sw;
    layout((float)g.win_w * 0.5f, g.hover_amt, g.mouse_x, true, &sx, &sw);
    g.shelf_x = sx;
    g.shelf_w = sw;

    const Theme *t = &g.theme;
    float off = g.hide_amt * (g.shelf_h + g.margin + g.shadow);
    float sy = (float)g.win_h - g.margin - g.shelf_h + off;
    float icon_bottom = sy + g.shelf_h - g.pad;
    bool hidden = g.hide_amt > 0.995f;

    g.hot = g.hovering ? hit_test((int)g.mouse_x) : -1;

    if (!hidden && g.nslots > 0) {
        canvas_rrect_shadow(c, sx, sy, sw, g.shelf_h, g.radius, g.shadow, 3.f * g.scale, t->shadow);
        canvas_rrect(c, sx, sy, sw, g.shelf_h, g.radius, t->shelf, t->border, fmaxf(1.f, g.scale));

        /* an invisible (alpha 1/255) band keeps the pointer "on" the dock
           while it moves over the magnified icons, as on macOS */
        if (g.hovering && g.M > g.B) {
            float top = icon_bottom - g.M - 4.f * g.scale;
            canvas_fill_rect(c, sx, top, sw, sy - top, (Rgba){ 0.f, 0.f, 0.f, 1.f / 255.f });
        }

        for (int i = 0; i < g.nslots; i++) {
            const Slot *s = &g.slots[i];
            if (s->sep) {
                float lx = s->x + s->w * 0.5f - 0.5f * g.scale;
                float lh = g.shelf_h - 2.f * g.pad * 1.1f;
                Rgba col = t->sep;
                col.a *= s->presence;
                canvas_fill_rect(c, lx, sy + (g.shelf_h - lh) * 0.5f, fmaxf(1.f, g.scale), lh, col);
                continue;
            }
            const Item *it = &g.items[s->item];
            float ix = s->x + (s->w - s->size) * 0.5f;
            float iy = icon_bottom - s->size - bounce_offset(it->bounce_t) * g.bounce_h;
            float bright = (g.pressed == s->item && g.hot == s->item) ? 0.70f : 1.f;
            const Image *img = it->has_icon ? icon_pick(&it->icon, s->size) : NULL;
            if (img)
                canvas_image(c, img, ix, iy, s->size, s->presence, bright);
            else
                canvas_rrect(c, ix + s->size * 0.08f, iy + s->size * 0.08f, s->size * 0.84f, s->size * 0.84f,
                             s->size * 0.22f, (Rgba){ 0.55f, 0.57f, 0.62f, 0.9f * s->presence },
                             (Rgba){ 0, 0, 0, 0 }, 0.f);

            if (it->nwin > 0) {
                float r = fmaxf(1.6f, 2.f * g.scale);
                float cx = ix + s->size * 0.5f;
                float cy = sy + g.shelf_h - g.pad * 0.45f;
                Rgba col = t->dot;
                col.a *= s->presence;
                canvas_rrect(c, cx - r, cy - r, 2.f * r, 2.f * r, r, col, col, 0.f);
            }
        }

        /* label above the hovered icon */
        if (g.cfg.labels && g.hot >= 0 && g.hover_amt > 0.05f && g.pressed < 0) {
            const Item *it = &g.items[g.hot];
            if (wcscmp(g.label_text, it->label) != 0) {
                mask_free(&g.label);
                wcsncpy(g.label_text, it->label, 127);
                g.label_text[127] = 0;
                text_mask(it->label, (int)roundf(13.f * g.scale), &g.label);
            }
            const Slot *hs = NULL;
            for (int i = 0; i < g.nslots; i++)
                if (g.slots[i].item == g.hot) hs = &g.slots[i];
            if (hs && g.label.a) {
                float padx = 11.f * g.scale;
                float pw = (float)g.label.w + 2.f * padx, ph = g.label_h;
                float cx = hs->x + hs->w * 0.5f;
                float top = icon_bottom - hs->size - bounce_offset(it->bounce_t) * g.bounce_h;
                float px = clampf(cx - pw * 0.5f, 2.f, (float)g.win_w - pw - 2.f);
                float py = fmaxf(2.f, top - 9.f * g.scale - ph);
                float a = clampf(g.hover_amt * 1.4f - 0.2f, 0.f, 1.f);
                Rgba pill = t->pill, pb = t->pill_border, tx = t->text;
                pill.a *= a; pb.a *= a; tx.a *= a;
                canvas_rrect_shadow(c, px, py, pw, ph, 7.f * g.scale, 8.f * g.scale, 2.f * g.scale, 0.18f * a);
                canvas_rrect(c, px, py, pw, ph, 7.f * g.scale, pill, pb, fmaxf(1.f, g.scale));
                canvas_mask(c, &g.label, (int)lroundf(px + padx),
                            (int)lroundf(py + (ph - (float)g.label.h) * 0.5f), tx);
            }
        }
    }

    /* auto-hide: a 2 px invisible strip at the screen edge brings the dock back */
    if (g.cfg.autohide) {
        float bw = fmaxf(sw, g.B * 3.f);
        canvas_fill_rect(c, (float)g.win_w * 0.5f - bw * 0.5f, (float)g.win_h - 2.f, bw, 2.f,
                         (Rgba){ 0.f, 0.f, 0.f, 1.f / 255.f });
    }

    GdiFlush();
    POINT dst = { g.win_x, g.win_y }, src = { 0, 0 };
    SIZE sz = { c->w, c->h };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
    UpdateLayeredWindow(g.hwnd, NULL, &dst, &sz, c->dc, &src, 0, &bf, ULW_ALPHA);

    place_backdrop(sx, sy, sw, g.shelf_h, !hidden && g.nslots > 0 && off < g.shelf_h);
    g.dirty = false;
}

/* ---------- animation tick ---------- */

static void tick(float dt)
{
    g.animating = false;
    g.hover_amt = approach(g.hover_amt, g.hovering ? 1.f : 0.f, dt, g.hovering ? 0.055f : 0.11f);
    g.hide_amt = approach(g.hide_amt, g.hide_target, dt, 0.085f);

    bool removed = false;
    int w = 0;
    for (int i = 0; i < g.count; i++) {
        Item *it = &g.items[i];
        it->presence = approach(it->presence, it->presence_target, dt, 0.09f);
        if (it->bounce_t >= 0.f) {
            it->bounce_t += dt;
            if (it->bounce_t >= BOUNCE_DUR) it->bounce_t = -1.f;
            else g.animating = true;
        }
        if (!it->pinned && !it->alive && it->presence <= 0.f) {
            icon_free(&it->icon);
            removed = true;
            continue;
        }
        if (w != i) g.items[w] = *it;
        w++;
    }
    g.count = w;
    if (removed) {
        g.hot = g.pressed = -1;
        update_geometry();
    }
}

/* ---------- running apps ---------- */

static void scan_apps(bool animate)
{
    ScanResult r = apps_scan(g.items, &g.count, DOCK_MAX_ITEMS, g.cfg.show_running, g.hwnd, g.backdrop);
    if (r.added && g.icon_px > 0) {
        load_missing_icons();
        update_geometry();
    }
    if (!animate)
        for (int i = 0; i < g.count; i++) g.items[i].presence = g.items[i].presence_target;
    if (r.changed) {
        g.dirty = true;
        g.animating = true;
    }
}

static void start_bounce(Item *it)
{
    if (!g.cfg.bounce) return;
    it->bounce_t = 0.f;
    g.animating = true;
}

/* ---------- full-screen detection ---------- */

static void set_fullscreen_hidden(bool fs)
{
    if (fs == g.fs_hidden) return;
    g.fs_hidden = fs;
    if (fs) {
        ShowWindow(g.hwnd, SW_HIDE);
        place_backdrop(0, 0, 0, 0, false);
    } else {
        ShowWindow(g.hwnd, SW_SHOWNOACTIVATE);
        g.dirty = true;
    }
}

static void check_fullscreen(void)
{
    bool fs = false;
    HWND fg = GetForegroundWindow();
    if (g.cfg.hide_on_fullscreen && fg && fg != g.hwnd && fg != g.backdrop &&
        fg != GetShellWindow() && fg != GetDesktopWindow() && !IsZoomed(fg)) {
        wchar_t cls[64] = L"";
        GetClassNameW(fg, cls, 64);
        if (wcscmp(cls, L"WorkerW") && wcscmp(cls, L"Progman")) {
            POINT origin = { 0, 0 };
            RECT r;
            if (MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) == MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY) &&
                GetWindowRect(fg, &r))
                fs = r.left <= g.mon.left && r.top <= g.mon.top &&
                     r.right >= g.mon.right && r.bottom >= g.mon.bottom;
        }
    }
    set_fullscreen_hidden(fs);
}

static void CALLBACK on_win_event(HWINEVENTHOOK hook, DWORD ev, HWND h, LONG obj, LONG child,
                                  DWORD thread, DWORD time);

static void watch_foreground_moves(HWND fg)
{
    if (g.hook_loc) {
        UnhookWinEvent(g.hook_loc);
        g.hook_loc = NULL;
    }
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    if (pid && pid != GetCurrentProcessId())
        g.hook_loc = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, NULL,
                                     on_win_event, pid, 0, WINEVENT_OUTOFCONTEXT);
}

static void CALLBACK on_win_event(HWINEVENTHOOK hook, DWORD ev, HWND h, LONG obj, LONG child,
                                  DWORD thread, DWORD time)
{
    (void)hook; (void)thread; (void)time;
    if (ev == EVENT_SYSTEM_FOREGROUND) {
        watch_foreground_moves(h);
        check_fullscreen();
    } else if (ev == EVENT_OBJECT_LOCATIONCHANGE && obj == OBJID_WINDOW && child == CHILDID_SELF &&
               h == GetForegroundWindow()) {
        check_fullscreen();
    }
}

/* ---------- config ---------- */

static bool file_time(const wchar_t *path, FILETIME *ft)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &d)) return false;
    *ft = d.ftLastWriteTime;
    return true;
}

static void choose_config_path(void)
{
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    wchar_t *s = wcsrchr(exe, L'\\');
    if (s) *s = 0;
    swprintf(g.cfg_path, MAX_PATH, L"%ls\\dock.ini", exe);
    if (GetFileAttributesW(g.cfg_path) == INVALID_FILE_ATTRIBUTES && !config_write_default(g.cfg_path)) {
        /* exe folder not writable: fall back to %APPDATA%\LiteDock */
        wchar_t app[MAX_PATH];
        if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, app))) {
            swprintf(g.cfg_path, MAX_PATH, L"%ls\\LiteDock", app);
            CreateDirectoryW(g.cfg_path, NULL);
            swprintf(g.cfg_path, MAX_PATH, L"%ls\\LiteDock\\dock.ini", app);
            if (GetFileAttributesW(g.cfg_path) == INVALID_FILE_ATTRIBUTES) config_write_default(g.cfg_path);
        }
    }
    wcsncpy(g.cfg_dir, g.cfg_path, MAX_PATH - 1);
    s = wcsrchr(g.cfg_dir, L'\\');
    if (s) *s = 0;
}

static void reload_config(bool first)
{
    static Item old[DOCK_MAX_ITEMS];
    int oldn = g.count;
    memcpy(old, g.items, sizeof(Item) * (size_t)oldn);

    Config c;
    int n = 0;
    if (!config_load(g.cfg_path, &c, g.items, &n, DOCK_MAX_ITEMS)) {
        if (!first) {               /* keep what we have if the file is unreadable */
            memcpy(g.items, old, sizeof(Item) * (size_t)oldn);
            return;
        }
        config_defaults(&c);
        n = 0;
    }
    for (int i = 0; i < n; i++) {
        Item *it = &g.items[i];
        item_resolve(it);
        for (int j = 0; j < oldn; j++)   /* reuse already decoded icons */
            if (old[j].has_icon && !_wcsicmp(old[j].path, it->path)) {
                it->icon = old[j].icon;
                it->has_icon = true;
                old[j].has_icon = false;
                break;
            }
    }
    for (int j = 0; j < oldn; j++)
        if (old[j].has_icon) icon_free(&old[j].icon);

    bool icon_size_changed = (c.max_size != g.cfg.max_size || c.icon_size != g.cfg.icon_size ||
                              c.magnify != g.cfg.magnify);
    g.cfg = c;
    g.count = n;
    file_time(g.cfg_path, &g.cfg_time);
    if (icon_size_changed && !first) g.icon_px = 0;

    scan_apps(false);
    update_theme();
    update_geometry();
    g.hide_target = 0.f;
    if (g.cfg.autohide) SetTimer(g.hwnd, TIMER_AUTOHIDE0, 1200, NULL);
    else KillTimer(g.hwnd, TIMER_HIDE);
    check_fullscreen();
    g.dirty = true;
}

/* ---------- start with Windows ---------- */

static const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

static bool startup_enabled(void)
{
    DWORD sz = 0;
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, DOCK_NAME, RRF_RT_REG_SZ, NULL, NULL, &sz) == ERROR_SUCCESS;
}

static void startup_toggle(void)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (startup_enabled()) {
        RegDeleteValueW(k, DOCK_NAME);
    } else {
        wchar_t exe[MAX_PATH], cmd[MAX_PATH + 4];
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        swprintf(cmd, MAX_PATH + 4, L"\"%ls\"", exe);
        RegSetValueExW(k, DOCK_NAME, 0, REG_SZ, (const BYTE *)cmd, (DWORD)((wcslen(cmd) + 1) * sizeof(wchar_t)));
    }
    RegCloseKey(k);
}

/* ---------- context menu ---------- */

static void show_menu(int idx)
{
    HMENU m = CreatePopupMenu();
    Item *it = (idx >= 0 && idx < g.count && g.items[idx].kind == ITEM_APP) ? &g.items[idx] : NULL;
    if (it) {
        AppendMenuW(m, MF_STRING | MF_GRAYED, 0, it->label);
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, ID_OPEN, it->nwin ? L"New window" : L"Open");
        if (!is_shell_path(it->path)) AppendMenuW(m, MF_STRING, ID_SHOWFOLDER, L"Show in File Explorer");
        AppendMenuW(m, MF_STRING, it->pinned ? ID_UNPIN : ID_PIN, it->pinned ? L"Remove from Dock" : L"Keep in Dock");
        if (it->nwin) AppendMenuW(m, MF_STRING, ID_QUIT_APP, L"Quit");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    }
    AppendMenuW(m, MF_STRING | (g.cfg.autohide ? MF_CHECKED : 0), ID_AUTOHIDE, L"Auto-hide");
    AppendMenuW(m, MF_STRING | (g.cfg.magnify ? MF_CHECKED : 0), ID_MAGNIFY, L"Magnification");
    AppendMenuW(m, MF_STRING | (startup_enabled() ? MF_CHECKED : 0), ID_STARTUP, L"Start with Windows");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_EDIT, L"Edit settings\x2026");
    AppendMenuW(m, MF_STRING, ID_RELOAD, L"Reload settings");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_EXIT, L"Quit LiteDock");

    float cx = (float)g.win_w * 0.5f;
    for (int i = 0; i < g.nslots; i++)
        if (g.slots[i].item == idx) cx = g.slots[i].x + g.slots[i].w * 0.5f;
    POINT pt = { g.win_x + (int)cx, g.win_y + (int)((float)g.win_h - g.margin - g.shelf_h - 6.f * g.scale) };

    HWND prev = GetForegroundWindow();
    g.menu_open = true;
    SetForegroundWindow(g.hwnd);
    int cmd = (int)TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN |
                                       TPM_CENTERALIGN | TPM_NONOTIFY, pt.x, pt.y, g.hwnd, NULL);
    PostMessageW(g.hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
    g.menu_open = false;
    if (prev && IsWindow(prev)) SetForegroundWindow(prev);

    wchar_t buf[DOCK_PATH_CAP + 16];
    switch (cmd) {
    case ID_OPEN:
        if (it && launch_item(it)) start_bounce(it);
        break;
    case ID_SHOWFOLDER:
        if (it) {
            swprintf(buf, DOCK_PATH_CAP + 16, L"/select,\"%ls\"", it->path);
            ShellExecuteW(NULL, L"open", L"explorer.exe", buf, NULL, SW_SHOWNORMAL);
        }
        break;
    case ID_PIN:
        if (it) config_pin(g.cfg_path, it->path);
        SetTimer(g.hwnd, TIMER_RELOAD, 60, NULL);
        break;
    case ID_UNPIN:
        if (it) config_unpin(g.cfg_path, it->path);
        SetTimer(g.hwnd, TIMER_RELOAD, 60, NULL);
        break;
    case ID_QUIT_APP:
        if (it) apps_close(it);
        break;
    case ID_AUTOHIDE:
        config_set(g.cfg_path, L"autohide", g.cfg.autohide ? L"0" : L"1");
        SetTimer(g.hwnd, TIMER_RELOAD, 60, NULL);
        break;
    case ID_MAGNIFY:
        config_set(g.cfg_path, L"magnify", g.cfg.magnify ? L"0" : L"1");
        SetTimer(g.hwnd, TIMER_RELOAD, 60, NULL);
        break;
    case ID_STARTUP:
        startup_toggle();
        break;
    case ID_EDIT:
        ShellExecuteW(NULL, L"open", g.cfg_path, NULL, NULL, SW_SHOWNORMAL);
        break;
    case ID_RELOAD:
        reload_config(false);
        break;
    case ID_EXIT:
        DestroyWindow(g.hwnd);
        break;
    default:
        break;
    }
}

/* ---------- drag and drop ---------- */

static void on_drop(HDROP drop)
{
    POINT pt;
    DragQueryPoint(drop, &pt);
    int idx = hit_test(pt.x);
    UINT n = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);
    wchar_t file[DOCK_PATH_CAP];
    Item *target = (idx >= 0 && g.items[idx].kind == ITEM_APP) ? &g.items[idx] : NULL;
    bool pinned_any = false;

    for (UINT i = 0; i < n; i++) {
        if (!DragQueryFileW(drop, i, file, DOCK_PATH_CAP)) continue;
        size_t len = wcslen(file);
        bool app_target = target && !is_shell_path(target->path) &&
                          (wcslen(target->path) > 4 &&
                           (!_wcsicmp(target->path + wcslen(target->path) - 4, L".exe") ||
                            !_wcsicmp(target->path + wcslen(target->path) - 4, L".lnk")));
        if (app_target) {
            /* drop a file on an app: open it with that app */
            wchar_t args[DOCK_PATH_CAP + 4];
            swprintf(args, DOCK_PATH_CAP + 4, L"\"%ls\"", file);
            ShellExecuteW(NULL, L"open", target->path, args, NULL, SW_SHOWNORMAL);
            start_bounce(target);
        } else if (len) {
            config_pin(g.cfg_path, file);
            pinned_any = true;
        }
    }
    DragFinish(drop);
    if (pinned_any) SetTimer(g.hwnd, TIMER_RELOAD, 60, NULL);
}

/* ---------- window procedures ---------- */

static void on_click(int idx, bool new_instance)
{
    if (idx < 0 || idx >= g.count) return;
    Item *it = &g.items[idx];
    if (it->kind != ITEM_APP) return;
    if (it->nwin > 0 && !new_instance) {
        apps_click(it);
    } else if (launch_item(it)) {
        start_bounce(it);
        SetTimer(g.hwnd, TIMER_SCAN, 700, NULL);
    }
}

static void end_hover(HWND h)
{
    g.hovering = false;
    g.pressed = -1;
    if (g.cfg.autohide && !g.menu_open)
        SetTimer(h, TIMER_HIDE, (UINT)g.cfg.hide_delay_ms, NULL);
    g.animating = true;
}

/* after a capture or a menu, the pointer may already be elsewhere */
static void recheck_hover(HWND h)
{
    POINT pt;
    GetCursorPos(&pt);
    if (WindowFromPoint(pt) != h) {
        g.tracking = false;
        end_hover(h);
    }
}

static LRESULT CALLBACK dock_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == g.msg_shellhook && g.msg_shellhook) {
        UINT code = (UINT)(wp & 0x7FFF);
        if ((wp & 0x8000) && code == HSHELL_REDRAW) {          /* HSHELL_FLASH: app wants attention */
            for (int i = 0; i < g.count; i++)
                if (apps_owns_window(&g.items[i], (HWND)lp)) start_bounce(&g.items[i]);
        } else if (code == HSHELL_WINDOWCREATED || code == HSHELL_WINDOWDESTROYED ||
                   code == HSHELL_WINDOWACTIVATED || code == HSHELL_WINDOWREPLACED) {
            SetTimer(h, TIMER_SCAN, 150, NULL);
        }
        return 0;
    }
    if (msg == g.msg_taskbar && g.msg_taskbar) {             /* Explorer restarted */
        RegisterShellHookWindow(h);
        g.appbar = false;
        update_geometry();
        return 0;
    }

    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;

    case WM_MOUSEMOVE:
        if (!g.tracking) {
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, h, 0 };
            TrackMouseEvent(&tme);
            g.tracking = true;
        }
        g.hovering = true;
        g.mouse_x = (float)GET_X_LPARAM(lp);
        if (g.cfg.autohide) {
            KillTimer(h, TIMER_HIDE);
            KillTimer(h, TIMER_AUTOHIDE0);
            g.hide_target = 0.f;
        }
        g.dirty = true;
        g.animating = true;
        return 0;

    case WM_MOUSELEAVE:
        g.tracking = false;
        if (GetCapture() == h) return 0;
        end_hover(h);
        return 0;

    case WM_LBUTTONDOWN:
        g.mouse_x = (float)GET_X_LPARAM(lp);
        g.pressed = hit_test(GET_X_LPARAM(lp));
        SetCapture(h);
        g.dirty = true;
        return 0;

    case WM_LBUTTONUP: {
        int idx = hit_test(GET_X_LPARAM(lp));
        int was = g.pressed;
        g.pressed = -1;
        ReleaseCapture();
        if (was >= 0 && was == idx) on_click(idx, (wp & (MK_SHIFT | MK_CONTROL)) != 0);
        recheck_hover(h);
        g.dirty = true;
        return 0;
    }

    case WM_MBUTTONUP:
        on_click(hit_test(GET_X_LPARAM(lp)), true);
        return 0;

    case WM_RBUTTONUP:
        show_menu(hit_test(GET_X_LPARAM(lp)));
        recheck_hover(h);
        return 0;

    case WM_DROPFILES:
        on_drop((HDROP)wp);
        return 0;

    case WM_TIMER:
        KillTimer(h, wp);
        if (wp == TIMER_SCAN) {
            scan_apps(true);
        } else if (wp == TIMER_HIDE || wp == TIMER_AUTOHIDE0) {
            if (!g.hovering && g.cfg.autohide && !g.menu_open) {
                g.hide_target = 1.f;
                g.animating = true;
            }
        } else if (wp == TIMER_RELOAD) {
            reload_config(false);
        }
        return 0;

    case WM_APP_APPBAR:
        if (wp == ABN_POSCHANGED) update_geometry();
        else if (wp == ABN_FULLSCREENAPP) check_fullscreen();
        return 0;

    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE:
        update_geometry();
        return 0;

    case WM_SETTINGCHANGE:
        if (wp == SPI_SETWORKAREA) update_geometry();
        if (lp && !wcscmp((const wchar_t *)lp, L"ImmersiveColorSet")) update_theme();
        return 0;

    case WM_CLOSE:
        DestroyWindow(h);
        return 0;

    case WM_DESTROY:
        if (g.appbar) {
            APPBARDATA abd;
            memset(&abd, 0, sizeof abd);
            abd.cbSize = sizeof abd;
            abd.hWnd = h;
            SHAppBarMessage(ABM_REMOVE, &abd);
            g.appbar = false;
        }
        DeregisterShellHookWindow(h);
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static LRESULT CALLBACK backdrop_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcW(h, msg, wp, lp);
}

/* ---------- entry point and frame loop ---------- */

static void frame(void)
{
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = (float)((double)(now.QuadPart - g.last.QuadPart) / (double)g.freq.QuadPart);
    g.last = now;
    if (dt > 0.05f) dt = 0.05f;
    if (dt < 0.f) dt = 0.f;
    tick(dt);
    render();
}

static void on_dir_change(void)
{
    FindNextChangeNotification(g.dir_change);
    FILETIME ft;
    if (file_time(g.cfg_path, &ft) && CompareFileTime(&ft, &g.cfg_time) != 0)
        SetTimer(g.hwnd, TIMER_RELOAD, 200, NULL);   /* let the editor finish writing */
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show)
{
    (void)prev; (void)cmd; (void)show;

    HANDLE single = CreateMutexW(NULL, TRUE, L"LiteDock.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) return 0;

    enable_per_monitor_dpi();
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    QueryPerformanceFrequency(&g.freq);
    QueryPerformanceCounter(&g.last);

    g.inst = inst;
    g.hot = g.pressed = -1;
    config_defaults(&g.cfg);

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.hInstance = inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpfnWndProc = backdrop_proc;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = L"LiteDockBackdrop";
    RegisterClassExW(&wc);
    wc.lpfnWndProc = dock_proc;
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"LiteDock";
    RegisterClassExW(&wc);

    POINT origin = { 0, 0 };
    MONITORINFO mi;
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), &mi);
    int cx = (mi.rcMonitor.left + mi.rcMonitor.right) / 2;
    int cy = mi.rcMonitor.bottom - 40;

    g.backdrop = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                                 L"LiteDockBackdrop", L"", WS_POPUP,
                                 cx, cy, 1, 1, NULL, NULL, inst, NULL);
    g.hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE |
                             WS_EX_ACCEPTFILES,
                             L"LiteDock", DOCK_NAME, WS_POPUP,
                             cx, cy, 1, 1, g.backdrop, NULL, inst, NULL);
    if (!g.hwnd || !g.backdrop) return 1;

    choose_config_path();
    g.win_x = cx;
    reload_config(true);
    ShowWindow(g.hwnd, SW_SHOWNOACTIVATE);
    render();

    g.msg_shellhook = RegisterWindowMessageW(L"SHELLHOOK");
    g.msg_taskbar = RegisterWindowMessageW(L"TaskbarCreated");
    RegisterShellHookWindow(g.hwnd);
    g.hook_fg = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL,
                                on_win_event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    watch_foreground_moves(GetForegroundWindow());

    g.dir_change = FindFirstChangeNotificationW(g.cfg_dir, FALSE,
                                                FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME);
    if (g.dir_change == INVALID_HANDLE_VALUE) g.dir_change = NULL;

    MSG m;
    bool was_idle = true;
    for (;;) {
        if (g.animating || g.dirty) {
            if (was_idle) {
                QueryPerformanceCounter(&g.last);
                was_idle = false;
            }
            while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
                if (m.message == WM_QUIT) goto done;
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
            if (g.dir_change && WaitForSingleObject(g.dir_change, 0) == WAIT_OBJECT_0) on_dir_change();
            if (!g.animating && !g.dirty) continue;
            LARGE_INTEGER t0, t1;
            QueryPerformanceCounter(&t0);
            frame();
            /* pace to the compositor (vsync); fall back to a short sleep */
            if (FAILED(DwmFlush())) Sleep(7);
            QueryPerformanceCounter(&t1);
            if ((double)(t1.QuadPart - t0.QuadPart) / (double)g.freq.QuadPart < 0.001) Sleep(1);
        } else {
            was_idle = true;
            DWORD nh = g.dir_change ? 1u : 0u;
            DWORD r = MsgWaitForMultipleObjectsEx(nh, nh ? &g.dir_change : NULL, INFINITE,
                                                  QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (nh && r == WAIT_OBJECT_0) on_dir_change();
            while (PeekMessageW(&m, NULL, 0, 0, PM_REMOVE)) {
                if (m.message == WM_QUIT) goto done;
                TranslateMessage(&m);
                DispatchMessageW(&m);
            }
        }
    }
done:
    if (g.hook_loc) UnhookWinEvent(g.hook_loc);
    if (g.hook_fg) UnhookWinEvent(g.hook_fg);
    if (g.dir_change) FindCloseChangeNotification(g.dir_change);
    for (int i = 0; i < g.count; i++) icon_free(&g.items[i].icon);
    mask_free(&g.label);
    canvas_free(&g.cv);
    if (g.backdrop) DestroyWindow(g.backdrop);
    CoUninitialize();
    if (single) CloseHandle(single);
    return 0;
}
