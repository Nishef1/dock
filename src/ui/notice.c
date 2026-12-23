#include "notice.h"
#include "notice_model.h"
#include "ui.h"
#include "popup.h"
#include "app/app.h"
#include "menubar/menubar.h"
#include "core/platform.h"
#include "shell/shell.h"
#include "system/notice_history.h"
#include <shellapi.h>
#include <dbt.h>
#include <windowsx.h>
#include <mmsystem.h>
#include <math.h>
#include <stdio.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define NOTICE_EXPIRE 1
#define NOTICE_LIFE 5400
#define NOTICE_STACK 3

typedef struct NoticeCard {
    HWND hwnd;
    Canvas canvas;
    bool animating, closing, tracking, from_app, visible;
    float elapsed, seconds, dpi;
    int x, y, body_w, body_h, pad;
    NoticePoint movement;
    wchar_t drive;
    RECT close, open;
    wchar_t source[64], title[96], body[192];
} NoticeCard;

static NoticeCard cards[NOTICE_STACK];
static NoticeCard *order[NOTICE_STACK];
static int count;

#define NOTICE_LOCAL_LIMIT 16
#define NOTICE_WIRE_HISTORY 0x4c444e01u
#define NOTICE_WIRE_VERSION 0x4c444e02u
#define NOTICE_WIRE_BANNER 1u

typedef enum NoticeSource { NOTICE_SOURCE_NONE, NOTICE_SOURCE_WINDOWS, NOTICE_SOURCE_COMPANION } NoticeSource;

_Static_assert(offsetof(NoticeEntry, flags) == 708 && sizeof(NoticeEntry) == 712 &&
               offsetof(NoticeSnapshot, entries) == 12, "Notice wire format");

static void show(const wchar_t *source, const wchar_t *title, const wchar_t *body, wchar_t drive, bool from_app);
static void drop_app_banners(void);
static void expose_cards(void);

static struct {
    HANDLE stop, thread;
    HWND window;
    SRWLOCK lock;
    NoticeSnapshot pending;
    NoticeSource source;
    bool posted;
} bridge = { .lock = SRWLOCK_INIT };

static NoticeSnapshot windows;
static NoticeSource windows_source;
static uint32_t seen[NOTICE_LIMIT];
static unsigned seen_count;
static NoticeEntry local[NOTICE_LOCAL_LIMIT];
static unsigned local_count;
static bool unread_local, unread_windows;
static float ring_time;
static bool center_open;

static void push_snapshot(const NoticeSnapshot *next, NoticeSource source)
{
    AcquireSRWLockExclusive(&bridge.lock);
    bridge.source = source;
    bridge.pending.connected = next ? next->connected : 0;
    bridge.pending.count = next ? next->count : 0;
    if (bridge.pending.count)
        memcpy(bridge.pending.entries, next->entries, next->count * sizeof next->entries[0]);
    if (!bridge.posted) bridge.posted = PostMessageW(bridge.window, WM_NOTICE_SNAPSHOT, 0, 0) != 0;
    ReleaseSRWLockExclusive(&bridge.lock);
}

static bool read_pipe(HANDLE pipe, HANDLE ready, void *buffer, DWORD bytes)
{
    BYTE *at = buffer;
    while (bytes) {
        OVERLAPPED op = {0};
        op.hEvent = ready;
        ResetEvent(ready);
        DWORD got = 0;
        if (!ReadFile(pipe, at, bytes, &got, &op)) {
            if (GetLastError() != ERROR_IO_PENDING) return false;
            HANDLE wait[] = {bridge.stop, ready};
            if (WaitForMultipleObjects(2, wait, FALSE, INFINITE) != WAIT_OBJECT_0+1) {
                CancelIoEx(pipe, &op);
                GetOverlappedResult(pipe, &op, &got, TRUE);
                return false;
            }
            if (!GetOverlappedResult(pipe, &op, &got, FALSE)) return false;
        }
        if (!got) return false;
        at += got;
        bytes -= got;
    }
    return true;
}

static DWORD WINAPI read_snapshots(void *arg)
{
    (void)arg;
    DWORD session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &session)) return 0;
    wchar_t path[96];
    swprintf(path, ARRAYSIZE(path), L"\\\\.\\pipe\\Dock.NotificationCenter.%lu", (unsigned long)session);
    HANDLE ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    NoticeSnapshot *next = calloc(1, sizeof *next);
    if (!ready || !next) {
        if (ready) CloseHandle(ready);
        free(next);
        return 0;
    }
    NoticeHistory *history = notice_history_open();
    uint64_t shown = 0;
    do {
        HANDLE pipe = CreateFileW(path, GENERIC_READ, 0, NULL, OPEN_EXISTING,
                                  FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, NULL);
        if (pipe == INVALID_HANDLE_VALUE) {
            uint64_t stamp = notice_history_stamp(history);
            if (stamp != shown && WaitForSingleObject(bridge.stop, shown ? 250 : 0) == WAIT_TIMEOUT) {
                notice_history_read(history, next);
                push_snapshot(next, NOTICE_SOURCE_WINDOWS);
                SecureZeroMemory(next, sizeof *next);
                shown = stamp;
            }
            continue;
        }
        bool had_snapshot = false;
        while (read_pipe(pipe, ready, next, (DWORD)offsetof(NoticeSnapshot, entries))) {
            if ((next->version != NOTICE_WIRE_VERSION && next->version != NOTICE_WIRE_HISTORY) ||
                next->connected > 1 || next->count > NOTICE_LIMIT || (!next->connected && next->count)) break;
            if (next->version == NOTICE_WIRE_VERSION) {
                if (!read_pipe(pipe, ready, next->entries, (DWORD)(next->count * sizeof next->entries[0]))) break;
            } else {
                bool complete = true;
                for (unsigned i = 0; i < next->count; i++) {
                    next->entries[i].flags = 0;
                    if (!read_pipe(pipe, ready, &next->entries[i], (DWORD)offsetof(NoticeEntry, flags))) {
                        complete = false;
                        break;
                    }
                }
                if (!complete) break;
            }
            for (unsigned i = 0; i < next->count; i++) {
                NoticeEntry *e = &next->entries[i];
                e->source[ARRAYSIZE(e->source)-1] = 0;
                e->title[ARRAYSIZE(e->title)-1] = 0;
                e->body[ARRAYSIZE(e->body)-1] = 0;
            }
            push_snapshot(next, NOTICE_SOURCE_COMPANION);
            had_snapshot = true;
        }
        CloseHandle(pipe);
        if (had_snapshot && WaitForSingleObject(bridge.stop, 0) == WAIT_TIMEOUT) push_snapshot(NULL, NOTICE_SOURCE_NONE);
        shown = 0;
    } while (WaitForSingleObject(bridge.stop, 2000) == WAIT_TIMEOUT);
    notice_history_close(history);
    SecureZeroMemory(next, sizeof *next);
    free(next);
    CloseHandle(ready);
    return 0;
}

static bool unseen_windows(void)
{
    for (unsigned i = 0; i < windows.count; i++)
        if (notice_new_id(seen, seen_count, windows.entries[i].id)) return true;
    return false;
}

static void load_seen(void)
{
    wchar_t path[PATH_CAP];
    int bytes = 0;
    char *data = app_data_path(L"notices.bin", path) ? file_read(path, &bytes) : NULL;
    if (data && bytes > 0 && bytes % (int)sizeof seen[0] == 0 && bytes <= (int)sizeof seen) {
        memcpy(seen, data, (size_t)bytes);
        seen_count = (unsigned)bytes / sizeof seen[0];
    }
    free(data);
}

static void mark_seen(void)
{
    unread_local = unread_windows = false;
    ring_time = 0.f;
    if (!windows.connected || (seen_count == windows.count && !unseen_windows())) return;
    seen_count = windows.count;
    for (unsigned i = 0; i < seen_count; i++) seen[i] = windows.entries[i].id;
    wchar_t folder[PATH_CAP], path[PATH_CAP];
    if (!app_data_path(NULL, folder) || !app_data_path(L"notices.bin", path)) return;
    CreateDirectoryW(folder, NULL);
    file_write(path, (const char *)seen, (int)(seen_count * sizeof seen[0]));
}

void notice_listen(HWND window)
{
    if (!window || bridge.thread) return;
    load_seen();
    bridge.stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!bridge.stop) return;
    bridge.window = window;
    bridge.thread = CreateThread(NULL, 0, read_snapshots, NULL, 0, NULL);
    if (!bridge.thread) { CloseHandle(bridge.stop); bridge.stop = NULL; }
}

static void bump_badge(void)
{
    ring_time = popup_anim_seconds() > 0.f ? 1.f : 0.f;
    app_wake();
}

void notice_snapshot_changed(void)
{
    unsigned old_count = windows.count;
    uint32_t old_ids[NOTICE_LIMIT], new_ids[NOTICE_LIMIT];
    for (unsigned i = 0; i < old_count; i++) old_ids[i] = windows.entries[i].id;
    bool was_connected = windows.connected != 0, was_unread = notice_unread();
    AcquireSRWLockExclusive(&bridge.lock);
    if (!bridge.posted) { ReleaseSRWLockExclusive(&bridge.lock); return; }
    was_connected = was_connected && windows_source == bridge.source;
    windows_source = bridge.source;
    windows.connected = bridge.pending.connected;
    windows.count = bridge.pending.count;
    if (windows.count) memcpy(windows.entries, bridge.pending.entries, windows.count * sizeof windows.entries[0]);
    SecureZeroMemory(bridge.pending.entries, sizeof bridge.pending.entries);
    bridge.posted = false;
    ReleaseSRWLockExclusive(&bridge.lock);
    if (old_count > windows.count)
        SecureZeroMemory(windows.entries + windows.count, (old_count - windows.count) * sizeof windows.entries[0]);
    for (unsigned i = 0; i < windows.count; i++) new_ids[i] = windows.entries[i].id;
    if (center_open) mark_seen();
    else unread_windows = unseen_windows();
    if (!center_open && was_connected && windows.connected &&
        notice_new_ids(old_ids, old_count, new_ids, windows.count)) {
        bump_badge();
        trace("notice: new Windows notification marked unread");
    } else if (unread_windows && !was_unread) bump_badge();
    else if (was_unread != notice_unread()) menubar_repaint();
    if (!windows.connected) drop_app_banners();
    if (was_connected && windows.connected) {
        unsigned selected[NOTICE_STACK], n = 0;
        for (unsigned i = 0; i < windows.count && n < NOTICE_STACK; i++) {
            const NoticeEntry *e = &windows.entries[i];
            if (notice_should_banner(notice_new_id(old_ids, old_count, e->id),
                                     (e->flags & NOTICE_WIRE_BANNER) != 0, center_open, app.fullscreen))
                selected[n++] = i;
        }
        if (n) {
            while (n) {
                const NoticeEntry *e = &windows.entries[selected[--n]];
                show(e->source, e->title, e->body, 0, true);
            }
            expose_cards();
        }
    }
    if (center_open) popup_invalidate();
    trace("notice: Windows snapshot connected=%u count=%u", windows.connected, windows.count);
}

bool notice_unread(void) { return unread_local || unread_windows; }
bool notice_badge_busy(void) { return notice_unread() && ring_time > 0.f; }
float notice_badge_scale(void) { return notice_badge_radius(notice_badge_remaining(ring_time)); }
float notice_bell_tilt(void) { return notice_bell_angle(ring_time); }

void notice_badge_frame(float dt)
{
    ring_time = fmaxf(0.f, ring_time - dt / NOTICE_RING_SECONDS);
}

static void center_draw(Popup *p, Ui *u)
{
    int *first = p->ctx;
    unsigned total = local_count + windows.count;
    float s = u->s, ox = p->ox, oy = p->oy;
    float width = p->w * s;
    float row_h = 71.f * s;
    int visible = (int)((p->h - 105.f) / 71.f);
    if (visible < 1) visible = 1;
    int max_first = total > (unsigned)visible ? (int)total - visible : 0;
    if (u->wheel > 0.f || u->key == VK_UP) (*first)--;
    if (u->wheel < 0.f || u->key == VK_DOWN) (*first)++;
    if (u->key == VK_PRIOR) *first -= visible;
    if (u->key == VK_NEXT) *first += visible;
    if (*first < 0) *first = 0;
    if (*first > max_first) *first = max_first;
    ui_draw_glyph(u->c, GL_BELL, ox+26.f*s, oy+28.f*s, (int)lroundf(18.f*s), u->th.accent);
    ui_draw_text(u->c, L"Notifications", ox+45.f*s, oy+28.f*s, (int)lroundf(19.f*s),
                 FW_SEMIBOLD, u->th.text, UI_LEFT, width-150.f*s);
    if (ui_round_button(u, 1, ox+width-29.f*s, oy+28.f*s, 13.f*s, GL_CLOSE, false, true))
        p->done = true;
    if (!total) {
        ui_draw_text(u->c, windows.connected ? L"No notifications" : L"Windows history not connected", ox+width*.5f, oy+90.f*s, (int)lroundf(15.f*s),
                     FW_SEMIBOLD, u->th.text, UI_CENTER, width-24.f*s);
        ui_draw_text(u->c, windows.connected ? L"You're all caught up." : L"Set up Windows access to show existing notifications.",
                     ox+width*.5f, oy+120.f*s, (int)lroundf(11.f*s), FW_NORMAL,
                     u->th.text2, UI_CENTER, width-24.f*s);
    }
    for (int row = 0; row < visible && (unsigned)(row+*first) < total; row++) {
        unsigned i = (unsigned)(row+*first);
        const NoticeEntry *e = i < local_count ? &local[i] : &windows.entries[i-local_count];
        float y = oy+52.f*s+row*row_h;
        float x = ox+14.f*s, w = width-28.f*s;
        canvas_rrect(u->c, x, y, w, row_h-7.f*s, 12.f*s, u->th.hover, u->th.sep, .6f*s);
        float tx = x+12.f*s, room = w-24.f*s;
        ui_draw_text(u->c, e->source, tx, y+13.f*s, (int)lroundf(10.f*s),
                     FW_SEMIBOLD, u->th.accent, UI_LEFT, room);
        ui_draw_text(u->c, e->title, tx, y+31.f*s, (int)lroundf(13.f*s),
                     FW_SEMIBOLD, u->th.text, UI_LEFT, room);
        ui_draw_text(u->c, e->body, tx, y+49.f*s, (int)lroundf(11.f*s),
                     FW_NORMAL, u->th.text2, UI_LEFT, room);
    }
    if (max_first) {
        float track = visible * row_h - 7.f*s;
        float thumb = fmaxf(16.f*s, track * visible / (float)total);
        float y = oy+52.f*s+(track-thumb)*(*first)/(float)max_first;
        canvas_rrect(u->c, ox+width-8.f*s, y, 3.f*s, thumb, 1.5f*s, u->th.text2, u->th.text2, 0.f);
    }
    float footer_y = oy+(p->h-23.f)*s;
    if (ui_link(u, 2, ox+12.f*s, footer_y, L"Windows notifications", (int)lroundf(12.f*s), UI_LEFT)) {
        p->result = 1;
        p->done = true;
    }
    if (p->w >= 300.f && ui_link(u, 3, ox+width-12.f*s, footer_y,
                                windows.connected ? L"Banner settings" : L"Set up access",
                                (int)lroundf(12.f*s), UI_RIGHT)) {
        p->result = windows.connected ? 2 : 3;
        p->done = true;
    }
}

static bool companion_path(const wchar_t *name, const wchar_t *path, void *output)
{
    (void)name;
    static const wchar_t prefix[] = L"shell:AppsFolder\\Dock.NotificationCompanion_";
    size_t length = ARRAYSIZE(prefix) - 1;
    if (wcsncmp(path, prefix, length)) return true;
    const wchar_t *publisher = path + length;
    size_t n = wcsspn(publisher, L"abcdefghijklmnopqrstuvwxyz0123456789");
    if (n != 13 || wcscmp(publisher + n, L"!Notifications")) return true;
    wcsncpy((wchar_t *)output, path, PATH_CAP - 1);
    return false;
}

static void open_notification_setup(void)
{
    wchar_t path[PATH_CAP] = L"";
    apps_visit_start(companion_path, path);
    if (path[0] && open_uri(path)) return;
    open_uri(L"https://github.com/Nishef1/dock/blob/main/extras/notification-companion/README.md#install-and-test");
}

static void open_windows_notifications(void)
{
    typedef LONG (WINAPI *VersionQuery)(OSVERSIONINFOW *);
    VersionQuery query = (VersionQuery)(void *)GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    OSVERSIONINFOW version = { .dwOSVersionInfoSize = sizeof version };
    WORD key = query && query(&version) == 0 && version.dwBuildNumber < 22000 ? 'A' : 'N';
    mark_seen();
    trace("notice: opening Windows notification center");
    send_chord(VK_LWIN, 0, key);
}

void notice_center(RECT anchor, bool open_native_if_disconnected)
{
    if (center_open) return;
    if (open_native_if_disconnected && !windows.connected && !local_count) {
        open_windows_notifications();
        return;
    }
    RECT area;
    popup_work_area(&anchor, &area);
    HWND bar = menubar_hwnd();
    float scale = (float)win_dpi(bar) / 96.f;
    int first = 0;
    Popup p = {0};
    p.draw = center_draw;
    p.ctx = &first;
    p.anchor = anchor;
    p.place = POP_BELOW_RIGHT;
    p.w = fminf(380.f, (area.right-area.left)/scale-20.f);
    p.h = fminf(windows.connected || local_count ? 460.f : 185.f, (area.bottom-anchor.bottom)/scale-20.f);
    if (p.w < 180.f || p.h < 178.f) {
        open_windows_notifications();
        return;
    }
    p.radius = 18.f;
    p.first_glass = true;
    p.menubar_surface = true;
    if (!popup_open(&p)) {
        open_windows_notifications();
        return;
    }
    center_open = true;
    trace("notice: center opened local=%u windows=%u connected=%u", local_count, windows.count, windows.connected);
    mark_seen();
    while (popup_step(&p)) {}
    popup_close(&p);
    center_open = false;
    if (p.result == 1) open_windows_notifications();
    if (p.result == 2) open_uri(L"ms-settings:notifications");
    if (p.result == 3) open_notification_setup();
}

static void add_history(const wchar_t *source, const wchar_t *title, const wchar_t *body)
{
    if (local_count < NOTICE_LOCAL_LIMIT) local_count++;
    memmove(local+1, local, (local_count-1)*sizeof local[0]);
    memset(local, 0, sizeof local[0]);
    wcsncpy(local[0].source, source, ARRAYSIZE(local[0].source)-1);
    wcsncpy(local[0].title, title, ARRAYSIZE(local[0].title)-1);
    wcsncpy(local[0].body, body, ARRAYSIZE(local[0].body)-1);
    if (center_open) popup_invalidate();
    else {
        unread_local = true;
        bump_badge();
    }
}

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
    if (bridge.thread) {
        SetEvent(bridge.stop);
        WaitForSingleObject(bridge.thread, INFINITE);
        CloseHandle(bridge.thread);
        CloseHandle(bridge.stop);
        bridge.thread = bridge.stop = NULL;
    }
    SecureZeroMemory(&windows, sizeof windows);
    SecureZeroMemory(&bridge.pending, sizeof bridge.pending);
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
    ui_draw_glyph(c, card->drive ? GL_DISK : card->from_app ? GL_BELL : GL_ENVELOPE, p+28.5f*s, p+29.5f*s,
                  (int)roundf(18.f*s), t.accent);
    ui_draw_text(c, card->source, tx, p+17.f*s,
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

static void drop_app_banners(void)
{
    bool changed = false;
    for (int i = count-1; i >= 0; i--) {
        if (!order[i]->from_app) continue;
        drop(order[i]);
        changed = true;
    }
    if (changed) restack(false);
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
            if (local_drive(card->drive)) open_uri(path);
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

static void expose_cards(void)
{
    restack(false);
    bool shown = false;
    for (int i = 0; i < count; i++) {
        NoticeCard *card = order[i];
        if (card->visible) continue;
        card->visible = true;
        shown = true;
        ShowWindow(card->hwnd, SW_SHOWNOACTIVATE);
        SetTimer(card->hwnd, NOTICE_EXPIRE, NOTICE_LIFE, NULL);
        trace("notice: %ls", card->drive ? L"drive connected" : card->from_app ? L"app banner shown" : L"preview shown");
    }
    if (shown) { play_notice_sound(); app_wake(); }
}

static void show(const wchar_t *source, const wchar_t *title, const wchar_t *body, wchar_t drive, bool from_app)
{
    if (!source[0]) source = L"Windows app";
    if (!title[0]) title = L"New notification";
    if (!from_app) add_history(source, title, body);
    if (app.fullscreen && (drive || from_app)) return;
    static bool registered;
    if (!registered) {
        WNDCLASSEXW wc = {0};
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = notice_proc;
        wc.hInstance = app.inst;
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        wc.lpszClassName = L"DockNotice";
        if (!RegisterClassExW(&wc)) return;
        registered = true;
    }
    if (count == NOTICE_STACK) drop(order[count-1]);
    NoticeCard *card = cards;
    while (card->hwnd) card++;
    NoticeRect area = notice_area();
    card->hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
                                L"DockNotice", APP_NAME L" notification", WS_POPUP,
                                area.right-2, area.top+2, 1, 1, NULL, NULL, app.inst, card);
    if (!card->hwnd) return;
    card->drive = drive;
    card->from_app = from_app;
    wcsncpy(card->source, source, ARRAYSIZE(card->source)-1);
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
    if (!from_app) expose_cards();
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
    show(APP_NAME, L"Test email notification", L"Preview only. No inbox was accessed.", 0, false);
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
        show(L"File Explorer", title, L"The drive is ready to open in File Explorer.", letter, false);
    }
}
