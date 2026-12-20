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
#define NOTICE_STACK 3

typedef struct NoticeCard {
    HWND hwnd;
    Canvas canvas;
    bool animating, closing, tracking;
    float elapsed, seconds, dpi;
    int x, y, body_w, body_h, pad;
    NoticePoint movement;
    wchar_t drive;
    RECT close, open;
    wchar_t title[96], body[144];
} NoticeCard;

static NoticeCard cards[NOTICE_STACK];
static NoticeCard *order[NOTICE_STACK];
static int count;

int notice_windows(HWND *out, int cap)
{
    int n = count < cap ? count : cap;
    for (int i = 0; i < n; i++) out[i] = order[i]->hwnd;
    return n;
}

bool notice_busy(void)
{
    for (int i = 0; i < count; i++) if (order[i]->animating) return true;
    return false;
}

static void release_card(NoticeCard *card)
{
    if (card->hwnd) DestroyWindow(card->hwnd);
    canvas_free(&card->canvas);
    memset(card, 0, sizeof *card);
}

void notice_shutdown(void)
{
    while (count) release_card(order[--count]);
}

static bool local_drive(wchar_t letter)
{
    wchar_t root[] = {letter, L':', L'\\', 0};
    UINT type = GetDriveTypeW(root);
    return type == DRIVE_REMOVABLE || type == DRIVE_FIXED;
}

static void paint(NoticeCard *card)
{
    Canvas *c = &card->canvas;
    float s = card->dpi, p = (float)card->pad, w = (float)card->body_w, h = (float)card->body_h;
    UiTheme t;
    ui_theme(&t, app.dark);
    canvas_clear(c);
    Glass g = {0};
    if (app_surface_style(app.cfg.style) != STYLE_SOLID && !app.fullscreen) {
        HWND exclude[12];
        int n = app_windows(exclude, ARRAYSIZE(exclude));
        RECT rc = {card->x, card->y, card->x+c->w, card->y+c->h};
        glass_capture_reduced(&g, rc, (int)roundf(30.f*s), exclude, n, 2);
    }
    ui_panel(c, &g, card->x, card->y, p, p, w, h, 18.f*s, s);
    glass_free(&g);
    float tx = p + 54.f*s, right = p+w-42.f*s;
    float cx = p+w-21.f*s, cy = p+19.f*s;
    canvas_rrect(c, p+13.f*s, p+14.f*s, 31.f*s, 31.f*s, 9.f*s, t.tile_on, t.sep, s);
    ui_draw_glyph(c, card->drive ? GL_DISK : GL_ENVELOPE, p+28.5f*s, p+29.5f*s,
                  (int)roundf(18.f*s), t.accent);
    ui_draw_text(c, card->drive ? L"File Explorer" : APP_NAME, tx, p+17.f*s,
                 (int)roundf(11.f*s), FW_MEDIUM, t.text2, UI_LEFT, right-tx);
    ui_draw_text(c, card->title, tx, p+36.f*s, (int)roundf(14.f*s), FW_SEMIBOLD, t.text, UI_LEFT, right-tx);
    ui_draw_text(c, card->body, tx, p+57.f*s, (int)roundf(12.f*s), FW_NORMAL, t.text2, UI_LEFT, p+w-15.f*s-tx);
    canvas_rrect(c, cx-10.f*s, cy-10.f*s, 20.f*s, 20.f*s, 10.f*s, t.hover, t.sep, 0.f);
    ui_draw_glyph(c, GL_CLOSE, cx, cy, (int)roundf(10.f*s), t.text2);
    card->close = (RECT){(LONG)(cx-14.f*s),(LONG)(cy-14.f*s),(LONG)(cx+14.f*s),(LONG)(cy+14.f*s)};
    if (card->drive) {
        float ay = p+71.f*s, aw = 67.f*s, ah = 23.f*s;
        canvas_rrect(c, tx, ay, aw, ah, 7.f*s, t.tile_on, t.sep, fmaxf(1.f, 0.6f*s));
        ui_draw_text(c, L"Open", tx+aw*.5f, ay+ah*.5f, (int)roundf(11.f*s), FW_SEMIBOLD, t.text, UI_CENTER, 0);
        card->open = (RECT){(LONG)tx,(LONG)ay,(LONG)(tx+aw),(LONG)(ay+ah)};
    }
}

static NoticeRect notice_area(void)
{
    RECT mon, work, bar;
    display_area(&mon, &work);
    HWND mb = menubar_hwnd();
    if (mb && IsWindowVisible(mb) && GetWindowRect(mb, &bar) &&
        bar.left < work.right && bar.right > work.left && bar.top >= mon.top-1 && bar.bottom > work.top)
        work.top = bar.bottom;
    return (NoticeRect){work.left, work.top, work.right, work.bottom};
}

static void present(NoticeCard *card, bool redraw)
{
    float time = card->seconds > 0.f ? card->elapsed / card->seconds : 1.f;
    NoticePose pose = notice_pose(time, card->closing);
    int travel = (int)roundf(28.f * card->dpi * pose.shift);
    int x = card->x + card->movement.x * travel, y = card->y + card->movement.y * travel;
    int alpha = (int)roundf(255.f * pose.opacity);
    if (redraw || !layered_pose(&card->canvas, card->hwnd, x, y, alpha))
        canvas_present_alpha(&card->canvas, card->hwnd, x, y, alpha);
}

static void restack(bool redraw)
{
    NoticeRect area = notice_area();
    int offset = 0;
    for (int i = 0; i < count; i++) {
        NoticeCard *card = order[i];
        int margin = (int)roundf(12.f * card->dpi);
        NoticePoint point = notice_origin(area, card->body_w, card->body_h, margin, app.cfg.notice_position);
        int x = point.x - card->pad;
        int y = notice_stack_y(point.y, app.cfg.notice_position, offset) - card->pad;
        offset += card->body_h + (int)roundf(8.f * card->dpi);
        if (!redraw && x == card->x && y == card->y) continue;
        card->x = x;
        card->y = y;
        paint(card);
        present(card, true);
    }
}

void notice_appearance_changed(void)
{
    if (count) restack(true);
}

static void drop(NoticeCard *card)
{
    for (int i = 0; i < count; i++) {
        if (order[i] != card) continue;
        count--;
        memmove(order+i, order+i+1, (size_t)(count-i) * sizeof *order);
        release_card(card);
        break;
    }
}

static void dismiss(NoticeCard *card)
{
    if (!card->hwnd || card->closing) return;
    KillTimer(card->hwnd, NOTICE_EXPIRE);
    if (popup_anim_seconds() <= 0.f) {
        drop(card);
        restack(false);
        return;
    }
    card->elapsed = 0.f;
    card->seconds = 0.13f;
    card->animating = card->closing = true;
    SetWindowLongPtrW(card->hwnd, GWL_EXSTYLE, GetWindowLongPtrW(card->hwnd, GWL_EXSTYLE) | WS_EX_TRANSPARENT);
    app_wake();
}

static LRESULT CALLBACK notice_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_NCCREATE) {
        const CREATESTRUCTW *create = (const CREATESTRUCTW *)lp;
        SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)create->lpCreateParams);
    }
    NoticeCard *card = (NoticeCard *)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!card) return DefWindowProcW(h, msg, wp, lp);
    switch (msg) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_CLOSE: dismiss(card); return 0;
    case WM_TIMER:
        if (wp == NOTICE_EXPIRE) { dismiss(card); return 0; }
        break;
    case WM_MOUSEMOVE:
        if (!card->tracking && !card->closing) {
            TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 };
            card->tracking = TrackMouseEvent(&t) != 0;
            if (card->tracking) KillTimer(h, NOTICE_EXPIRE);
        }
        return 0;
    case WM_MOUSELEAVE:
        card->tracking = false;
        if (!card->closing) SetTimer(h, NOTICE_EXPIRE, 2000, NULL);
        return 0;
    case WM_LBUTTONUP: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (PtInRect(&card->close, p)) dismiss(card);
        else if (card->drive && PtInRect(&card->open, p)) {
            wchar_t path[] = {card->drive, L':', L'\\', 0};
            if (local_drive(card->drive)) ShellExecuteW(NULL, L"open", path, NULL, NULL, SW_SHOWNORMAL);
            dismiss(card);
        }
        return 0;
    }
    }
    return DefWindowProcW(h, msg, wp, lp);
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
    if (count == NOTICE_STACK) drop(order[count-1]);
    NoticeCard *card = cards;
    while (card->hwnd) card++;
    NoticeRect area = notice_area();
    card->hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                                L"LiteDockNotice", APP_NAME L" notification", WS_POPUP,
                                area.right-2, area.top+2, 1, 1, NULL, NULL, app.inst, card);
    if (!card->hwnd) return;
    card->drive = drive;
    wcsncpy(card->title, title, ARRAYSIZE(card->title)-1);
    wcsncpy(card->body, body, ARRAYSIZE(card->body)-1);
    card->dpi = (float)win_dpi(card->hwnd) / 96.f;
    float s = card->dpi;
    card->pad = (int)roundf(25.f*s);
    card->body_w = (int)fminf(360.f*s, (float)(area.right-area.left)-26.f*s);
    card->body_h = (int)roundf((drive ? 106.f : 77.f)*s);
    card->movement = notice_offset(app.cfg.notice_position, app.cfg.notice_direction);
    if (!canvas_resize(&card->canvas, card->body_w+2*card->pad, card->body_h+2*card->pad)) {
        release_card(card);
        return;
    }
    int height = card->body_h + (int)roundf(24.f*s);
    for (int i = 0; i < count; i++) height += order[i]->body_h + (int)roundf(8.f*s);
    while (count && height > area.bottom-area.top) {
        height -= order[count-1]->body_h + (int)roundf(8.f*s);
        drop(order[count-1]);
    }
    memmove(order+1, order, (size_t)count * sizeof *order);
    order[0] = card;
    count++;
    set_window_plain(card->hwnd);
    card->seconds = popup_anim_seconds() <= 0.f ? 0.f : 0.20f;
    card->animating = card->seconds > 0.f;
    restack(false);
    ShowWindow(card->hwnd, SW_SHOWNOACTIVATE);
    SetTimer(card->hwnd, NOTICE_EXPIRE, NOTICE_LIFE, NULL);
    play_notice_sound();
    trace("notice: %ls", drive ? L"drive connected" : L"preview shown");
    app_wake();
}

void notice_frame(float dt)
{
    bool changed = false;
    for (int i = 0; i < NOTICE_STACK; i++) {
        NoticeCard *card = &cards[i];
        if (!card->animating || !card->hwnd) continue;
        card->elapsed += dt;
        if (card->elapsed >= card->seconds) {
            card->animating = false;
            if (card->closing) {
                drop(card);
                changed = true;
                continue;
            }
        }
        present(card, false);
    }
    if (changed) restack(false);
}

void notice_preview(void)
{
    show(L"Test email notification", L"Preview only. No inbox was accessed.", 0);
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
        for (int i = 0; i < NOTICE_STACK; i++)
            if (cards[i].drive && (mask & (UINT32_C(1) << (cards[i].drive-L'A')))) dismiss(&cards[i]);
        return;
    }
    uint32_t fresh = notice_new_volumes(seen, mask, false);
    if (!app.cfg.drive_notices || !fresh) return;
    for (unsigned i = 0; i < 26; i++) {
        if (!(fresh & (UINT32_C(1) << i))) continue;
        wchar_t letter = (wchar_t)(L'A'+i);
        if (!local_drive(letter)) continue;
        seen |= UINT32_C(1) << i;
        wchar_t title[48];
        swprintf(title, ARRAYSIZE(title), L"Drive %lc: connected", letter);
        show(title, L"The drive is ready to open in File Explorer.", letter);
    }
}
