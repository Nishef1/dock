#include "preview.h"
#include "dock.h"
#include "menubar/menubar.h"
#include "app/app.h"
#include "core/platform.h"
#include "shell/shell.h"
#include "ui/popup.h"
#include "render/thumbnail.h"
#include <dwmapi.h>
#include <windowsx.h>
#include <math.h>
#include <string.h>
#include <wchar.h>

#define MAX_PREV    8
#define TIMER_WATCH 1
#define TIMER_PEEK  2

typedef struct Box {
    HWND     win;
    HTHUMBNAIL thumb;
    float    x, y, w, h;
    RECT     dest;
} Box;

static struct {
    HWND    hwnd, peek, peek_desktop, peek_source, peek_foreground;
    HTHUMBNAIL peek_thumb, desktop_thumb;
    Canvas  cv;
    Glass   glass;
    bool    visible, tracking;
    float   s;
    int     x, y, cw, ch;
    float   ox, oy, bw, bh;
    RECT    anchor, keep;
    int     place;
    wchar_t owner[PATH_CAP];
    Box     box[MAX_PREV];
    int     n;
    int     hot, hot_close, pressed;
    float   mx, my;
    ULONGLONG away_since;
} P;

HWND preview_hwnd(void) { return P.visible ? P.hwnd : NULL; }
bool preview_visible(void) { return P.visible; }
bool preview_is_for(const Item *it) { return P.visible && it && !_wcsicmp(P.owner, it->path); }

static void stop_peek(void)
{
    if (P.hwnd) KillTimer(P.hwnd, TIMER_PEEK);
    if (P.peek) ShowWindow(P.peek, SW_HIDE);
    if (P.peek_desktop) ShowWindow(P.peek_desktop, SW_HIDE);
    if (P.peek_thumb) DwmUnregisterThumbnail(P.peek_thumb);
    if (P.desktop_thumb) DwmUnregisterThumbnail(P.desktop_thumb);
    P.peek_thumb = P.desktop_thumb = NULL;
    P.peek_source = P.peek_foreground = NULL;
}

static LRESULT CALLBACK peek_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(h, &paint);
        HBRUSH fill = CreateSolidBrush(app.dark ? RGB(26, 29, 37) : RGB(214, 221, 231));
        FillRect(dc, &paint.rcPaint, fill);
        DeleteObject(fill);
        EndPaint(h, &paint);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static HWND peek_after(void)
{
    HWND dock = dock_hwnd(), bar = menubar_hwnd();
    HWND dock_back = dock ? GetWindow(dock, GW_OWNER) : NULL;
    HWND bar_back = bar ? GetWindow(bar, GW_OWNER) : NULL;
    HWND after = P.hwnd;
    HWND h = GetTopWindow(NULL);
    for (unsigned n = 0; h && n < 4096; n++, h = GetWindow(h, GW_HWNDNEXT)) {
        if (!(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST)) break;
        if (h == P.hwnd || h == dock || h == dock_back || h == bar || h == bar_back)
            after = h;
    }
    return after;
}

static LRESULT CALLBACK peek_window_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_PAINT) {
        PAINTSTRUCT paint;
        HDC dc = BeginPaint(h, &paint);
        FillRect(dc, &paint.rcPaint, (HBRUSH)GetStockObject(BLACK_BRUSH));
        EndPaint(h, &paint);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static HWND create_peek_window(const wchar_t *name)
{
    WNDCLASSEXW wc = {0};
    wc.cbSize = sizeof wc;
    wc.hInstance = app.inst;
    wc.lpfnWndProc = peek_window_proc;
    wc.lpszClassName = name;
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW |
                                WS_EX_TOPMOST | WS_EX_NOACTIVATE, name, L"", WS_POPUP,
                                0, 0, 1, 1, NULL, NULL, app.inst, NULL);
    if (hwnd) {
        MARGINS m = { -1, -1, -1, -1 };
        DwmExtendFrameIntoClientArea(hwnd, &m);
    }
    return hwnd;
}

static HWND create_peek_layer(const wchar_t *name)
{
    WNDCLASSEXW wc = {0};
    wc.cbSize = sizeof wc;
    wc.hInstance = app.inst;
    wc.lpfnWndProc = peek_proc;
    wc.lpszClassName = name;
    RegisterClassExW(&wc);
    HWND hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW |
                               WS_EX_TOPMOST | WS_EX_NOACTIVATE, name, L"", WS_POPUP,
                               0, 0, 1, 1, NULL, NULL, app.inst, NULL);
    if (hwnd) SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);
    return hwnd;
}

static bool copy_desktop(HWND source, const RECT *monitor)
{
    RECT rect, clip;
    if (!source || !GetWindowRect(source, &rect) || !IntersectRect(&clip, &rect, monitor) ||
        !EqualRect(&clip, monitor) || IsRectEmpty(&rect)) return false;
    HTHUMBNAIL thumb = NULL;
    if (FAILED(DwmRegisterThumbnail(P.peek_desktop, source, &thumb))) return false;
    SIZE size;
    if (FAILED(DwmQueryThumbnailSourceSize(thumb, &size)) || size.cx <= 0 || size.cy <= 0) {
        DwmUnregisterThumbnail(thumb);
        return false;
    }
    DWM_THUMBNAIL_PROPERTIES props = {0};
    props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_VISIBLE | DWM_TNP_OPACITY;
    props.rcDestination = (RECT){0, 0, clip.right - clip.left, clip.bottom - clip.top};
    props.rcSource = (RECT){MulDiv(clip.left - rect.left, size.cx, rect.right - rect.left),
                            MulDiv(clip.top - rect.top, size.cy, rect.bottom - rect.top),
                            MulDiv(clip.right - rect.left, size.cx, rect.right - rect.left),
                            MulDiv(clip.bottom - rect.top, size.cy, rect.bottom - rect.top)};
    props.fVisible = TRUE;
    props.opacity = 255;
    if (IsRectEmpty(&props.rcSource) || FAILED(DwmUpdateThumbnailProperties(thumb, &props))) {
        DwmUnregisterThumbnail(thumb);
        return false;
    }
    P.desktop_thumb = thumb;
    return true;
}

typedef struct DesktopLayer { DWORD pid; const RECT *monitor; } DesktopLayer;

static BOOL CALLBACK copy_desktop_host(HWND window, LPARAM data)
{
    DesktopLayer *layer = (DesktopLayer *)data;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid != layer->pid || !FindWindowExW(window, NULL, L"SHELLDLL_DefView", NULL)) return TRUE;
    return !copy_desktop(window, layer->monitor);
}

static bool place_desktop_layer(const RECT *monitor)
{
    HWND shell = GetShellWindow();
    DesktopLayer layer = {0, monitor};
    if (!shell || !GetWindowThreadProcessId(shell, &layer.pid) || !layer.pid) return false;
    if (!P.peek_desktop) P.peek_desktop = create_peek_layer(L"DockPeekDesktop");
    if (!P.peek_desktop ||
        !SetWindowPos(P.peek_desktop, P.peek, monitor->left, monitor->top, monitor->right - monitor->left,
                      monitor->bottom - monitor->top, SWP_NOACTIVATE | SWP_NOOWNERZORDER)) return false;
    if (FindWindowExW(shell, NULL, L"SHELLDLL_DefView", NULL)) copy_desktop(shell, monitor);
    if (!P.desktop_thumb) EnumWindows(copy_desktop_host, (LPARAM)&layer);
    if (!P.desktop_thumb) copy_desktop(shell, monitor);
    if (!P.desktop_thumb) return false;
    return SetWindowPos(P.peek_desktop, P.peek, 0, 0, 0, 0, SWP_SHOWWINDOW | SWP_NOMOVE |
                        SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER) != 0;
}

static void peek_at(HWND source)
{
    if (!app.cfg.preview_peek || !P.visible || !IsWindow(source) || popup_any_open()) return;
    stop_peek();
    MONITORINFO mi = {0};
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(MonitorFromRect(&P.anchor, MONITOR_DEFAULTTONEAREST), &mi)) return;
    RECT m = mi.rcMonitor;
    if (!P.peek) P.peek = create_peek_window(L"DockWindowSpotlight");
    if (!P.peek) return;
    if (FAILED(DwmRegisterThumbnail(P.peek, source, &P.peek_thumb))) return;
    SIZE size;
    if (FAILED(DwmQueryThumbnailSourceSize(P.peek_thumb, &size)) || size.cx <= 0 || size.cy <= 0) {
        stop_peek();
        return;
    }
    RECT raw, fit;
    if (FAILED(DwmGetWindowAttribute(source, DWMWA_EXTENDED_FRAME_BOUNDS, &raw, sizeof raw)) ||
        IsIconic(source) || !IntersectRect(&fit, &raw, &mi.rcWork) ||
        MonitorFromWindow(source, MONITOR_DEFAULTTONEAREST) != MonitorFromRect(&P.anchor, MONITOR_DEFAULTTONEAREST))
        fit = mi.rcWork;
    float w = (float)(fit.right - fit.left), h = (float)(fit.bottom - fit.top);
    float scale = fminf(1.f, fminf(w / (float)size.cx, h / (float)size.cy));
    if (scale <= 0.f) { stop_peek(); return; }
    int ww = (int)roundf((float)size.cx * scale), hh = (int)roundf((float)size.cy * scale);
    int x = fit.left - m.left + ((int)w - ww) / 2, y = fit.top - m.top + ((int)h - hh) / 2;
    DWM_THUMBNAIL_PROPERTIES props = {0};
    props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
    props.rcDestination = (RECT){0, 0, ww, hh};
    props.fVisible = TRUE;
    props.opacity = 255;
    props.fSourceClientAreaOnly = FALSE;
    HWND after = peek_after();
    if (!SetWindowPos(P.peek, after, m.left + x, m.top + y, ww, hh,
                      SWP_NOACTIVATE | SWP_NOOWNERZORDER)) { stop_peek(); return; }
    if (FAILED(DwmUpdateThumbnailProperties(P.peek_thumb, &props))) { stop_peek(); return; }
    bool desktop = place_desktop_layer(&m);
    trace("preview: native desktop layer=%d", (int)desktop);
    P.peek_source = source;
    P.peek_foreground = GetForegroundWindow();
    InvalidateRect(P.peek, NULL, FALSE);
    if (!SetWindowPos(P.peek, after, 0, 0, 0, 0,
                      SWP_SHOWWINDOW | SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER))
        stop_peek();
}

static void unregister_thumbs(void)
{
    for (int i = 0; i < P.n; i++)
        if (P.box[i].thumb) { DwmUnregisterThumbnail(P.box[i].thumb); P.box[i].thumb = 0; }
}

void preview_hide(void)
{
    stop_peek();
    bool visible = P.visible;
    P.visible = P.tracking = false;
    HWND preview = P.hwnd, peek = P.peek, desktop = P.peek_desktop;
    P.hwnd = P.peek = P.peek_desktop = NULL;
    unregister_thumbs();
    P.n = 0;
    if (preview) DestroyWindow(preview);
    if (peek) DestroyWindow(peek);
    if (desktop) DestroyWindow(desktop);
    canvas_free(&P.cv);
    glass_free(&P.glass);
    if (visible) {
        dock_preview_closed();
        app_wake();
    }
}


static void layout(void)
{
    float s = P.s, pad = UI_GAP * s, gap = UI_GAP * s, title = 26.f * s;
    float maxw = 220.f * s, maxh = 136.f * s;
    bool column = P.place == POP_RIGHT || P.place == POP_LEFT;
    float cx = pad, cy = pad, extent = 0.f;
    for (int i = 0; i < P.n; i++) {
        Box *b = &P.box[i];
        SIZE src = { 16, 10 };
        if (b->thumb) DwmQueryThumbnailSourceSize(b->thumb, &src);
        float aspect = src.cy > 0 ? (float)src.cx / (float)src.cy : 1.6f;
        aspect = fmaxf(0.5f, fminf(aspect, 3.f));
        float tw = maxw, th = maxw / aspect;
        if (th > maxh) { th = maxh; tw = maxh * aspect; }
        tw = fmaxf(tw, 120.f * s);
        b->w = roundf(tw + 2.f * UI_GAP * s);
        b->h = roundf(title + th + 8.f * s);
        if (column) {
            b->x = cx;
            b->y = cy;
            cy += b->h + gap;
            extent = fmaxf(extent, b->w);
        } else {
            b->x = cx;
            b->y = cy;
            cx += b->w + gap;
            extent = fmaxf(extent, b->h);
        }
    }
    for (int i = 0; i < P.n; i++) {
        if (column) P.box[i].w = extent;
        else P.box[i].h = extent;
    }
    P.bw = column ? extent + 2.f * pad : cx - gap + pad;
    P.bh = column ? cy - gap + pad : extent + 2.f * pad;

    float M = roundf(28.f * s);
    int bw = (int)P.bw, bh = (int)P.bh;
    RECT mon;
    popup_work_area(&P.anchor, &mon);
    int edge = (int)(6.f * s), g = (int)(4.f * s);
    int bx, by;
    const RECT *a = &P.anchor;
    if (P.place == POP_RIGHT) { bx = a->right + g; by = (a->top + a->bottom - bh) / 2; }
    else if (P.place == POP_LEFT) { bx = a->left - g - bw; by = (a->top + a->bottom - bh) / 2; }
    else { bx = (a->left + a->right - bw) / 2; by = a->top - g - bh; }
    if (bx + bw > mon.right - edge) bx = mon.right - edge - bw;
    if (bx < mon.left + edge) bx = mon.left + edge;
    if (by + bh > mon.bottom - edge) by = mon.bottom - edge - bh;
    if (by < mon.top + edge) by = mon.top + edge;
    P.x = bx - (int)M;
    P.y = by - (int)M;
    P.cw = bw + 2 * (int)M;
    P.ch = bh + 2 * (int)M;
    P.ox = M;
    P.oy = M;
    for (int i = 0; i < P.n; i++) {
        Box *b = &P.box[i];
        b->x += P.ox;
        b->y += P.oy;
        b->dest.left = (LONG)(b->x + UI_GAP * s);
        b->dest.top = (LONG)(b->y + title);
        b->dest.right = (LONG)(b->x + b->w - UI_GAP * s);
        b->dest.bottom = (LONG)(b->y + b->h - 8.f * s);
    }
    RECT body = { bx, by, bx + bw, by + bh };
    UnionRect(&P.keep, &body, &P.anchor);
}

static void place_thumbs(void)
{
    for (int i = 0; i < P.n; i++) thumbnail_place(P.box[i].thumb, P.box[i].dest, true);
}


static void capture(void)
{
    HWND ex[12];
    int n = app_windows(ex, 11);
    ex[n++] = P.hwnd;
    RECT rc = { P.x, P.y, P.x + P.cw, P.y + P.ch };
    glass_capture(&P.glass, rc, (int)lroundf(30.f * P.s), ex, n);
}

static void render(void)
{
    Canvas *c = &P.cv;
    if (!canvas_resize(c, P.cw, P.ch)) return;
    canvas_clear(c);
    float s = P.s;
    UiTheme th;
    ui_theme(&th, app.dark);
    ui_panel(c, &P.glass, P.x, P.y, P.ox, P.oy, P.bw, P.bh, UI_RADIUS_TRAY * s, s);
    int px = (int)roundf(12.5f * s);
    for (int i = 0; i < P.n; i++) {
        Box *b = &P.box[i];
        bool hot = i == P.hot;
        if (hot) {
            Rgba col = P.pressed == i ? th.pressed : th.hover;
            canvas_rrect(c, b->x, b->y, b->w, b->h, UI_RADIUS_CONTROL * s, col, col, 0.f);
        }
        wchar_t title[160] = L"";
        GetWindowTextW(b->win, title, 160);
        if (!title[0]) wcscpy(title, L"Window");
        float close_w = hot ? 26.f * s : 0.f;
        ui_draw_text(c, title, b->x + UI_GAP * s, b->y + 13.f * s, px, FW_MEDIUM, th.text, UI_LEFT,
                     b->w - 2.f * UI_GAP * s - close_w);
        if (hot) {
            float r = 10.f * s, cx = b->x + b->w - 15.f * s, cy = b->y + 13.f * s;
            if (P.hot_close) {
                Rgba red = { 0.91f, 0.25f, 0.22f, 1.f };
                canvas_rrect(c, cx - r, cy - r, 2.f * r, 2.f * r, r, red, red, 0.f);
            }
            ui_draw_glyph_centered(c, GL_CLOSE, cx, cy, (int)roundf(10.f * s),
                          P.hot_close ? (Rgba){ 1.f, 1.f, 1.f, 1.f } : th.text2);
        }
        if (!b->thumb) {
            Rgba ph = th.tile;
            canvas_rrect(c, (float)b->dest.left, (float)b->dest.top, (float)(b->dest.right - b->dest.left),
                         (float)(b->dest.bottom - b->dest.top), UI_GAP_TIGHT * s, ph, ph, 0.f);
        }
    }
    canvas_present(c, P.hwnd, P.x, P.y);
}


static void update_hot(void)
{
    int hot = -1;
    bool on_close = false;
    for (int i = 0; i < P.n; i++) {
        Box *b = &P.box[i];
        if (P.mx >= b->x && P.mx < b->x + b->w && P.my >= b->y && P.my < b->y + b->h) {
            hot = i;
            float cx = b->x + b->w - 15.f * P.s, cy = b->y + 13.f * P.s;
            on_close = hypotf(P.mx - cx, P.my - cy) <= 11.f * P.s;
        }
    }
    if (hot != P.hot || on_close != (P.hot_close != 0)) {
        stop_peek();
        P.hot = hot;
        if (hot >= 0 && !on_close && app.cfg.preview_peek) SetTimer(P.hwnd, TIMER_PEEK, 260, NULL);
        P.hot_close = on_close;
        render();
    }
}

static void remove_box(int i)
{
    stop_peek();
    if (P.box[i].thumb) DwmUnregisterThumbnail(P.box[i].thumb);
    memmove(&P.box[i], &P.box[i + 1], sizeof(Box) * (size_t)(P.n - i - 1));
    P.n--;
    if (!P.n) { preview_hide(); return; }
    layout();
    if (!app.cfg.fast_popups) capture();
    else glass_free(&P.glass);
    SetWindowPos(P.hwnd, HWND_TOPMOST, P.x, P.y, P.cw, P.ch, SWP_NOACTIVATE);
    place_thumbs();
    P.hot = -1;
    render();
}

static void click(bool close)
{
    if (P.hot < 0 || P.hot >= P.n) return;
    HWND w = P.box[P.hot].win;
    if (close || P.hot_close) {
        PostMessageW(w, WM_CLOSE, 0, 0);
        remove_box(P.hot);
        return;
    }
    preview_hide();
    apps_activate(w);
}

static void watch(void)
{
    POINT pt;
    GetCursorPos(&pt);
    RECT keep = P.keep;
    InflateRect(&keep, (int)(4.f * P.s), (int)(4.f * P.s));
    if (P.peek_source && (!IsWindow(P.peek_source) || popup_any_open() || !app.cfg.preview_peek ||
                          GetForegroundWindow() != P.peek_foreground)) stop_peek();
    if (PtInRect(&keep, pt) || popup_any_open()) { P.away_since = 0; return; }
    ULONGLONG now = GetTickCount64();
    if (!P.away_since) P.away_since = now;
    else if (now - P.away_since > 320) preview_hide();
}

static LRESULT CALLBACK preview_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_MOUSEMOVE:
        if (!P.tracking) {
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, h, 0 };
            TrackMouseEvent(&tme);
            P.tracking = true;
        }
        P.mx = (float)GET_X_LPARAM(lp);
        P.my = (float)GET_Y_LPARAM(lp);
        update_hot();
        return 0;
    case WM_MOUSELEAVE:
        P.tracking = false;
        P.mx = P.my = -1e6f;
        P.pressed = -1;
        update_hot();
        return 0;
    case WM_LBUTTONDOWN:
        stop_peek();
        P.pressed = P.hot;
        render();
        return 0;
    case WM_LBUTTONUP:
        if (P.pressed >= 0 && P.pressed == P.hot) { P.pressed = -1; click(false); }
        else { P.pressed = -1; render(); }
        return 0;
    case WM_MBUTTONUP:
        click(true);
        return 0;
    case WM_TIMER:
        if (wp == TIMER_WATCH) watch();
        else if (wp == TIMER_PEEK) {
            KillTimer(h, TIMER_PEEK);
            if (P.hot >= 0 && P.hot < P.n && !P.hot_close && P.pressed < 0) peek_at(P.box[P.hot].win);
        }
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}


void preview_show(const Item *it, RECT anchor, int place)
{
    if (!it || it->nwin <= 0) { preview_hide(); return; }
    if (!P.hwnd) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof wc);
        wc.cbSize = sizeof wc;
        wc.hInstance = app.inst;
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        wc.lpfnWndProc = preview_proc;
        wc.lpszClassName = L"DockPreview";
        RegisterClassExW(&wc);
        P.hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                                 L"DockPreview", APP_NAME, WS_POPUP, 0, 0, 1, 1, NULL, NULL, app.inst, NULL);
        if (!P.hwnd) return;
    }
    stop_peek();
    unregister_thumbs();
    P.n = 0;
    for (int i = 0; i < it->nwin && P.n < MAX_PREV; i++) {
        HWND w = it->order[i];
        if (!IsWindow(w)) continue;
        Box *b = &P.box[P.n++];
        memset(b, 0, sizeof *b);
        b->win = w;
        if (FAILED(DwmRegisterThumbnail(P.hwnd, w, &b->thumb))) b->thumb = 0;
    }
    if (!P.n) { preview_hide(); return; }
    wcsncpy(P.owner, it->path, PATH_CAP - 1);
    P.anchor = anchor;
    P.place = place;
    P.s = (float)win_dpi(NULL) / 96.f;
    P.hot = P.pressed = -1;
    P.hot_close = 0;
    P.mx = P.my = -1e6f;
    P.away_since = 0;
    layout();
    if (!app.cfg.fast_popups) capture();
    else glass_free(&P.glass);
    SetWindowPos(P.hwnd, HWND_TOPMOST, P.x, P.y, P.cw, P.ch, SWP_NOACTIVATE);
    render();
    place_thumbs();
    ShowWindow(P.hwnd, SW_SHOWNOACTIVATE);
    P.visible = true;
    SetTimer(P.hwnd, TIMER_WATCH, 100, NULL);
    trace("preview: %d windows of %ls", P.n, it->label);
}
