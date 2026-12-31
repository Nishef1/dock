#include "notice.h"
#include "notice_model.h"
#include "ui.h"
#include "popup.h"
#include "app/app.h"
#include "dock/dock.h"
#include "menubar/menubar.h"
#include "core/platform.h"
#include "shell/shell.h"
#include "system/notice_history.h"
#include <shellapi.h>
#include <dbt.h>
#include <dwmapi.h>
#include <windowsx.h>
#include <mmsystem.h>
#include <aclapi.h>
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
    wchar_t otp[12];
    RECT close, open, otp_rect;
    NoticeEntry entry;
} NoticeCard;

static NoticeCard cards[NOTICE_STACK];
static NoticeCard *order[NOTICE_STACK];
static int count;

#define NOTICE_LOCAL_LIMIT 16
#define NOTICE_POPUP_FRESH (UINT64_C(15) * 10000000)
#define NOTICE_WIRE_HISTORY 0x4c444e01u
#define NOTICE_WIRE_VERSION 0x4c444e02u
#define NOTICE_WIRE_BANNER 1u
#define NOTICE_WIRE_HEADER (offsetof(NoticeSnapshot, count) + sizeof(uint32_t))

typedef enum NoticeSource { NOTICE_SOURCE_NONE, NOTICE_SOURCE_WINDOWS, NOTICE_SOURCE_COMPANION } NoticeSource;

_Static_assert(offsetof(NoticeEntry, flags) == 708 && offsetof(NoticeEntry, app) == 712 &&
               NOTICE_WIRE_HEADER == 12, "Notice wire format");

static void show(const NoticeEntry *entry, wchar_t drive, bool from_app);
static void restack(bool redraw);
static void drop_app_banners(void);
static void expose_cards(void);
static void open_windows_notifications(void);

static struct {
    HANDLE stop, wake, thread;
    HWND window;
    NoticeHistory *history;
    uint32_t removed[NOTICE_LIMIT];
    unsigned removed_count;
    HWND popup;
    bool popup_native;
    SRWLOCK lock;
    NoticeSnapshot pending;
    NoticeSource source;
    bool posted;
} bridge = { .lock = SRWLOCK_INIT };

static NoticeSnapshot windows;
static NoticeSource windows_source;
static uint32_t seen[NOTICE_LIMIT], known[NOTICE_LIMIT];
static unsigned seen_count, known_count;
static NoticeEntry local[NOTICE_LOCAL_LIMIT];
static unsigned local_count;
static bool unread_local, unread_windows;
static float ring_time;
static bool center_open;
static HWINEVENTHOOK popup_watch, popup_shown;
static DWORD popup_pid;

#define NOTICE_APPS 24

typedef struct NoticeApp {
    wchar_t id[256], name[64], path[PATH_CAP];
    IconMips icon;
    bool ready;
} NoticeApp;

static NoticeApp apps[NOTICE_APPS];
static unsigned apps_count;

typedef struct SystemNotice { const wchar_t *id, *glyph, *page; } SystemNotice;

static const SystemNotice kSystemNotices[] = {
    {L"Windows.SystemToast.AutoPlay", GL_DISK, L"shell:MyComputerFolder"},
    {L"Windows.SystemToast.DeviceSetupManager", GL_DISK, L"shell:MyComputerFolder"},
    {L"Windows.SystemToast.NfpAppLaunch", GL_DISK, L"shell:MyComputerFolder"},
    {L"Windows.Defender.SecurityCenter", GL_SHIELD, L"windowsdefender:"},
    {L"Windows.SystemToast.SecurityAndMaintenance", GL_SHIELD, L"windowsdefender:"},
    {L"Windows.SystemToast.WindowsUpdate", GL_REFRESH, L"ms-settings:windowsupdate"},
    {L"Windows.SystemToast.DefaultAudioEndpoint", GL_VOLUME, L"ms-settings:sound"},
    {L"Windows.SystemToast.WiFiNetworkManager", GL_WIFI, L"ms-settings:network-wifi"},
    {L"Windows.SystemToast.StartupApp", GL_ROCKET, L"ms-settings:startupapps"},
    {L"Windows.SystemToast.TimeZoneChange", GL_CLOCK, L"ms-settings:dateandtime"},
    {L"Windows.SystemToast.", GL_SETTINGS, L"ms-settings:"},
};

static const SystemNotice *system_notice(const wchar_t *id)
{
    for (size_t i = 0; i < ARRAYSIZE(kSystemNotices); i++)
        if (!_wcsnicmp(id, kSystemNotices[i].id, wcslen(kSystemNotices[i].id))) return &kSystemNotices[i];
    return NULL;
}

static bool app_named(const wchar_t *name, const wchar_t *path, void *output)
{
    NoticeApp *a = output;
    if (_wcsicmp(name, a->name)) return true;
    wcsncpy(a->path, path, PATH_CAP - 1);
    return false;
}

static void load_apps(void)
{
    for (unsigned i = 0; WaitForSingleObject(bridge.stop, 0) == WAIT_TIMEOUT; i++) {
        AcquireSRWLockShared(&bridge.lock);
        bool pending = i < apps_count;
        ReleaseSRWLockShared(&bridge.lock);
        if (!pending) return;
        NoticeApp *a = &apps[i];
        if (a->ready) continue;
        if (!a->id[0] || swprintf(a->path, PATH_CAP, L"shell:AppsFolder\\%ls", a->id) < 0 ||
            !icon_load_without_shadow(a->path, 128, &a->icon)) {
            a->path[0] = 0;
            if (a->name[0] && !system_notice(a->id)) apps_visit_start(app_named, a);
            if (a->path[0]) icon_load_without_shadow(a->path, 128, &a->icon);
        }
        trace("notice: app resolved=%d icon=%d", a->path[0] != 0, a->icon.levels > 0);
        AcquireSRWLockExclusive(&bridge.lock);
        a->ready = true;
        ReleaseSRWLockExclusive(&bridge.lock);
        popup_invalidate();
        PostMessageW(bridge.window, WM_NOTICE_SNAPSHOT, 0, 0);
    }
}

static const NoticeApp *entry_app(const NoticeEntry *e)
{
    const NoticeApp *found = NULL;
    bool asked = false;
    AcquireSRWLockExclusive(&bridge.lock);
    for (unsigned i = 0; i < apps_count && !asked; i++) {
        if (wcscmp(apps[i].id, e->app) || wcscmp(apps[i].name, e->source)) continue;
        asked = true;
        if (apps[i].ready) found = &apps[i];
    }
    if (!asked && bridge.thread && apps_count < NOTICE_APPS) {
        NoticeApp *a = &apps[apps_count++];
        wcscpy(a->id, e->app);
        wcscpy(a->name, e->source);
        SetEvent(bridge.wake);
    }
    ReleaseSRWLockExclusive(&bridge.lock);
    return found;
}

static bool serve_requests(void)
{
    uint32_t ids[NOTICE_LIMIT];
    AcquireSRWLockExclusive(&bridge.lock);
    unsigned n = bridge.removed_count;
    memcpy(ids, bridge.removed, n * sizeof ids[0]);
    bridge.removed_count = 0;
    ReleaseSRWLockExclusive(&bridge.lock);
    unsigned done = 0;
    for (unsigned i = 0; i < n; i++) done += notice_history_remove(bridge.history, ids[i]);
    if (n) trace("notice: removed %u of %u from Windows", done, n);
    load_apps();
    return n != 0;
}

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
            HANDLE wait[] = {bridge.stop, ready, bridge.wake};
            DWORD signal;
            while ((signal = WaitForMultipleObjects(3, wait, FALSE, INFINITE)) == WAIT_OBJECT_0+2) serve_requests();
            if (signal != WAIT_OBJECT_0+1) {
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

static bool popup_active(void)
{
    AcquireSRWLockShared(&bridge.lock);
    HWND popup = bridge.popup_native ? NULL : bridge.popup;
    ReleaseSRWLockShared(&bridge.lock);
    DWORD cloaked = 0;
    return popup && SUCCEEDED(DwmGetWindowAttribute(popup, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && !cloaked;
}

static bool replace_popups(NoticeSnapshot *next, uint32_t *bannered)
{
    FILETIME clock;
    GetSystemTimeAsFileTime(&clock);
    uint64_t now = (uint64_t)clock.dwHighDateTime << 32 | clock.dwLowDateTime;
    uint32_t last = *bannered;
    bool found = false;
    for (unsigned i = 0; i < next->count; i++) {
        NoticeEntry *e = &next->entries[i];
        if (e->id <= last || e->time + NOTICE_POPUP_FRESH < now) continue;
        found = true;
        if (e->id > *bannered) *bannered = e->id;
        if (notice_history_has_actions(e->id)) {
            AcquireSRWLockExclusive(&bridge.lock);
            bridge.popup_native = true;
            HWND popup = bridge.popup;
            ReleaseSRWLockExclusive(&bridge.lock);
            ShowWindowAsync(popup, SW_SHOWNOACTIVATE);
            trace("notice: Windows popup kept for its buttons");
        } else {
            e->flags |= NOTICE_WIRE_BANNER;
            entry_app(e);
        }
    }
    if (found) load_apps();
    return found;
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
    NoticeHistory *history = bridge.history = notice_history_open();
    uint64_t shown = 0;
    uint32_t bannered = 0;
    unsigned pipe_wait = 0;
    bool waiting = false;
    HANDLE rest[] = {bridge.stop, bridge.wake};
    DWORD signal;
    do {
        HANDLE pipe = INVALID_HANDLE_VALUE;
        if (!pipe_wait)
            pipe = CreateFileW(path, GENERIC_READ, 0, NULL, OPEN_EXISTING,
                               FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, NULL);
        if (pipe == INVALID_HANDLE_VALUE) {
            pipe_wait = pipe_wait ? pipe_wait - 1u : 4u;
            uint64_t stamp = notice_history_stamp(history);
            bool popup = popup_active();
            waiting = waiting && popup;
            if ((stamp != shown || waiting) &&
                WaitForSingleObject(bridge.stop, shown && !popup ? 250 : 0) == WAIT_TIMEOUT) {
                notice_history_read(history, next);
                bool found = popup && replace_popups(next, &bannered);
                if (waiting && !found && stamp == shown) goto rest;
                if (found) waiting = false;
                push_snapshot(next, NOTICE_SOURCE_WINDOWS);
                SecureZeroMemory(next, sizeof *next);
                shown = stamp;
            }
        } else {
            bool had_snapshot = false;
            while (read_pipe(pipe, ready, next, (DWORD)NOTICE_WIRE_HEADER)) {
                if ((next->version != NOTICE_WIRE_VERSION && next->version != NOTICE_WIRE_HISTORY) ||
                    next->connected > 1 || next->count > NOTICE_LIMIT || (!next->connected && next->count)) break;
                DWORD bytes = next->version == NOTICE_WIRE_VERSION ? (DWORD)offsetof(NoticeEntry, app)
                                                                    : (DWORD)offsetof(NoticeEntry, flags);
                unsigned got = 0;
                memset(next->entries, 0, next->count * sizeof next->entries[0]);
                while (got < next->count && read_pipe(pipe, ready, &next->entries[got], bytes)) got++;
                if (got < next->count) break;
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
            pipe_wait = 0;
            if (had_snapshot && WaitForSingleObject(bridge.stop, 0) == WAIT_TIMEOUT) push_snapshot(NULL, NOTICE_SOURCE_NONE);
            shown = 0;
        }
    rest:
        signal = WaitForMultipleObjects(2, rest, FALSE, popup_active() ? 150 : 2000);
        if (signal == WAIT_OBJECT_0+1) {
            pipe_wait = 0;
            waiting = waiting || popup_active();
            if (serve_requests() && shown) shown = 1;
        }
    } while (signal != WAIT_OBJECT_0);
    notice_history_close(history);
    bridge.history = NULL;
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
    for (unsigned i = 0; i < local_count; i++) local[i].flags = 0;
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

static bool notice_popup(HWND h)
{
    wchar_t cls[40], path[MAX_PATH];
    RECT r;
    if (!GetClassNameW(h, cls, ARRAYSIZE(cls)) || wcscmp(cls, L"Windows.UI.Core.CoreWindow") ||
        !(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOPMOST) || h == GetForegroundWindow() ||
        !GetWindowRect(h, &r)) return false;
    MONITORINFO mi = { .cbSize = sizeof mi };
    if (!GetMonitorInfoW(MonitorFromWindow(h, MONITOR_DEFAULTTOPRIMARY), &mi)) return false;
    int width = r.right - r.left, unit = (int)win_dpi(h);
    if (width < unit * 3 || width > unit * 5 || r.bottom - r.top > (mi.rcMonitor.bottom - mi.rcMonitor.top) * 2 / 3)
        return false;
    window_process_path(h, path, ARRAYSIZE(path));
    return text_ends_with(path, L"\\ShellExperienceHost.exe");
}

static void CALLBACK popup_event(HWINEVENTHOOK hook, DWORD event, HWND h, LONG object, LONG child, DWORD thread, DWORD time)
{
    (void)hook; (void)thread; (void)time;
    if (object != OBJID_WINDOW || child != CHILDID_SELF || !app.cfg.notice_replace ||
        !windows.connected || windows_source != NOTICE_SOURCE_WINDOWS) return;
    if (event == EVENT_OBJECT_SHOW) {
        if (h == bridge.popup && popup_active()) ShowWindowAsync(h, SW_HIDE);
        return;
    }
    if (!notice_popup(h)) return;
    ShowWindowAsync(h, SW_HIDE);
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != popup_pid) {
        if (popup_shown) UnhookWinEvent(popup_shown);
        popup_shown = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, NULL, popup_event, pid, 0, WINEVENT_OUTOFCONTEXT);
        popup_pid = pid;
    }
    AcquireSRWLockExclusive(&bridge.lock);
    bridge.popup = h;
    bridge.popup_native = false;
    ReleaseSRWLockExclusive(&bridge.lock);
    SetEvent(bridge.wake);
    trace("notice: Windows popup hidden");
}

static const void *notice_wave(DWORD *bytes)
{
    HRSRC resource = FindResourceW(app.inst, MAKEINTRESOURCEW(207), MAKEINTRESOURCEW(10));
    HGLOBAL data = resource ? LoadResource(app.inst, resource) : NULL;
    if (bytes) *bytes = data ? SizeofResource(app.inst, resource) : 0;
    return data ? LockResource(data) : NULL;
}

static bool share_with_windows_popup(wchar_t *path)
{
    BYTE packages[SECURITY_MAX_SID_SIZE];
    DWORD size = sizeof packages;
    PACL before = NULL, after = NULL;
    PSECURITY_DESCRIPTOR descriptor = NULL;
    EXPLICIT_ACCESSW access = { .grfAccessPermissions = GENERIC_READ, .grfAccessMode = SET_ACCESS };
    access.Trustee.TrusteeForm = TRUSTEE_IS_SID;
    access.Trustee.ptstrName = (LPWSTR)packages;
    bool ok = CreateWellKnownSid(WinBuiltinAnyPackageSid, NULL, packages, &size) &&
              !GetNamedSecurityInfoW(path, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, &before, NULL, &descriptor) &&
              !SetEntriesInAclW(1, &access, before, &after) &&
              !SetNamedSecurityInfoW(path, SE_FILE_OBJECT, DACL_SECURITY_INFORMATION, NULL, NULL, after, NULL);
    if (after) LocalFree(after);
    if (descriptor) LocalFree(descriptor);
    return ok;
}

static void replace_windows_sound(bool on)
{
    static const wchar_t *const kEvents[] = {L"Notification.Default", L"Notification.IM", L"Notification.Mail",
                                             L"Notification.Reminder"};
    static const wchar_t kPrevious[] = L"DockPrevious";
    static bool replaced, checked;
    wchar_t folder[PATH_CAP], wave_path[PATH_CAP], key[128], current[PATH_CAP], previous[PATH_CAP];
    if ((checked && on == replaced) || !app_data_path(NULL, folder) || !app_data_path(L"notice.wav", wave_path)) return;
    if (on) {
        DWORD bytes = 0;
        const void *wave = notice_wave(&bytes);
        CreateDirectoryW(folder, NULL);
        if (!wave || !file_write(wave_path, wave, (int)bytes) ||
            !share_with_windows_popup(wave_path)) return;
    }
    checked = true;
    replaced = on;
    for (size_t i = 0; i < ARRAYSIZE(kEvents); i++) {
        swprintf(key, ARRAYSIZE(key), L"AppEvents\\Schemes\\Apps\\.Default\\%ls\\.Current", kEvents[i]);
        DWORD size = sizeof current, type = REG_SZ;
        if (RegGetValueW(HKEY_CURRENT_USER, key, NULL, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
                         &type, current, &size)) continue;
        bool ours = !_wcsicmp(current, wave_path);
        if (on && !ours) {
            if (!RegSetKeyValueW(HKEY_CURRENT_USER, key, kPrevious, type, current, size))
                RegSetKeyValueW(HKEY_CURRENT_USER, key, NULL, REG_SZ, wave_path,
                                (DWORD)((wcslen(wave_path) + 1) * sizeof(wchar_t)));
        } else if (!on) {
            size = sizeof previous;
            bool saved = !RegGetValueW(HKEY_CURRENT_USER, key, kPrevious, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ | RRF_NOEXPAND,
                                       &type, previous, &size);
            if (ours && saved && RegSetKeyValueW(HKEY_CURRENT_USER, key, NULL, type, previous, size)) continue;
            RegDeleteKeyValueW(HKEY_CURRENT_USER, key, kPrevious);
        }
    }
    trace("notice: Windows sound replaced=%d", on);
}

static void stop_bridge(void)
{
    if (popup_watch) UnhookWinEvent(popup_watch);
    if (popup_shown) UnhookWinEvent(popup_shown);
    popup_watch = popup_shown = NULL;
    popup_pid = 0;
    if (bridge.thread) {
        SetEvent(bridge.stop);
        WaitForSingleObject(bridge.thread, INFINITE);
        CloseHandle(bridge.thread);
        CloseHandle(bridge.stop);
        CloseHandle(bridge.wake);
        bridge.thread = bridge.stop = bridge.wake = NULL;
    }
    bridge.popup = NULL;
    bridge.popup_native = false;
    bridge.posted = false;
    bridge.source = NOTICE_SOURCE_NONE;
    windows_source = NOTICE_SOURCE_NONE;
    unread_windows = false;
    while (apps_count) icon_free(&apps[--apps_count].icon);
    SecureZeroMemory(apps, sizeof apps);
    SecureZeroMemory(&windows, sizeof windows);
    SecureZeroMemory(&bridge.pending, sizeof bridge.pending);
}

static void start_bridge(void)
{
    if (!bridge.window || bridge.thread) return;
    load_seen();
    bridge.stop = CreateEventW(NULL, TRUE, FALSE, NULL);
    bridge.wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!bridge.stop || !bridge.wake) {
        if (bridge.stop) CloseHandle(bridge.stop);
        if (bridge.wake) CloseHandle(bridge.wake);
        bridge.stop = bridge.wake = NULL;
        return;
    }
    bridge.thread = CreateThread(NULL, 0, read_snapshots, NULL, 0, NULL);
    if (!bridge.thread) {
        CloseHandle(bridge.stop);
        CloseHandle(bridge.wake);
        bridge.stop = bridge.wake = NULL;
        return;
    }
    popup_watch = SetWinEventHook(EVENT_OBJECT_UNCLOAKED, EVENT_OBJECT_UNCLOAKED, NULL, popup_event, 0, 0,
                                  WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}

void notice_apply(void)
{
    if (app.cfg.notice_replace) {
        start_bridge();
        replace_windows_sound(bridge.thread && app.cfg.notice_sound);
    } else {
        replace_windows_sound(false);
        drop_app_banners();
        stop_bridge();
        menubar_repaint();
    }
}

void notice_listen(HWND window)
{
    if (!window) return;
    bridge.window = window;
    notice_apply();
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
    if (!bridge.posted) {
        ReleaseSRWLockExclusive(&bridge.lock);
        if (count) restack(true);
        return;
    }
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
            if (notice_should_banner(windows_source == NOTICE_SOURCE_WINDOWS || notice_new_id(old_ids, old_count, e->id),
                                     (e->flags & NOTICE_WIRE_BANNER) != 0, center_open, app.fullscreen))
                selected[n++] = i;
        }
        if (n) {
            while (n) {
                show(&windows.entries[selected[--n]], 0, true);
            }
            expose_cards();
        }
    }
    if (center_open) popup_invalidate();
    trace("notice: Windows snapshot connected=%u count=%u", windows.connected, windows.count);
}

static ULONGLONG focus_until;
static bool focus_on, focus_timed;

bool notice_focus_active(void)
{
    if (!focus_on) return false;
    if (focus_timed && GetTickCount64() >= focus_until) {
        focus_on = focus_timed = false;
        focus_until = 0;
        return false;
    }
    return true;
}

int notice_focus_remaining_seconds(void)
{
    if (!notice_focus_active()) return 0;
    if (!focus_timed) return -1;
    ULONGLONG now = GetTickCount64();
    return focus_until > now ? (int)((focus_until - now + 999ull) / 1000ull) : 0;
}

void notice_focus_set(int minutes)
{
    if (minutes == 0) {
        focus_on = focus_timed = false;
        focus_until = 0;
    } else if (minutes < 0) {
        focus_on = true;
        focus_timed = false;
        focus_until = 0;
    } else {
        focus_on = focus_timed = true;
        focus_until = GetTickCount64() + (ULONGLONG)minutes * 60000ull;
    }
    menubar_repaint();
}

void notice_focus_tick(void)
{
    if (focus_on && focus_timed && GetTickCount64() >= focus_until) {
        focus_on = focus_timed = false;
        focus_until = 0;
        const void *wave = app.cfg.notice_sound ? notice_wave(NULL) : NULL;
        if (wave) PlaySoundW((LPCWSTR)wave, NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT | SND_NOSTOP);
        menubar_repaint();
    }
}

bool notice_unread(void) { return unread_local || unread_windows; }
bool notice_badge_busy(void) { return notice_unread() && ring_time > 0.f; }
float notice_badge_scale(void) { return notice_badge_radius(notice_badge_remaining(ring_time)); }
float notice_bell_tilt(void) { return notice_bell_angle(ring_time); }

void notice_badge_frame(float dt)
{
    ring_time = fmaxf(0.f, ring_time - dt / NOTICE_RING_SECONDS);
}

#define NOTICE_CHROME 104.f
#define NOTICE_ROW 72.f

typedef struct CenterView {
    int first;
    NoticeEntry opened;
} CenterView;

static bool entry_local(const NoticeEntry *e) { return e >= local && e < local + NOTICE_LOCAL_LIMIT; }

static bool entry_new(const NoticeEntry *e)
{
    return entry_local(e) ? e->flags != 0 : notice_new_id(known, known_count, e->id);
}

static unsigned center_entries(NoticeEntry **out)
{
    unsigned n = 0, l = 0, w = 0;
    while (l < local_count || w < windows.count)
        out[n++] = w == windows.count || (l < local_count && local[l].time >= windows.entries[w].time)
                       ? &local[l++] : &windows.entries[w++];
    return n;
}

static void forget_apps(void)
{
    AcquireSRWLockExclusive(&bridge.lock);
    bool idle = true;
    for (unsigned i = 0; i < apps_count; i++) idle = idle && apps[i].ready;
    if (idle) {
        while (apps_count) icon_free(&apps[--apps_count].icon);
        memset(apps, 0, sizeof apps);
    }
    ReleaseSRWLockExclusive(&bridge.lock);
}

static void forget_entry(NoticeEntry *e)
{
    NoticeEntry *list = entry_local(e) ? local : windows.entries;
    unsigned *left = entry_local(e) ? &local_count : &windows.count;
    if (list != local) {
        AcquireSRWLockExclusive(&bridge.lock);
        if (bridge.removed_count < NOTICE_LIMIT) bridge.removed[bridge.removed_count++] = e->id;
        ReleaseSRWLockExclusive(&bridge.lock);
        SetEvent(bridge.wake);
    }
    (*left)--;
    memmove(e, e + 1, (size_t)(list + *left - e) * sizeof *e);
    SecureZeroMemory(list + *left, sizeof *e);
}

static void forget_all(void)
{
    trace("notice: cleared local=%u windows=%u", local_count, windows.count);
    while (windows.count) forget_entry(&windows.entries[windows.count - 1]);
    while (local_count) forget_entry(&local[local_count - 1]);
}

static void forget_id(uint32_t id)
{
    for (unsigned i = 0; id && i < windows.count; i++)
        if (windows.entries[i].id == id) { forget_entry(&windows.entries[i]); return; }
}

static bool is_autoplay_notice(const NoticeEntry *e)
{
    return wcsstr(e->source, L"AutoPlay") || wcsstr(e->title, L"AutoPlay") ||
           wcsstr(e->app, L"AutoPlay");
}

static void open_entry(const NoticeEntry *e)
{
    const SystemNotice *system = system_notice(e->app);
    const NoticeApp *a = entry_app(e);
    bool opened = false;
    if (is_autoplay_notice(e)) opened = open_uri(L"shell:MyComputerFolder");
    if (!opened) opened = dock_show_app(e->app, e->source);
    if (!opened && a && a->path[0]) opened = open_uri(a->path);
    if (!opened && system) opened = open_uri(system->page);
    trace("notice: opened from the center=%d", opened);
    if (opened) forget_id(e->id);
    else open_windows_notifications();
}

static void draw_entry_icon(Canvas *c, const UiTheme *t, const NoticeEntry *e, const wchar_t *glyph,
                            float x, float y, float size)
{
    const NoticeApp *a = entry_app(e);
    if (a && a->icon.levels) {
        canvas_image(c, icon_pick(&a->icon, size), x, y, size, 1.f, 1.f);
        return;
    }
    const SystemNotice *system = system_notice(e->app);
    canvas_rrect(c, x, y, size, size, size*.27f, t->tile_on, t->sep, size*.017f);
    ui_draw_glyph(c, system ? system->glyph : glyph, x+size*.5f, y+size*.5f, (int)lroundf(size*.52f), t->accent);
}

static void entry_age(const NoticeEntry *e, wchar_t *out, size_t cap)
{
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    NoticeAge age = notice_age((uint64_t)now.dwHighDateTime << 32 | now.dwLowDateTime, e->time);
    out[0] = 0;
    if (age.unit == 'n') swprintf(out, cap, L"now");
    else if (age.unit) swprintf(out, cap, L"%u%lc ago", age.value, (wint_t)age.unit);
}

static void center_row(Popup *p, Ui *u, NoticeEntry *e, int row, float x, float y, float w, float h)
{
    CenterView *view = p->ctx;
    float s = u->s, close_x = x+w-18.f*s, close_y = y+17.f*s;
    int id = 100 + row;
    bool over = ui_inside(u, x, y, w, h), fresh = entry_new(e);
    UiMotion motion = ui_control_motion(u, id, over, over && u->active == id && u->down);
    Rgba fill = fresh ? u->th.accent : u->th.hover;
    if (fresh) fill.a *= .13f;
    canvas_rrect(u->c, x, y, w, h, UI_RADIUS_CARD*s, fill, u->th.sep, .6f*s);
    Rgba lit = u->th.hover;
    lit.a *= motion.hover + motion.press;
    canvas_rrect(u->c, x, y, w, h, UI_RADIUS_CARD*s, lit, lit, 0.f);
    draw_entry_icon(u->c, &u->th, e, GL_BELL, x+UI_PAD_CARD*s, y+(h-36.f*s)*.5f, 36.f*s);

    bool over_close = over && ui_inside(u, close_x-12.f*s, close_y-12.f*s, 24.f*s, 24.f*s);
    bool remove = over && ui_round_button(u, 200 + row, close_x, close_y, 9.f*s, GL_CLOSE, false, true);
    wchar_t age[24];
    entry_age(e, age, ARRAYSIZE(age));
    int small_px = (int)lroundf(11.f*s);
    float tx = x+(UI_PAD_CARD+36.f+UI_PAD_CARD)*s, right = x+w-UI_PAD_CARD*s;
    float edge = over ? close_x-14.f*s : age[0] ? right-ui_text_w(age, small_px, FW_NORMAL)-8.f*s : right;
    if (!over) ui_draw_text(u->c, age, right, y+15.f*s, small_px, FW_NORMAL, u->th.text2, UI_RIGHT, 0.f);
    ui_draw_text(u->c, e->source, tx, y+15.f*s, small_px, FW_MEDIUM, u->th.text2, UI_LEFT, edge-tx);
    if (fresh) canvas_rrect(u->c, right-8.f*s, y+36.f*s, 8.f*s, 8.f*s, 4.f*s, u->th.accent, u->th.accent, 0.f);
    float room = right-tx-(fresh ? 16.f*s : 0.f);
    ui_draw_text(u->c, e->title, tx, y+(e->body[0] ? 32.f : 39.f)*s, (int)lroundf(13.f*s),
                 fresh ? FW_SEMIBOLD : FW_MEDIUM, u->th.text, UI_LEFT, room);
    ui_draw_text(u->c, e->body, tx, y+49.f*s, (int)lroundf(12.f*s), FW_NORMAL, u->th.text2, UI_LEFT, room);

    if (remove) {
        forget_entry(e);
        u->again = true;
    } else if (!over_close && ui_hit(u, id, x, y, w, h)) {
        view->opened = *e;
        p->result = 4;
        p->done = true;
    }
}

static void center_draw(Popup *p, Ui *u)
{
    CenterView *view = p->ctx;
    NoticeEntry *entries[NOTICE_LIMIT + NOTICE_LOCAL_LIMIT];
    unsigned total = center_entries(entries), fresh = 0;
    for (unsigned i = 0; i < total; i++) fresh += entry_new(entries[i]);
    float s = u->s, ox = p->ox, oy = p->oy, width = p->w * s, row_h = NOTICE_ROW * s;
    int visible = (int)fmaxf(1.f, (p->h - NOTICE_CHROME + 1.f) / NOTICE_ROW);
    int max_first = (int)total > visible ? (int)total - visible : 0;
    if (u->wheel > 0.f || u->key == VK_UP) view->first--;
    if (u->wheel < 0.f || u->key == VK_DOWN) view->first++;
    if (u->key == VK_PRIOR) view->first -= visible;
    if (u->key == VK_NEXT) view->first += visible;
    if (view->first > max_first) view->first = max_first;
    if (view->first < 0) view->first = 0;

    float head = oy+26.f*s;
    int title_px = (int)lroundf(17.f*s), small_px = (int)lroundf(12.f*s);
    ui_draw_text(u->c, L"Notifications", ox+UI_INSET_TEXT*s, head, title_px, FW_SEMIBOLD, u->th.text, UI_LEFT, 0.f);
    if (fresh) {
        wchar_t label[24];
        swprintf(label, ARRAYSIZE(label), L"%u new", fresh);
        float tag_x = ox+(UI_INSET_TEXT+UI_GAP)*s+ui_text_w(L"Notifications", title_px, FW_SEMIBOLD);
        float tag_w = ui_text_w(label, small_px, FW_SEMIBOLD)+16.f*s;
        canvas_rrect(u->c, tag_x, head-10.f*s, tag_w, 20.f*s, 10.f*s, u->th.accent, u->th.accent, 0.f);
        ui_draw_text(u->c, label, tag_x+tag_w*.5f, head, small_px, FW_SEMIBOLD, u->th.on_accent, UI_CENTER, 0.f);
    }
    bool clear = total && ui_link(u, 1, ox+width-UI_INSET_ROW*s, head, L"Clear all", small_px, UI_RIGHT);

    if (!total) {
        float middle = oy+(p->h*.5f-4.f)*s;
        ui_draw_glyph(u->c, GL_BELL, ox+width*.5f, middle-30.f*s, (int)lroundf(24.f*s), u->th.text3);
        ui_draw_text(u->c, windows.connected ? L"No notifications" : L"Windows history not connected",
                     ox+width*.5f, middle, (int)lroundf(14.f*s), FW_SEMIBOLD, u->th.text, UI_CENTER, width-24.f*s);
        ui_draw_text(u->c, windows.connected ? L"You're all caught up." : L"Set up Windows access to show existing notifications.",
                     ox+width*.5f, middle+22.f*s, small_px, FW_NORMAL, u->th.text2, UI_CENTER, width-24.f*s);
    }
    for (int row = 0; row < visible && (unsigned)(row+view->first) < total; row++) {
        unsigned before = local_count + windows.count;
        center_row(p, u, entries[row+view->first], row, ox+UI_INSET_CARD*s, oy+52.f*s+(float)row*row_h, width-2.f*UI_INSET_CARD*s, row_h-UI_GAP*s);
        if (local_count + windows.count != before) break;
    }
    if (max_first) {
        float track = (float)visible * row_h - UI_GAP*s;
        float thumb = fmaxf(16.f*s, track * (float)visible / (float)total);
        float y = oy+52.f*s+(track-thumb)*(float)view->first/(float)max_first;
        canvas_rrect(u->c, ox+width-7.f*s, y, 3.f*s, thumb, 1.5f*s, u->th.text3, u->th.text3, 0.f);
    }
    if (clear) {
        forget_all();
        u->again = true;
    }
    float footer_y = oy+(p->h-23.f)*s;
    if (ui_link(u, 2, ox+UI_INSET_ROW*s, footer_y, L"Windows notifications", small_px, UI_LEFT)) {
        p->result = 1;
        p->done = true;
    }
    if (p->w >= 300.f && ui_link(u, 3, ox+width-UI_INSET_ROW*s, footer_y,
                                windows.connected ? L"Banner settings" : L"Set up access", small_px, UI_RIGHT)) {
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

int notice_center(RECT anchor, bool open_native_if_disconnected, const PopupBar *bar)
{
    if (center_open) return -1;
    if (open_native_if_disconnected && !windows.connected && !local_count) {
        open_windows_notifications();
        return -1;
    }
    RECT area;
    popup_work_area(&anchor, &area);
    HWND mb = menubar_hwnd();
    float scale = (float)win_dpi(mb) / 96.f;
    CenterView view = {0};
    unsigned total = local_count + windows.count;
    Popup p = {0};
    p.draw = center_draw;
    p.ctx = &view;
    p.anchor = anchor;
    p.place = POP_BELOW_RIGHT;
    p.w = fminf(380.f, (area.right-area.left)/scale-20.f);
    p.h = fminf(fmaxf(190.f, NOTICE_CHROME + NOTICE_ROW * fminf((float)total, 6.f)), (area.bottom-anchor.bottom)/scale-20.f);
    if (p.w < 180.f || p.h < 178.f) {
        open_windows_notifications();
        return -1;
    }
    p.radius = UI_RADIUS_PANEL;
    p.first_glass = true;
    p.menubar_surface = true;
    popup_set_bar(&p, bar);
    if (!popup_open(&p)) {
        open_windows_notifications();
        return -1;
    }
    center_open = true;
    known_count = seen_count;
    memcpy(known, seen, seen_count * sizeof seen[0]);
    if (apps_count == NOTICE_APPS) forget_apps();
    trace("notice: center opened local=%u windows=%u connected=%u", local_count, windows.count, windows.connected);
    mark_seen();
    while (popup_step(&p)) {}
    popup_close(&p);
    center_open = false;
    if (p.result == 1) open_windows_notifications();
    if (p.result == 2) open_uri(L"ms-settings:notifications");
    if (p.result == 3) open_notification_setup();
    if (p.result == 4) open_entry(&view.opened);
    return p.switch_to;
}

static void add_history(const NoticeEntry *entry)
{
    if (local_count < NOTICE_LOCAL_LIMIT) local_count++;
    memmove(local+1, local, (local_count-1)*sizeof local[0]);
    local[0] = *entry;
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    local[0].time = (uint64_t)now.dwHighDateTime << 32 | now.dwLowDateTime;
    local[0].flags = !center_open;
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
    replace_windows_sound(false);
    stop_bridge();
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
    ui_panel(c, &g, card->x, card->y, p, p, w, h, UI_RADIUS_PANEL*s, s);
    glass_free(&g);
    const NoticeEntry *e = &card->entry;
    float tx = p + (UI_INSET_TEXT+40.f+UI_PAD_CARD)*s, right = p+w-UI_INSET_TEXT*s, icon = 40.f*s;
    float cx = p+w-20.f*s, cy = p+18.f*s;
    draw_entry_icon(c, &t, e, card->drive ? GL_DISK : card->from_app ? GL_BELL : GL_ENVELOPE,
                    p+UI_INSET_TEXT*s, p+18.5f*s, icon);
    int small_px = (int)roundf(11.f*s);
    ui_draw_text(c, e->source, tx, p+18.f*s, small_px, FW_MEDIUM, t.text2, UI_LEFT, cx-16.f*s-tx);
    ui_draw_text(c, e->title, tx, p+(e->body[0] ? 37.f : 45.f)*s, (int)roundf(14.f*s), FW_SEMIBOLD, t.text, UI_LEFT, right-tx);
    ui_draw_text(c, e->body, tx, p+57.f*s, (int)roundf(12.f*s), FW_NORMAL, t.text2, UI_LEFT, right-tx);
    if (card->tracking) {
        canvas_rrect(c, cx-10.f*s, cy-10.f*s, 20.f*s, 20.f*s, 10.f*s, t.hover, t.sep, 0.f);
        ui_draw_glyph_centered(c, GL_CLOSE, cx, cy, (int)roundf(10.f*s), t.text);
    } else ui_draw_text(c, L"now", right, p+18.f*s, small_px, FW_NORMAL, t.text2, UI_RIGHT, 0.f);
    card->close = (RECT){(LONG)(cx-14.f*s),(LONG)(cy-14.f*s),(LONG)(cx+14.f*s),(LONG)(cy+14.f*s)};
    if (card->drive) {
        float ay = p+71.f*s, aw = 67.f*s, ah = 24.f*s;
        canvas_rrect(c, tx, ay, aw, ah, UI_RADIUS_CONTROL*s, t.tile_on, t.sep, fmaxf(1.f, 0.6f*s));
        ui_draw_text(c, L"Open", tx+aw*.5f, ay+ah*.5f, (int)roundf(11.f*s), FW_SEMIBOLD, t.text, UI_CENTER, 0);
        card->open = (RECT){(LONG)tx,(LONG)ay,(LONG)(tx+aw),(LONG)(ay+ah)};
    } else if (card->otp[0]) {
        wchar_t label[24];
        swprintf(label, ARRAYSIZE(label), L"Copy %ls", card->otp);
        int lpx = (int)roundf(11.f*s);
        float ay = p+71.f*s, aw = ui_text_w(label, lpx, FW_SEMIBOLD) + 20.f*s, ah = 24.f*s;
        canvas_rrect(c, tx, ay, aw, ah, UI_RADIUS_CONTROL*s, t.accent, t.accent, 0.f);
        ui_draw_text(c, label, tx+aw*.5f, ay+ah*.5f, lpx, FW_SEMIBOLD, t.on_accent, UI_CENTER, 0);
        card->otp_rect = (RECT){(LONG)tx,(LONG)ay,(LONG)(tx+aw),(LONG)(ay+ah)};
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
    NoticePose pose = notice_pose(time, card->closing, popup_elastic());
    int travel = system_reduces_motion() ? 0 : (int)roundf(28.f * card->dpi * pose.shift);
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
            paint(card);
            present(card, true);
        }
        return 0;
    case WM_MOUSELEAVE:
        card->tracking = false;
        if (card->closing) return 0;
        SetTimer(h, NOTICE_EXPIRE, 2000, NULL);
        paint(card);
        present(card, true);
        return 0;
    case WM_LBUTTONUP: {
        POINT p = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (PtInRect(&card->close, p)) dismiss(card);
        else if (card->otp[0] && PtInRect(&card->otp_rect, p)) {
            clipboard_set_text(h, card->otp);
            dismiss(card);
        } else if (card->drive && PtInRect(&card->open, p)) {
            wchar_t path[] = {card->drive, L':', L'\\', 0};
            if (local_drive(card->drive)) open_uri(path);
            dismiss(card);
        } else if (!card->drive && !card->closing) {
            NoticeEntry entry = card->entry;
            bool from_app = card->from_app;
            dismiss(card);
            if (from_app) open_entry(&entry);
        }
        return 0;
    }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void play_notice_sound(void)
{
    if (notice_focus_active()) return;
    const void *wave = app.cfg.notice_sound ? notice_wave(NULL) : NULL;
    if (wave) PlaySoundW((LPCWSTR)wave, NULL, SND_MEMORY | SND_ASYNC | SND_NODEFAULT | SND_NOSTOP);
}

static void expose_cards(void)
{
    restack(false);
    bool shown = false, sounded = false;
    for (int i = 0; i < count; i++) {
        NoticeCard *card = order[i];
        if (card->visible) continue;
        card->visible = true;
        shown = true;
        sounded = sounded || (card->from_app && windows_source == NOTICE_SOURCE_WINDOWS);
        ShowWindow(card->hwnd, SW_SHOWNOACTIVATE);
        SetTimer(card->hwnd, NOTICE_EXPIRE, NOTICE_LIFE, NULL);
        trace("notice: %ls", card->drive ? L"drive connected" : card->from_app ? L"app banner shown" : L"preview shown");
    }
    if (shown && !sounded) play_notice_sound();
    if (shown) app_wake();
}

static void show(const NoticeEntry *entry, wchar_t drive, bool from_app)
{
    if (!from_app) add_history(entry);
    if (notice_focus_active() && (drive || from_app)) return;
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
    card->entry = *entry;
    if (!drive) notice_find_otp(entry->title, entry->body, card->otp);
    else card->otp[0] = 0;
    if (!card->entry.source[0]) wcscpy(card->entry.source, L"Windows app");
    if (!card->entry.title[0]) wcscpy(card->entry.title, L"New notification");
    card->dpi = (float)win_dpi(card->hwnd) / 96.f;
    float s = card->dpi;
    card->pad = (int)roundf(25.f*s);
    card->body_w = (int)fminf(360.f*s, (float)(area.right-area.left)-26.f*s);
    card->body_h = (int)roundf((drive || card->otp[0] ? 106.f : 77.f)*s);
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
    show(&(NoticeEntry){ .source = APP_NAME, .title = L"Test email notification",
                         .body = L"Preview only. No inbox was accessed." }, 0, false);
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
        NoticeEntry entry = { .source = L"File Explorer", .body = L"The drive is ready to open in File Explorer." };
        swprintf(entry.title, ARRAYSIZE(entry.title), L"Drive %lc: connected", letter);
        show(&entry, letter, false);
    }
}
