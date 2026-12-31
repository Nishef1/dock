#include "tray_host.h"
#include "tray_input.h"
#include "badge_memory.h"
#include "core/platform.h"
#include "render/canvas.h"
#include "render/icon_source.h"
#include <shellapi.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include "shell/shell.h"

#define HOST_ICONS 64
#define HOST_OVERLAYS 32
#define HOST_SYNC_TIMER 1
#define HOST_BADGE_TIMER 2
#define HOST_BADGE_SETTLE_MS 800
#define HOST_RECOVER_TRIES 5
#define BADGE_FILE L"badges.bin"
#define TASKBAR_SET_OVERLAY (WM_USER + 79)
#define TASKBAND_PROP L"TaskbandHWND"

typedef struct WireIcon {
    DWORD cbSize, hWnd;
    UINT uID, uFlags, uCallbackMessage;
    DWORD hIcon;
    WCHAR szTip[128];
    DWORD dwState, dwStateMask;
    WCHAR szInfo[256];
    UINT uVersion;
    WCHAR szInfoTitle[64];
    DWORD dwInfoFlags;
    GUID guidItem;
    DWORD hBalloonIcon;
} WireIcon;

typedef struct WireTray {
    DWORD magic, message;
    WireIcon icon;
} WireTray;

typedef struct HostIcon {
    uint32_t serial;
    HWND owner;
    DWORD pid;
    uint64_t app;
    UINT uid, callback, version;
    GUID guid;
    bool hidden;
    uint8_t lightness;
    wchar_t tip[128];
    TrayBitmap art;
} HostIcon;

typedef struct HostOverlay {
    HWND window;
    DWORD pid;
    bool recalled;
    TrayBitmap art;
} HostOverlay;

typedef struct IconIdentity {
    uint32_t serial;
    HWND owner;
    UINT uid;
    GUID guid;
    bool hidden, used, drawn;
    wchar_t tip[96];
} IconIdentity;

typedef struct MissingIcon {
    HWND owner;
    UINT uid;
    int tries;
} MissingIcon;

typedef enum HostChange { HOST_SAME, HOST_PAINT, HOST_LIST } HostChange;

static SRWLOCK lock = SRWLOCK_INIT;
static struct {
    HANDLE thread, ready;
    DWORD thread_id;
    HWND host, zone, tasks, real, listener;
    RECT area;
    UINT message, taskbar_created, button_created;
    uint32_t serial;
    int count, overlay_count;
    HostIcon icons[HOST_ICONS];
    HostOverlay overlays[HOST_OVERLAYS];
    BadgeMemory *badges;
    bool badge_pending;
    int missing_count;
    MissingIcon missing[HOST_ICONS];
} H;

static HANDLE wire_handle(DWORD value)
{
    return (HANDLE)(LONG_PTR)(LONG)value;
}

static bool bitmap_from_icon(HICON icon, TrayBitmap *out)
{
    Image image = {0};
    if (!icon_render_hicon(icon, &image)) return false;
    int side = image.w > image.h ? image.w : image.h;
    int size = side < TRAY_PX ? side : TRAY_PX;
    bool ok = false;
    if (image.w == size && image.h == size) {
        memcpy(out->px, image.px, (size_t)size * (size_t)size * sizeof *out->px);
        ok = true;
    } else {
        Canvas canvas = {0};
        if (canvas_resize(&canvas, size, size)) {
            canvas_clear(&canvas);
            canvas_image(&canvas, &image, 0.f, 0.f, (float)size, 1.f, 1.f);
            memcpy(out->px, canvas.px, (size_t)size * (size_t)size * sizeof *out->px);
            canvas_free(&canvas);
            ok = true;
        }
    }
    out->size = ok ? size : 0;
    image_free(&image);
    return ok;
}

static uint64_t window_app(HWND window)
{
    wchar_t path[MAX_PATH] = L"";
    window_process_path(window, path, ARRAYSIZE(path));
    if (!path[0]) return 0;
    CharLowerW(path);
    return badge_hash(path, wcslen(path) * sizeof *path);
}

static void settle_badges_soon(bool restart)
{
    if (H.badge_pending && !restart) return;
    H.badge_pending = SetTimer(H.host, HOST_BADGE_TIMER, HOST_BADGE_SETTLE_MS, NULL) != 0;
}

static bool badge_app(const HostIcon *icon)
{
    if (!icon->app) return false;
    if (badge_knows_app(H.badges, icon->app)) return true;
    for (int i = 0; i < H.overlay_count; i++)
        if (H.overlays[i].pid == icon->pid) return true;
    return false;
}

static int find_icon(HWND owner, UINT uid, const GUID *guid)
{
    for (int i = 0; i < H.count; i++) {
        if (guid) {
            if (IsEqualGUID(&H.icons[i].guid, guid)) return i;
        } else if (H.icons[i].owner == owner && H.icons[i].uid == uid) return i;
    }
    return -1;
}

static void drop_dead_icons(void)
{
    for (int i = H.count - 1; i >= 0; i--)
        if (!IsWindow(H.icons[i].owner)) H.icons[i] = H.icons[--H.count];
}

static HostChange apply_icon(DWORD message, const WireIcon *wire)
{
    if (message != NIM_ADD && message != NIM_MODIFY && message != NIM_DELETE &&
        message != NIM_SETVERSION) return HOST_SAME;
    HWND owner = (HWND)wire_handle(wire->hWnd);
    const GUID *guid = (wire->uFlags & NIF_GUID) && !IsEqualGUID(&wire->guidItem, &GUID_NULL)
        ? &wire->guidItem : NULL;
    if (message == NIM_SETVERSION) {
        AcquireSRWLockExclusive(&lock);
        int found = find_icon(owner, wire->uID, guid);
        if (found >= 0) H.icons[found].version = wire->uVersion;
        ReleaseSRWLockExclusive(&lock);
        return HOST_SAME;
    }
    TrayBitmap art;
    bool drawn = message != NIM_DELETE && (wire->uFlags & NIF_ICON) && wire->hIcon &&
                 bitmap_from_icon((HICON)wire_handle(wire->hIcon), &art);
    HostChange change = HOST_SAME;
    bool badge_state = false;
    AcquireSRWLockExclusive(&lock);
    int i = find_icon(owner, wire->uID, guid);
    if (message == NIM_DELETE) {
        if (i >= 0) {
            H.icons[i] = H.icons[--H.count];
            change = HOST_LIST;
        }
    } else {
        if (i < 0 && owner) {
            if (H.count == HOST_ICONS) drop_dead_icons();
            if (H.count < HOST_ICONS) {
                i = H.count++;
                memset(&H.icons[i], 0, sizeof H.icons[i]);
                H.icons[i].serial = ++H.serial;
                change = HOST_LIST;
            }
        }
        if (i >= 0) {
            HostIcon *icon = &H.icons[i];
            if (icon->owner != owner) {
                GetWindowThreadProcessId(owner, &icon->pid);
                icon->app = window_app(owner);
            }
            icon->owner = owner;
            icon->uid = wire->uID;
            if (guid) icon->guid = *guid;
            if (wire->uFlags & NIF_MESSAGE) icon->callback = wire->uCallbackMessage;
            if (wire->uFlags & NIF_TIP) {
                memcpy(icon->tip, wire->szTip, sizeof icon->tip - sizeof *icon->tip);
                icon->tip[ARRAYSIZE(icon->tip) - 1] = 0;
            }
            if ((wire->uFlags & NIF_STATE) && (wire->dwStateMask & NIS_HIDDEN)) {
                bool hidden = (wire->dwState & NIS_HIDDEN) != 0;
                if (hidden != icon->hidden) change = HOST_LIST;
                icon->hidden = hidden;
            }
            if (drawn && (icon->art.size != art.size ||
                          memcmp(icon->art.px, art.px, (size_t)art.size * (size_t)art.size * sizeof *art.px))) {
                icon->art.size = art.size;
                memcpy(icon->art.px, art.px, (size_t)art.size * (size_t)art.size * sizeof *art.px);
                icon->lightness = tray_pixels_lightness(art.px, art.size);
                if (change == HOST_SAME) change = HOST_PAINT;
                badge_state = badge_app(icon);
            }
        }
    }
    ReleaseSRWLockExclusive(&lock);
    if (badge_state) settle_badges_soon(false);
    return change;
}

static const HostIcon *process_icon(DWORD pid)
{
    for (int i = 0; i < H.count; i++)
        if (H.icons[i].pid == pid && H.icons[i].app && H.icons[i].art.size) return &H.icons[i];
    return NULL;
}

static uint64_t icon_state(const HostIcon *icon)
{
    return badge_hash(icon->art.px, tray_bitmap_bytes(&icon->art));
}

static bool learn_badges(void)
{
    bool changed = false;
    for (int i = 0; i < H.overlay_count; i++) {
        const HostOverlay *overlay = &H.overlays[i];
        const HostIcon *icon = overlay->recalled ? NULL : process_icon(overlay->pid);
        if (!icon) continue;
        if (!H.badges && !(H.badges = calloc(1, sizeof *H.badges))) return false;
        changed |= badge_learn(H.badges, icon->app, icon_state(icon), &overlay->art);
    }
    return changed;
}

static bool recall_badges(void)
{
    bool changed = false;
    for (int i = H.overlay_count - 1; i >= 0; i--)
        if (H.overlays[i].recalled) {
            H.overlays[i] = H.overlays[--H.overlay_count];
            changed = true;
        }
    int reported = H.overlay_count;
    for (int i = 0; i < H.count && H.overlay_count < HOST_OVERLAYS; i++) {
        const HostIcon *icon = &H.icons[i];
        if (process_icon(icon->pid) != icon) continue;
        bool known = false;
        for (int k = 0; k < reported; k++) known |= H.overlays[k].pid == icon->pid;
        const TrayBitmap *badge = known ? NULL : badge_recall(H.badges, icon->app, icon_state(icon));
        if (!badge) continue;
        H.overlays[H.overlay_count++] = (HostOverlay){NULL, icon->pid, true, *badge};
        changed = true;
    }
    return changed;
}

static void settle_badges(void)
{
    KillTimer(H.host, HOST_BADGE_TIMER);
    H.badge_pending = false;
    AcquireSRWLockExclusive(&lock);
    bool learned = learn_badges();
    bool changed = recall_badges();
    int recalled = 0;
    for (int i = 0; i < H.overlay_count; i++) recalled += H.overlays[i].recalled;
    ReleaseSRWLockExclusive(&lock);
    wchar_t file[PATH_CAP], folder[PATH_CAP];
    if (learned && app_data_path(NULL, folder) && app_data_path(BADGE_FILE, file)) {
        CreateDirectoryW(folder, NULL);
        file_write(file, (const char *)H.badges, (int)badge_memory_bytes(H.badges->count));
    }
    trace("tray host: badges learned=%d recalled=%d", (int)learned, recalled);
    if (changed) PostMessageW(H.listener, H.message, 0, 0);
}

static void load_badges(void)
{
    wchar_t file[PATH_CAP];
    int size = 0;
    char *data = app_data_path(BADGE_FILE, file) ? file_read(file, &size) : NULL;
    if (data && badge_memory_valid((const BadgeMemory *)data, (size_t)size) &&
        (H.badges = calloc(1, sizeof *H.badges))) memcpy(H.badges, data, (size_t)size);
    free(data);
}

static void apply_overlay(HWND window, HICON icon)
{
    TrayBitmap art = {0};
    bool drawn = icon && bitmap_from_icon(icon, &art);
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    AcquireSRWLockExclusive(&lock);
    for (int i = H.overlay_count - 1; i >= 0; i--) {
        const HostOverlay *overlay = &H.overlays[i];
        if (overlay->window == window || (overlay->recalled ? overlay->pid == pid : !IsWindow(overlay->window)))
            H.overlays[i] = H.overlays[--H.overlay_count];
    }
    if (pid && H.overlay_count < HOST_OVERLAYS)
        H.overlays[H.overlay_count++] = (HostOverlay){window, pid, false, art};
    ReleaseSRWLockExclusive(&lock);
    settle_badges_soon(true);
    trace("tray host: overlay window=%p shown=%d", (void *)window, (int)drawn);
    PostMessageW(H.listener, H.message, 0, 0);
}

static LRESULT forward(HWND target, UINT msg, WPARAM wp, LPARAM lp)
{
    if (!target) return 0;
    if (!InSendMessage()) {
        PostMessageW(target, msg, wp, lp);
        return 0;
    }
    DWORD_PTR result = 0;
    SendMessageTimeoutW(target, msg, wp, lp, SMTO_ABORTIFHUNG, 4000, &result);
    return (LRESULT)result;
}

static BOOL CALLBACK announce(HWND window, LPARAM unused)
{
    (void)unused;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid == GetCurrentProcessId()) return TRUE;
    SendNotifyMessageW(window, H.taskbar_created, 0, 0);
    if (IsWindowVisible(window)) SendNotifyMessageW(window, H.button_created, 0, 0);
    return TRUE;
}

static void note_removed(HWND owner, UINT uid)
{
    int i = 0;
    while (i < H.missing_count && (H.missing[i].owner != owner || H.missing[i].uid != uid)) i++;
    if (i < H.missing_count || i == HOST_ICONS) return;
    H.missing[H.missing_count++] = (MissingIcon){owner, uid, HOST_RECOVER_TRIES};
}

static void recover_missing(void)
{
    for (int i = H.missing_count - 1; i >= 0; i--) {
        MissingIcon *missing = &H.missing[i];
        NOTIFYICONIDENTIFIER id = {.cbSize = sizeof id, .hWnd = missing->owner, .uID = missing->uid};
        RECT rect;
        AcquireSRWLockShared(&lock);
        bool known = find_icon(missing->owner, missing->uid, NULL) >= 0;
        ReleaseSRWLockShared(&lock);
        if (known || !missing->tries || Shell_NotifyIconGetRect(&id, &rect) != S_OK) {
            H.missing[i] = H.missing[--H.missing_count];
            continue;
        }
        missing->tries--;
        trace("tray host: recover owner=%p uid=%u", (void *)missing->owner, missing->uid);
        SendNotifyMessageW(missing->owner, H.taskbar_created, 0, 0);
    }
}

static void host_raise(void)
{
    if (FindWindowW(L"Shell_TrayWnd", NULL) == H.host) return;
    SetWindowPos(H.host, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
}

static void host_sync(void)
{
    HWND real = win_taskbar();
    if (!real) return;
    RECT area, zone = {0};
    if (!GetWindowRect(real, &area)) return;
    bool replaced = real != H.real;
    if (replaced || !EqualRect(&area, &H.area)) {
        H.real = real;
        H.area = area;
        SetWindowPos(H.host, NULL, area.left, area.top, area.right - area.left, area.bottom - area.top,
                     SWP_NOACTIVATE | SWP_NOZORDER);
        HWND notify = FindWindowExW(real, NULL, L"TrayNotifyWnd", NULL);
        if (notify && GetWindowRect(notify, &zone))
            SetWindowPos(H.zone, NULL, zone.left - area.left, zone.top - area.top, zone.right - zone.left,
                         zone.bottom - zone.top, SWP_NOACTIVATE | SWP_NOZORDER);
    }
    host_raise();
    recover_missing();
    if (replaced) EnumWindows(announce, 0);
}

static LRESULT adopt_existing(HWND target, WPARAM wp, const COPYDATASTRUCT *data)
{
    BYTE bytes[2048];
    if (data->cbData > sizeof bytes) return 0;
    memcpy(bytes, data->lpData, data->cbData);
    DWORD modify = NIM_MODIFY;
    memcpy(bytes + offsetof(WireTray, message), &modify, sizeof modify);
    COPYDATASTRUCT copy = {data->dwData, data->cbData, bytes};
    return forward(target, WM_COPYDATA, wp, (LPARAM)&copy);
}

static LRESULT CALLBACK host_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg >= 0xC000) return 0;
    HWND target = h == H.tasks ? (HWND)GetPropW(H.real, TASKBAND_PROP) : H.real;
    if (msg == WM_TIMER && wp == HOST_SYNC_TIMER && h == H.host) {
        host_sync();
        return 0;
    }
    if (msg == WM_TIMER && wp == HOST_BADGE_TIMER && h == H.host) {
        settle_badges();
        return 0;
    }
    if (msg == WM_COPYDATA) {
        const COPYDATASTRUCT *data = (const COPYDATASTRUCT *)lp;
        HostChange change = HOST_SAME;
        bool adding = false;
        HWND removed = NULL;
        UINT removed_uid = 0;
        if (data && data->dwData == 1 && data->lpData && data->cbData >= offsetof(WireTray, icon.dwState)) {
            WireTray tray = {0};
            memcpy(&tray, data->lpData, data->cbData < sizeof tray ? data->cbData : sizeof tray);
            change = apply_icon(tray.message, &tray.icon);
            adding = tray.message == NIM_ADD;
            if (tray.message == NIM_DELETE) {
                removed = (HWND)wire_handle(tray.icon.hWnd);
                removed_uid = tray.icon.uID;
            }
        }
        LRESULT result = forward(target, msg, wp, lp);
        if (adding && !result) result = adopt_existing(target, wp, data);
        host_raise();
        if (removed && result) note_removed(removed, removed_uid);
        if (change == HOST_LIST) trace("tray host: icons=%d accepted=%d", H.count, (int)result);
        if (change != HOST_SAME) tray_mirror_changed(change == HOST_LIST);
        return result;
    }
    if (msg == WM_COMMAND || msg == WM_ACTIVATEAPP) return forward(target, msg, wp, lp);
    if (msg >= WM_USER) {
        if (h == H.tasks && msg == TASKBAR_SET_OVERLAY) apply_overlay((HWND)wp, (HICON)lp);
        return forward(target, msg, wp, lp);
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static DWORD WINAPI host_run(void *unused)
{
    (void)unused;
    WNDCLASSW wc = {.style = CS_DBLCLKS, .lpfnWndProc = host_proc, .hInstance = GetModuleHandleW(NULL)};
    const wchar_t *const classes[] = {L"Shell_TrayWnd", L"TrayNotifyWnd", L"DockTaskList"};
    for (int i = 0; i < (int)ARRAYSIZE(classes); i++) {
        wc.lpszClassName = classes[i];
        RegisterClassW(&wc);
    }
    H.host = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, classes[0], L"",
                             WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS, 0, 0, 0, 0,
                             NULL, NULL, wc.hInstance, NULL);
    if (H.host) {
        SetPropW(H.host, SHELL_HOST_PROP, (HANDLE)1);
        H.zone = CreateWindowExW(0, classes[1], NULL, WS_CHILD | WS_CLIPCHILDREN | WS_CLIPSIBLINGS,
                                 0, 0, 0, 0, H.host, NULL, wc.hInstance, NULL);
        H.tasks = CreateWindowExW(WS_EX_TOOLWINDOW, classes[2], L"", WS_POPUP, 0, 0, 0, 0,
                                  NULL, NULL, wc.hInstance, NULL);
        ChangeWindowMessageFilterEx(H.host, WM_COPYDATA, MSGFLT_ALLOW, NULL);
        if (H.tasks) {
            ChangeWindowMessageFilterEx(H.tasks, TASKBAR_SET_OVERLAY, MSGFLT_ALLOW, NULL);
            SetPropW(H.host, TASKBAND_PROP, H.tasks);
        }
        load_badges();
        host_sync();
        SetTimer(H.host, HOST_SYNC_TIMER, 400, NULL);
    }
    SetEvent(H.ready);
    MSG msg;
    while (H.host && GetMessageW(&msg, NULL, 0, 0) > 0) DispatchMessageW(&msg);
    if (H.tasks) DestroyWindow(H.tasks);
    if (H.host) {
        RemovePropW(H.host, TASKBAND_PROP);
        DestroyWindow(H.host);
    }
    H.host = H.zone = H.tasks = H.real = NULL;
    free(H.badges);
    H.badges = NULL;
    return 0;
}

void tray_host_start(HWND listener, UINT message)
{
    if (H.thread) return;
    H.listener = listener;
    H.message = message;
    H.taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    H.button_created = RegisterWindowMessageW(L"TaskbarButtonCreated");
    H.ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!H.ready) return;
    H.thread = CreateThread(NULL, 0, host_run, NULL, 0, &H.thread_id);
    if (H.thread) WaitForSingleObject(H.ready, 2000);
    CloseHandle(H.ready);
}

void tray_host_stop(void)
{
    if (!H.thread) return;
    PostThreadMessageW(H.thread_id, WM_QUIT, 0, 0);
    WaitForSingleObject(H.thread, 2000);
    CloseHandle(H.thread);
    H.thread = NULL;
}

void tray_host_paint(TrayMirrorEntry *entry)
{
    if (!entry->source) return;
    AcquireSRWLockShared(&lock);
    for (int i = 0; i < H.count; i++) {
        const HostIcon *icon = &H.icons[i];
        if (icon->serial != entry->source || icon->art.size < 2) continue;
        memset(entry->px, 0, sizeof entry->px);
        memcpy(entry->px, icon->art.px, (size_t)icon->art.size * (size_t)icon->art.size * sizeof *entry->px);
        entry->size = icon->art.size;
        entry->lightness = icon->lightness;
        entry->has_pixels = true;
        entry->cached = false;
        break;
    }
    ReleaseSRWLockShared(&lock);
}

static void claim_by_tip(TrayMirrorEntry *entry, IconIdentity *icons, int count, bool exact)
{
    int match = -1;
    for (int i = 0; i < count; i++) {
        if (icons[i].used || icons[i].hidden || !icons[i].tip[0]) continue;
        if (exact ? wcsncmp(entry->name, icons[i].tip, ARRAYSIZE(icons[i].tip) - 1)
                  : !tray_tip_prefix(entry->name, icons[i].tip)) continue;
        if (match >= 0) return;
        match = i;
    }
    if (match < 0) return;
    entry->source = icons[match].serial;
    icons[match].used = true;
}

static void describe_hidden(TrayMirrorEntry *entry, const IconIdentity *icon)
{
    memset(entry, 0, sizeof *entry);
    entry->id = UINT64_C(0x8000000000000000) | icon->serial;
    entry->source = icon->serial;
    entry->hidden = true;
    wcsncpy(entry->name, icon->tip, ARRAYSIZE(entry->name) - 1);
    for (wchar_t *c = entry->name; *c; c++)
        if (*c == L'\r' || *c == L'\n' || *c == L'\t') *c = L' ';
    wchar_t path[PATH_CAP] = {0};
    window_process_path(icon->owner, path, PATH_CAP);
    const wchar_t *slash = wcsrchr(path, L'\\');
    const wchar_t *base = slash ? slash + 1 : L"Windows tray app";
    swprintf(entry->key, ARRAYSIZE(entry->key), L"app:%.40ls:%u", base, icon->uid);
    if (!entry->name[0]) wcsncpy(entry->name, base, ARRAYSIZE(entry->name) - 1);
}

static int by_name(const void *left, const void *right)
{
    const TrayMirrorEntry *a = left, *b = right;
    int order = CompareStringOrdinal(a->name, -1, b->name, -1, TRUE) - CSTR_EQUAL;
    return order ? order : a->source < b->source ? -1 : a->source > b->source;
}

int tray_host_match(TrayMirrorEntry *entries, int count, int cap)
{
    IconIdentity icons[HOST_ICONS];
    AcquireSRWLockExclusive(&lock);
    drop_dead_icons();
    int total = H.count;
    for (int i = 0; i < total; i++) {
        const HostIcon *icon = &H.icons[i];
        icons[i] = (IconIdentity){icon->serial, icon->owner, icon->uid, icon->guid, icon->hidden,
                                  false, icon->art.size >= 2 && icon->callback, {0}};
        wcsncpy(icons[i].tip, icon->tip, ARRAYSIZE(icons[i].tip) - 1);
    }
    ReleaseSRWLockExclusive(&lock);
    for (int i = 0; i < count; i++) entries[i].source = 0;
    for (int i = 0; i < total; i++) {
        if (icons[i].hidden) continue;
        NOTIFYICONIDENTIFIER id = {.cbSize = sizeof id, .hWnd = icons[i].owner,
                                   .uID = icons[i].uid, .guidItem = icons[i].guid};
        RECT rect;
        if (Shell_NotifyIconGetRect(&id, &rect) != S_OK) continue;
        for (int j = 0; j < count; j++) {
            RECT b = entries[j].bounds;
            if (entries[j].source ||
                !tray_axis_matches(rect.left, rect.right, b.left, b.right) ||
                !tray_axis_matches(rect.top, rect.bottom, b.top, b.bottom)) continue;
            entries[j].source = icons[i].serial;
            icons[i].used = true;
            break;
        }
    }
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < count; i++)
            if (!entries[i].source) claim_by_tip(&entries[i], icons, total, pass == 0);
    int shown = count;
    for (int i = 0; i < total && count < cap; i++)
        if (!icons[i].used && !icons[i].hidden && icons[i].drawn) describe_hidden(&entries[count++], &icons[i]);
    qsort(entries + shown, (size_t)(count - shown), sizeof *entries, by_name);
    for (int i = 0; i < count; i++) tray_host_paint(&entries[i]);
    return count;
}

static bool host_icon(uint32_t source, HostIcon *out)
{
    bool found = false;
    AcquireSRWLockShared(&lock);
    for (int i = 0; i < H.count && !found; i++) {
        if (H.icons[i].serial != source) continue;
        out->owner = H.icons[i].owner;
        out->uid = H.icons[i].uid;
        out->guid = H.icons[i].guid;
        out->callback = H.icons[i].callback;
        out->version = H.icons[i].version;
        found = true;
    }
    ReleaseSRWLockShared(&lock);
    return found && IsWindow(out->owner);
}

bool tray_host_identity(uint32_t source, HWND *owner, UINT *uid, GUID *guid)
{
    HostIcon icon;
    if (!source || !host_icon(source, &icon)) return false;
    *owner = icon.owner;
    *uid = icon.uid;
    *guid = icon.guid;
    return true;
}

bool tray_host_activate(uint32_t source, bool context, POINT anchor)
{
    static uint32_t last_source;
    static ULONGLONG last_click;
    HostIcon icon;
    if (!source || !host_icon(source, &icon) || !icon.callback) {
        trace("tray host: no direct route source=%u", source);
        return false;
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(icon.owner, &pid);
    AllowSetForegroundWindow(pid);
    ULONGLONG now = GetTickCount64();
    bool twice = !context && source == last_source && now - last_click <= GetDoubleClickTime();
    last_source = context || twice ? 0 : source;
    last_click = now;
    UINT steps[3] = {context ? WM_RBUTTONDOWN : twice ? WM_LBUTTONDBLCLK : WM_LBUTTONDOWN,
                     context ? WM_RBUTTONUP : WM_LBUTTONUP,
                     context ? WM_CONTEXTMENU : NIN_SELECT};
    int count = icon.version >= NOTIFYICON_VERSION ? 3 : 2;
    bool sent = true;
    for (int i = 0; i < count && sent; i++) {
        bool modern = icon.version >= NOTIFYICON_VERSION_4;
        WPARAM wp = modern ? MAKEWPARAM(anchor.x, anchor.y) : icon.uid;
        LPARAM lp = modern ? MAKELPARAM(steps[i], icon.uid) : (LPARAM)steps[i];
        sent = PostMessageW(icon.owner, icon.callback, wp, lp) != 0;
    }
    trace("tray host: activate context=%d version=%u sent=%d at %ld,%ld",
          (int)context, icon.version, (int)sent, anchor.x, anchor.y);
    return sent;
}

int tray_host_overlay(HWND window, uint32_t px[TRAY_PX * TRAY_PX])
{
    int size = 0;
    DWORD pid = 0;
    AcquireSRWLockShared(&lock);
    if (H.overlay_count) GetWindowThreadProcessId(window, &pid);
    for (int i = 0; i < H.overlay_count; i++) {
        const HostOverlay *overlay = &H.overlays[i];
        if (overlay->recalled ? overlay->pid != pid : overlay->window != window) continue;
        size = overlay->art.size;
        memcpy(px, overlay->art.px, tray_bitmap_bytes(&overlay->art));
        break;
    }
    ReleaseSRWLockShared(&lock);
    return size;
}
