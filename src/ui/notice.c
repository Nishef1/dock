#include "notice.h"
#include "notice_model.h"
#include "ui.h"
#include "popup.h"
#include "app/app.h"
#include "menubar/menubar.h"
#include "core/platform.h"
#include <shellapi.h>
#include <dbt.h>
#include <windowsx.h>
#include <mmsystem.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define NOTICE_EXPIRE 1
#define NOTICE_LIFE 5400

static struct {
    HWND h;
    Canvas c;
    bool animating, closing, tracking;
    float elapsed, seconds, dpi;
    int x, y, body_w, body_h, pad;
    NoticePoint movement;
    wchar_t drive;
    RECT close, open;
    wchar_t title[96], body[144];
} N;

HWND notice_hwnd(void) { return N.h; }
bool notice_busy(void) { return N.animating; }

void notice_shutdown(void)
{
    if (N.h) DestroyWindow(N.h);
    canvas_free(&N.c);
    memset(&N, 0, sizeof N);
}

static void dismiss(void)
{
    if (!N.h || N.closing) return;
    KillTimer(N.h, NOTICE_EXPIRE);
    if (popup_anim_seconds() <= 0.f) { notice_shutdown(); return; }
    N.elapsed = 0.f;
    N.seconds = 0.13f;
    N.animating = N.closing = true;
    SetWindowLongPtrW(N.h, GWL_EXSTYLE, GetWindowLongPtrW(N.h, GWL_EXSTYLE) | WS_EX_TRANSPARENT);
    app_wake();
}

static bool local_drive(wchar_t letter)
{
    wchar_t root[] = {letter, L':', L'\\', 0};
    UINT type = GetDriveTypeW(root);
    return type == DRIVE_REMOVABLE || type == DRIVE_FIXED;
}

static LRESULT CALLBACK notice_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_CLOSE: dismiss(); return 0;
    case WM_TIMER:
        if (wp == NOTICE_EXPIRE) { dismiss(); return 0; }
        break;
    case WM_MOUSEMOVE:
        if (!N.tracking && !N.closing) {
            TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 };
            N.tracking = TrackMouseEvent(&t) != 0;
            if (N.tracking) KillTimer(h, NOTICE_EXPIRE);
        }
        return 0;
    case WM_MOUSELEAVE:
        N.tracking = false;
        if (!N.closing) SetTimer(h, NOTICE_EXPIRE, 2000, NULL);
        return 0;
    case WM_LBUTTONUP: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (PtInRect(&N.close, p)) dismiss();
        else if (N.drive && PtInRect(&N.open, p)) {
            wchar_t path[] = {N.drive, L':', L'\\', 0};
            if (local_drive(N.drive)) ShellExecuteW(NULL, L"open", path, NULL, NULL, SW_SHOWNORMAL);
            dismiss();
        }
        return 0;
    }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void paint(void)
{
    Canvas *c = &N.c;
    float s = N.dpi, p = (float)N.pad, w = (float)N.body_w, h = (float)N.body_h;
    UiTheme t;
    ui_theme(&t, app.dark);
    canvas_clear(c);
    Glass g = {0};
    if (app.cfg.style != STYLE_SOLID && !app.fullscreen) {
        HWND exclude[10];
        int n = app_windows(exclude, ARRAYSIZE(exclude));
        RECT rc = {N.x, N.y, N.x+c->w, N.y+c->h};
        glass_capture(&g, rc, (int)roundf(30.f*s), exclude, n);
    }
    ui_panel(c, &g, N.x, N.y, p, p, w, h, 17.f*s, s);
    glass_free(&g);

    Rgba purple = {0.25f, 0.40f, 0.82f, 1.f}, blue = {0.20f, 0.51f, 0.93f, 1.f};
    Rgba white = {1.f,1.f,1.f,0.97f}, edge = {1.f,1.f,1.f,0.28f};
    float tile = 35.f*s, x = p + 14.f*s, y = p + 14.f*s;
    canvas_rrect(c, x, y, tile, tile, 10.f*s, blue, edge, s);
    canvas_rrect(c, x+s, y+s, tile-2.f*s, tile-2.f*s, 9.f*s, purple, blue, 0.f);
    ui_draw_glyph(c, N.drive ? GL_DISK : GL_ENVELOPE, x+tile*.5f, y+tile*.5f, (int)roundf(19.f*s), white);
    float tx = x + tile + 11.f*s;
    ui_draw_text(c, N.title, tx, p+26.f*s, (int)roundf(14.f*s), FW_SEMIBOLD, t.text, UI_LEFT,
                 w - 101.f*s);
    ui_draw_text(c, N.body, tx, p+51.f*s, (int)roundf(12.5f*s), FW_NORMAL, t.text2, UI_LEFT,
                 w - 82.f*s);
    float cx = p+w-22.f*s, cy = p+23.f*s;
    canvas_rrect(c, cx-10.f*s, cy-10.f*s, 20.f*s, 20.f*s, 10.f*s, t.hover, t.sep, 0.f);
    ui_draw_glyph(c, GL_CLOSE, cx, cy, (int)roundf(10.f*s), t.text2);
    N.close = (RECT){(LONG)(cx-15.f*s),(LONG)(cy-15.f*s),(LONG)(cx+15.f*s),(LONG)(cy+15.f*s)};
    if (N.drive) {
        float ax = tx, ay = p+64.f*s, aw = 67.f*s, ah = 23.f*s;
        canvas_rrect(c, ax, ay, aw, ah, 7.f*s, t.tile_on, t.sep, fmaxf(1.f, 0.6f*s));
        ui_draw_text(c, L"Open", ax+aw*.5f, ay+ah*.5f, (int)roundf(11.f*s), FW_SEMIBOLD, t.text, UI_CENTER, 0);
        N.open = (RECT){(LONG)ax,(LONG)ay,(LONG)(ax+aw),(LONG)(ay+ah)};
    }
}

static void play_notice_sound(void)
{
    if (!app.cfg.notice_sound) return;
    HRSRC resource = FindResourceW(app.inst, MAKEINTRESOURCEW(207), MAKEINTRESOURCEW(10));
    HGLOBAL data = resource ? LoadResource(app.inst, resource) : NULL;
    const void *wave = data ? LockResource(data) : NULL;
    if (wave) PlaySoundW((LPCWSTR)wave, NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT | SND_NOSTOP);
}

static void show(const wchar_t *title, const wchar_t *body, wchar_t drive)
{
    if (app.fullscreen && drive) return;
    notice_shutdown();
    static bool registered;
    if (!registered) {
        WNDCLASSEXW wc = {0};
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = notice_proc;
        wc.hInstance = app.inst;
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        wc.lpszClassName = L"LiteDockNotice";
        if (!RegisterClassExW(&wc)) return;
        registered = true;
    }
    RECT mon, work;
    display_area(&mon, &work);
    N.h = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                          L"LiteDockNotice", APP_NAME L" notification", WS_POPUP,
                          work.right-2, work.top+2, 1, 1, NULL, NULL, app.inst, NULL);
    if (!N.h) return;
    N.drive = drive;
    wcsncpy(N.title, title, ARRAYSIZE(N.title)-1);
    wcsncpy(N.body, body, ARRAYSIZE(N.body)-1);
    N.dpi = (float)win_dpi(N.h) / 96.f;
    float s = N.dpi;
    N.pad = (int)roundf(25.f*s);
    N.body_w = (int)fminf(356.f*s, (float)(work.right-work.left)-26.f*s);
    N.body_h = (int)roundf((drive ? 100.f : 77.f)*s);
    RECT bar;
    HWND mb = menubar_hwnd();
    int top = work.top;
    if (mb && IsWindowVisible(mb) && GetWindowRect(mb, &bar) &&
        bar.left < work.right && bar.right > work.left && bar.top >= mon.top-1 && bar.bottom > top)
        top = bar.bottom;
    NoticeRect area = {work.left, top, work.right, work.bottom};
    NoticePoint origin = notice_origin(area, N.body_w, N.body_h, (int)roundf(12.f*s), app.cfg.notice_position);
    N.movement = notice_offset(app.cfg.notice_position, app.cfg.notice_direction);
    N.x = origin.x - N.pad;
    N.y = origin.y - N.pad;
    if (!canvas_resize(&N.c, N.body_w+2*N.pad, N.body_h+2*N.pad)) { notice_shutdown(); return; }
    set_window_plain(N.h);
    paint();
    N.seconds = popup_anim_seconds() <= 0.f ? 0.f : 0.17f;
    N.animating = N.seconds > 0.f;
    canvas_present_alpha(&N.c, N.h, N.x, N.y, N.animating ? 0 : 255);
    ShowWindow(N.h, SW_SHOWNOACTIVATE);
    SetTimer(N.h, NOTICE_EXPIRE, NOTICE_LIFE, NULL);
    play_notice_sound();
    trace("notice: %ls", drive ? L"drive connected" : L"preview shown");
    app_wake();
}

void notice_frame(float dt)
{
    if (!N.animating || !N.h) return;
    N.elapsed += dt;
    float t = N.elapsed/N.seconds;
    NoticePose pose = notice_pose(t, N.closing);
    if (t >= 1.f) {
        N.animating = false;
        if (N.closing) { notice_shutdown(); return; }
    }
    int travel = (int)roundf(28.f * N.dpi * pose.shift);
    int x = N.x + N.movement.x * travel, y = N.y + N.movement.y * travel;
    int alpha = (int)roundf(255.f * pose.opacity);
    if (!layered_pose(&N.c, N.h, x, y, alpha)) canvas_present_alpha(&N.c, N.h, x, y, alpha);
}

void notice_preview(void)
{
    show(L"Test email notification", L"Example from Dock. No email account was accessed.", 0);
}

void notice_device_event(WPARAM event, LPARAM detail)
{
    static uint32_t seen;
    if (event != DBT_DEVICEARRIVAL && event != DBT_DEVICEREMOVECOMPLETE) return;
    const DEV_BROADCAST_HDR *hdr = (const DEV_BROADCAST_HDR *)detail;
    if (!hdr || hdr->dbch_size < sizeof(DEV_BROADCAST_VOLUME) || hdr->dbch_devicetype != DBT_DEVTYP_VOLUME) return;
    const DEV_BROADCAST_VOLUME *v = (const DEV_BROADCAST_VOLUME *)hdr;
    uint32_t mask = (uint32_t)v->dbcv_unitmask;
    if (v->dbcv_flags & DBTF_NET) return;
    if (event == DBT_DEVICEREMOVECOMPLETE) {
        seen &= ~mask;
        if (N.drive && (mask & (UINT32_C(1) << (N.drive-L'A')))) dismiss();
        return;
    }
    uint32_t fresh = notice_new_volumes(seen, mask, false);
    if (!app.cfg.drive_notices || !fresh) return;
    for (unsigned i = 0; i < 26; i++) {
        if (!(fresh & (UINT32_C(1) << i))) continue;
        wchar_t letter = (wchar_t)(L'A'+i);
        if (!local_drive(letter)) continue;
        seen |= fresh;
        wchar_t title[48];
        swprintf(title, ARRAYSIZE(title), L"Drive %lc: connected", letter);
        show(title, L"The drive is ready to open in File Explorer.", letter);
        break;
    }
}
