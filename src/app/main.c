#include "ui/notice.h"
#include "system/ai_usage.h"
#include "ui/ui.h"
#include "render/font.h"
#include "render/glass.h"
#include "app.h"
#include "frame_probe_model.h"
#include "core/platform.h"
#include "dock/dock.h"
#include "dock/hide_policy.h"
#include "menubar/menubar.h"
#include "settings/settings.h"
#include "system/system.h"
#include "system/tray_host.h"
#include "ui/popup.h"
#include "ui/volume_hud.h"
#include "ui/switcher.h"
#include "ui/clipboard_hist.h"
#include "menubar/layouts.h"
#include "menubar/window_layout.h"
#include "keys.h"
#include "dock/preview.h"
#include "edges.h"
#include "search/index.h"
#include "search/spotlight.h"
#include "search/quicklook.h"
#include "launchpad/launchpad.h"
#include "shell/icon_worker.h"
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <mmsystem.h>
#include <wchar.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

App app;

enum { T_SAVE = 1, T_RELOAD, T_BACKGROUND, T_GLASS, T_FULLSCREEN, T_LAUNCHER_IDLE };
#define HOTKEY_AUTOHIDE 1
#define HOTKEY_SEARCH   2
#define HOTKEY_TILE_LEFT    10
#define HOTKEY_TILE_RIGHT   11
#define HOTKEY_TILE_FILL    12
#define HOTKEY_TILE_RESTORE 13
#define HOTKEY_TILE_CENTER  14
#define HOTKEY_TILE_TL      15
#define HOTKEY_TILE_TR      16
#define HOTKEY_TILE_BL      17
#define HOTKEY_TILE_BR      18
#define WM_OPEN_SEARCH  (WM_APP + 52)
#define WM_KEY_ACTION   (WM_APP + 53)

static struct {
    HWND          wnd;
    bool          wake;
    UINT          msg_open_settings, msg_taskbar_created, msg_frame_probe;
    bool          taskbar_owns_autohide, taskbar_override;
    HANDLE        taskbar_guard, taskbar_stop;
    bool          background_pending, overlap_pending;
    UINT          glass_timer_ms;
    FILETIME      cfg_time;
    wchar_t       cfg_dir[PATH_CAP];
    HANDLE        dir_change;
    HWINEVENTHOOK hook_fg, hook_loc;
    LARGE_INTEGER freq, last;
    bool          quitting;
} m;

static FrameProbeSample *frame_probe;
static HWND frame_probe_window;
static char frame_probe_name[48];

void app_frame_submission(HWND window, bool submitted)
{
    if (frame_probe && frame_probe_window == window)
        frame_probe_sample(frame_probe, trace_time_us(), submitted);
}

static void frame_probe_finish(void)
{
    if (!frame_probe) return;
    FrameProbeSample *sample = frame_probe;
    frame_probe = NULL;
    frame_probe_window = NULL;
    uint64_t end = trace_time_us();
    double seconds = end > sample->started ? (end - sample->started) / 1000000.0 : 0;
    qsort(sample->slots, sample->gaps, sizeof *sample->slots, frame_probe_compare);
    DWM_TIMING_INFO info = {.cbSize = sizeof info};
    double hz = SUCCEEDED(DwmGetCompositionTimingInfo(NULL, &info)) && info.rateRefresh.uiDenominator
        ? (double)info.rateRefresh.uiNumerator / info.rateRefresh.uiDenominator : 0;
    trace("frame probe: %s refresh=%.2fHz submissions=%u failures=%u seconds=%.3f fps=%.2f p50=%.3fms p95=%.3fms max=%.3fms gaps=%u",
          frame_probe_name, hz, sample->frames, sample->failures, seconds,
          seconds > 0 ? sample->frames / seconds : 0,
          frame_probe_percentile(sample, 50) / 1000.0, frame_probe_percentile(sample, 95) / 1000.0,
          frame_probe_percentile(sample, 100) / 1000.0, sample->gaps);
    free(sample);
}

static void frame_probe_begin(HWND window)
{
    DWORD pid = 0;
    if (!trace_time_us() || !GetWindowThreadProcessId(window, &pid) || pid != GetCurrentProcessId()) return;
    frame_probe_finish();
    frame_probe = calloc(1, sizeof *frame_probe);
    if (!frame_probe) return;
    if (!GetClassNameA(window, frame_probe_name, ARRAYSIZE(frame_probe_name)))
        frame_probe_name[0] = 0;
    frame_probe_window = window;
    frame_probe->started = trace_time_us();
    trace("frame probe: started %s", frame_probe_name);
}

void app_wake(void) { m.wake = true; }

void app_schedule_idle_release(void)
{
    if (m.wnd && !m.quitting) SetTimer(m.wnd, T_LAUNCHER_IDLE, 8000, NULL);
}

static void release_idle_memory(void)
{
    ui_trim_idle();
    HeapCompact(GetProcessHeap(), 0);
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

#define WM_SYSTEM_CHANGED (WM_APP + 50)
#define WM_USAGE_CHANGED  (WM_APP + 51)

void system_changed(void)
{
    if (m.wnd) PostMessageW(m.wnd, WM_SYSTEM_CHANGED, 0, 0);
}

void usage_changed(void)
{
    if (m.wnd) PostMessageW(m.wnd, WM_USAGE_CHANGED, 0, 0);
}

bool app_owns(HWND h)
{
    if (!h) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    return pid == GetCurrentProcessId();
}

int app_windows(HWND *out, int cap)
{
    int n = 0;
    HWND all[] = { dock_hwnd(), menubar_hwnd() };
    for (int i = 0; i < (int)ARRAYSIZE(all) && n < cap; i++)
        if (all[i]) out[n++] = all[i];
    n += notice_windows(out+n, cap-n);
    for (HWND h = FindWindowExW(NULL, NULL, L"DockPopup", NULL); h && n < cap;
         h = FindWindowExW(NULL, h, L"DockPopup", NULL))
        if (app_owns(h)) out[n++] = h;
    HWND pv = preview_hwnd();
    if (pv && n < cap) out[n++] = pv;
    return n;
}


static void resolve_theme(void)
{
    app.dark = appearance_dark(app.cfg.theme, app.cfg.theme == THEME_AUTO && system_is_dark());
    app.transparency = system_allows_transparency();
}

int app_surface_style(int style)
{
    return appearance_surface_style(style, app.transparency);
}


static void choose_config_path(void)
{
    if (!app_data_path(NULL, m.cfg_dir) || !app_data_path(L"dock.ini", app.cfg_path)) return;
    CreateDirectoryW(m.cfg_dir, NULL);
    if (GetFileAttributesW(app.cfg_path) != INVALID_FILE_ATTRIBUTES) return;
    wchar_t beside[PATH_CAP];
    DWORD n = GetModuleFileNameW(NULL, beside, PATH_CAP);
    wchar_t *name = n && n < PATH_CAP ? wcsrchr(beside, L'\\') : NULL;
    if (name && name + ARRAYSIZE(L"\\dock.ini") <= beside + PATH_CAP) {
        wcscpy(name, L"\\dock.ini");
        if (CopyFileW(beside, app.cfg_path, TRUE)) {
            trace("dock.ini: adopted the copy beside the program");
            return;
        }
    }
    config_write_default(app.cfg_path);
}

static void apply_font_options(const Config *next)
{
    bool updated = font_configure(next->font_quality, next->font_bold, next->font_scale);
    if (updated || _wcsicmp(next->font, app.cfg.font)) ui_fonts_changed();
}

static bool load_config(void)
{
    Config c;
    int n = 0;
    if (!config_load(app.cfg_path, &c, app.apps, &n, APP_MAX_ITEMS)) return false;
    apply_font_options(&c);
    app.cfg = c;
    app.napps = n;
    if (c.legacy_file) {
        app.cfg.legacy_file = false;
        config_save(app.cfg_path, &app.cfg);
        trace("dock.ini: upgraded old key names");
    }
    file_time(app.cfg_path, &m.cfg_time);
    return true;
}

static void restart_glass_timer(void)
{
    bool glass = app.cfg.style == STYLE_GLASS || app.cfg.style == STYLE_FROSTED ||
                 (app.cfg.mb_enabled && (app.cfg.mb_style == STYLE_GLASS || app.cfg.mb_style == STYLE_FROSTED));
    if (app.transparency && glass && app.cfg.glass_refresh >= 50.f && !app.fullscreen) {
        m.glass_timer_ms = (UINT)app.cfg.glass_refresh;
        SetTimer(m.wnd, T_GLASS, m.glass_timer_ms, NULL);
    } else
        KillTimer(m.wnd, T_GLASS);
}

static void usage_apply(void)
{
    bool bar = app.cfg.mb_enabled && app.cfg.st_menubar && !app.fullscreen;
    int mode = app.cfg.st_display[2];
    bool vram = app.cfg.st_gpu && (mode == 2 || mode == 3);
    bool has_nv = stats_has_nv();
    stats_want(bar, app.cfg.st_gpu || (has_nv && bar && app.cfg.st_gpu_temp), app.cfg.st_net,
               has_nv && bar && (app.cfg.st_gpu_temp || vram),
               (int)app.cfg.st_interval);
}

static void search_apply(void)
{
    bool volume = app.cfg.mb_enabled && app.cfg.mb_volume;
    keys_apply(m.wnd, WM_KEY_ACTION, KEYS_LAYOUT |
               (app.cfg.sr_windows_key ? KEYS_LAUNCHER : 0u) | (volume ? KEYS_VOLUME : 0u) |
               (app.cfg.alt_tab ? KEYS_SWITCHER : 0u) | (app.cfg.osd_indicators ? KEYS_INDICATORS : 0u) |
               (app.cfg.sr_quicklook ? KEYS_QUICKLOOK : 0u));
    static int registered = 3;
    int want = app.cfg.sr_hotkey;
    if (want != registered) {
        if (registered >= 0 && registered < 3) UnregisterHotKey(m.wnd, HOTKEY_SEARCH);
        registered = 3;
        static const UINT mods[3] = { MOD_ALT, MOD_CONTROL, MOD_CONTROL | MOD_ALT };
        if (want >= 0 && want < 3) {
            if (RegisterHotKey(m.wnd, HOTKEY_SEARCH, mods[want] | MOD_NOREPEAT, VK_SPACE)) registered = want;
            else {
                registered = -1;
                trace("search: the hotkey is taken by another app (%lu)", GetLastError());
            }
        }
    }
    index_apply();
}

static void check_fullscreen(void);

static void taskbar_autohide(bool enabled)
{
    if (!enabled && !m.taskbar_owns_autohide) return;
    HWND tray = win_taskbar();
    if (!tray) return;

    APPBARDATA data = {0};
    data.cbSize = sizeof data;
    data.hWnd = tray;
    UINT state = (UINT)SHAppBarMessage(ABM_GETSTATE, &data);
    TaskbarAction action = taskbar_autohide_action(enabled, m.taskbar_owns_autohide,
                                                  (state & ABS_AUTOHIDE) != 0);
    if (action != TASKBAR_LEAVE) {
        data.lParam = (LPARAM)(state & ABS_ALWAYSONTOP);
        if (action == TASKBAR_ENABLE) data.lParam |= ABS_AUTOHIDE;
        SHAppBarMessage(ABM_SETSTATE, &data);
        state = (UINT)SHAppBarMessage(ABM_GETSTATE, &data);
        m.taskbar_owns_autohide = (state & ABS_AUTOHIDE) != 0;
        trace("taskbar autohide: %s active=%d",
              action == TASKBAR_ENABLE ? "enable" : "restore", (int)m.taskbar_owns_autohide);
    } else if (!enabled) {
        m.taskbar_owns_autohide = false;
    }
}


static struct {
    HWND wnd, owned;
    HANDLE lease;
    DWORD owned_pid, explorer_pid;
    HWINEVENTHOOK show_hook;
    UINT taskbar_created;
    wchar_t monitor[CCHDEVICENAME];
} guard;

static bool taskbar_window(HWND h)
{
    wchar_t cls[32];
    if (!h || GetPropW(h, SHELL_HOST_PROP) || !GetClassNameW(h, cls, ARRAYSIZE(cls))) return false;
    return !wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd");
}

static void guard_restore(void)
{
    DWORD pid = 0;
    if (guard.owned && taskbar_window(guard.owned)) GetWindowThreadProcessId(guard.owned, &pid);
    if (pid && pid == guard.owned_pid &&
        taskbar_window_action(false, IsWindowVisible(guard.owned) != 0, true) == TASKBAR_WINDOW_SHOW)
        ShowWindowAsync(guard.owned, SW_SHOWNOACTIVATE);
    guard.owned = NULL;
    guard.owned_pid = 0;
}

static BOOL CALLBACK guard_find(HWND h, LPARAM lp)
{
    HWND *out = (HWND *)lp;
    if (!taskbar_window(h)) return TRUE;
    HMONITOR monitor = MonitorFromWindow(h, MONITOR_DEFAULTTONULL);
    if (!monitor) return TRUE;
    MONITORINFOEXW info = {0};
    info.cbSize = sizeof info;
    if (!GetMonitorInfoW(monitor, (MONITORINFO *)&info)) return TRUE;
    bool primary = (info.dwFlags & MONITORINFOF_PRIMARY) != 0;
    if ((*guard.monitor && _wcsicmp(guard.monitor, L"primary")) ?
            _wcsicmp(guard.monitor, info.szDevice) != 0 : !primary) return TRUE;
    *out = h;
    return FALSE;
}

static void CALLBACK guard_on_show(HWINEVENTHOOK hook, DWORD event, HWND h, LONG object,
                                  LONG child, DWORD thread, DWORD time)
{
    (void)event; (void)thread; (void)time;
    if (hook == guard.show_hook && object == OBJID_WINDOW && child == CHILDID_SELF && taskbar_window(h))
        SetTimer(guard.wnd, 1, 80, NULL);
}

static void guard_refresh(void)
{
    if (guard.lease && WaitForSingleObject(guard.lease, 0) == WAIT_OBJECT_0) {
        SetTimer(guard.wnd, 1, 120, NULL);
        return;
    }
    HWND shell = win_taskbar();
    DWORD pid = 0;
    if (shell) GetWindowThreadProcessId(shell, &pid);
    if (pid != guard.explorer_pid || (pid && !guard.show_hook)) {
        if (guard.show_hook) UnhookWinEvent(guard.show_hook);
        guard.explorer_pid = pid;
        guard.show_hook = pid ? SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, NULL, guard_on_show,
                                               pid, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS) : NULL;
    }
    HWND target = NULL;
    if (pid && guard.show_hook) EnumWindows(guard_find, (LPARAM)&target);
    DWORD target_pid = 0;
    if (target) GetWindowThreadProcessId(target, &target_pid);
    if (target_pid != pid) target = NULL;
    if (guard.owned != target) guard_restore();
    if (!target) {
        taskbar_autohide(false);
        return;
    }
    taskbar_autohide(GetSystemMetrics(SM_CMONITORS) == 1);
    if (!guard.owned && !IsWindowVisible(target)) return;
    if (taskbar_window_action(true, IsWindowVisible(target) != 0, guard.owned == target) == TASKBAR_WINDOW_HIDE &&
        ShowWindowAsync(target, SW_HIDE)) {
        guard.owned = target;
        guard.owned_pid = pid;
    }
}

static LRESULT CALLBACK guard_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if ((guard.taskbar_created && msg == guard.taskbar_created) || msg == WM_DISPLAYCHANGE) {
        SetTimer(h, 1, 80, NULL);
        return 0;
    }
    if (msg == WM_TIMER && wp == 1) {
        KillTimer(h, 1);
        guard_refresh();
        return 0;
    }
    if (msg == WM_CLOSE) { PostQuitMessage(0); return 0; }
    return DefWindowProcW(h, msg, wp, lp);
}

static int taskbar_guard_run(HINSTANCE inst, const wchar_t *cmd)
{
    unsigned long long parent = 0, stop = 0;
    if (swscanf(cmd, L"%llu %llu %31ls", &parent, &stop, guard.monitor) != 3) return 1;
    HANDLE wait[2] = {(HANDLE)(uintptr_t)parent, (HANDLE)(uintptr_t)stop};
    if (!GetProcessId(wait[0]) || WaitForMultipleObjects(ARRAYSIZE(wait), wait, FALSE, 0) != WAIT_TIMEOUT) return 1;
    enable_per_monitor_dpi();
    guard.taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    WNDCLASSW wc = {0};
    wc.hInstance = inst;
    wc.lpfnWndProc = guard_proc;
    wc.lpszClassName = L"DockTaskbarGuard";
    if (!RegisterClassW(&wc)) return 1;
    guard.lease = CreateEventW(NULL, TRUE, FALSE, TASKBAR_LEASE_EVENT);
    guard.wnd = CreateWindowExW(0, wc.lpszClassName, L"", WS_OVERLAPPED, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!guard.wnd) return 1;
    guard_refresh();
    for (;;) {
        DWORD result = MsgWaitForMultipleObjectsEx(ARRAYSIZE(wait), wait, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
        if (result != WAIT_OBJECT_0 + ARRAYSIZE(wait)) break;
        MSG msg;
        bool done = false;
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT || WaitForMultipleObjects(ARRAYSIZE(wait), wait, FALSE, 0) != WAIT_TIMEOUT) {
                done = true;
                break;
            }
            DispatchMessageW(&msg);
        }
        if (done) break;
    }
    if (guard.show_hook) UnhookWinEvent(guard.show_hook);
    if (guard.lease) CloseHandle(guard.lease);
    taskbar_autohide(false);
    guard_restore();
    DestroyWindow(guard.wnd);
    CloseHandle(wait[0]);
    CloseHandle(wait[1]);
    return 0;
}

static bool taskbar_guard_stop(void)
{
    if (!m.taskbar_guard) return true;
    SetEvent(m.taskbar_stop);
    if (WaitForSingleObject(m.taskbar_guard, 1200) != WAIT_OBJECT_0) return false;
    CloseHandle(m.taskbar_guard);
    CloseHandle(m.taskbar_stop);
    m.taskbar_guard = m.taskbar_stop = NULL;
    return true;
}

static bool taskbar_guard_start(void)
{
    wchar_t exe[PATH_CAP], cmd[PATH_CAP + 112];
    DWORD n = GetModuleFileNameW(NULL, exe, ARRAYSIZE(exe));
    if (!n || n >= ARRAYSIZE(exe)) return false;
    const wchar_t *monitor = _wcsnicmp(app.cfg.monitor, L"\\\\.\\DISPLAY", 11) == 0 &&
                             !wcschr(app.cfg.monitor, L'"') && !wcschr(app.cfg.monitor, L' ') ?
                             app.cfg.monitor : L"primary";
    SECURITY_ATTRIBUTES security = {sizeof security, NULL, TRUE};
    HANDLE inherit[2] = {NULL, CreateEventW(&security, TRUE, FALSE, NULL)};
    STARTUPINFOEXW startup = {0};
    startup.StartupInfo.cb = sizeof startup;
    PROCESS_INFORMATION process = {0};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &size);
    if (size) startup.lpAttributeList = HeapAlloc(GetProcessHeap(), 0, size);
    bool initialized = startup.lpAttributeList && InitializeProcThreadAttributeList(startup.lpAttributeList, 1, 0, &size);
    bool ok = inherit[1] && initialized &&
        DuplicateHandle(GetCurrentProcess(), GetCurrentProcess(), GetCurrentProcess(), &inherit[0],
                        SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, TRUE, 0) &&
        UpdateProcThreadAttribute(startup.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                  inherit, sizeof inherit, NULL, NULL) &&
        swprintf(cmd, ARRAYSIZE(cmd), L"\"%ls\" --taskbar-guard %llu %llu %ls", exe,
                 (unsigned long long)(uintptr_t)inherit[0], (unsigned long long)(uintptr_t)inherit[1], monitor) > 0 &&
        CreateProcessW(exe, cmd, NULL, NULL, TRUE, EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW,
                       NULL, NULL, &startup.StartupInfo, &process);
    if (initialized) DeleteProcThreadAttributeList(startup.lpAttributeList);
    if (startup.lpAttributeList) HeapFree(GetProcessHeap(), 0, startup.lpAttributeList);
    if (inherit[0]) CloseHandle(inherit[0]);
    if (!ok) {
        if (inherit[1]) CloseHandle(inherit[1]);
        return false;
    }
    CloseHandle(process.hThread);
    m.taskbar_guard = process.hProcess;
    m.taskbar_stop = inherit[1];
    return true;
}

static bool taskbar_hidden(void)
{
    return app.cfg.windows_taskbar_hide != m.taskbar_override;
}

static void taskbar_apply(void)
{
    if (taskbar_hidden()) {
        if (m.taskbar_guard) return;
        taskbar_autohide(false);
        if (taskbar_guard_start()) return;
        trace("taskbar guard: start failed");
    }
    if (taskbar_guard_stop())
        taskbar_autohide(app.cfg.windows_taskbar_autohide && !m.taskbar_override);
}

const wchar_t *app_taskbar_action(void)
{
    return taskbar_hidden() ? L"Show Windows taskbar" : L"Hide Windows taskbar";
}

void app_toggle_taskbar(void)
{
    m.taskbar_override = !m.taskbar_override;
    taskbar_apply();
}

void app_reload(void)
{
    bool hide = app.cfg.windows_taskbar_hide;
    wchar_t monitor[CCHDEVICENAME];
    wcscpy(monitor, app.cfg.monitor);
    if (!load_config()) return;
    if (hide != app.cfg.windows_taskbar_hide) m.taskbar_override = false;
    if (_wcsicmp(monitor, app.cfg.monitor)) taskbar_guard_stop();
    display_select(app.cfg.monitor);
    taskbar_apply();
    resolve_theme();
    dock_apply(true);
    menubar_apply();
    edges_apply();
    usage_apply();
    search_apply();
    notice_apply();
    settings_sync();
    popup_appearance_changed();
    notice_appearance_changed();
    check_fullscreen();
    restart_glass_timer();
    app_wake();
}

void app_set_config(const Config *c)
{
    bool theme = c->theme != app.cfg.theme;
    bool changed_display = _wcsicmp(c->monitor, app.cfg.monitor) != 0;
    if (c->windows_taskbar_hide != app.cfg.windows_taskbar_hide) m.taskbar_override = false;
    bool appearance_change = theme || c->style != app.cfg.style || c->mb_style != app.cfg.mb_style ||
                             c->blur != app.cfg.blur || c->tint != app.cfg.tint ||
                             c->highlight != app.cfg.highlight || c->refraction != app.cfg.refraction ||
                             wcscmp(c->accent_color, app.cfg.accent_color) != 0;
    apply_font_options(c);
    app.cfg = *c;
    if (changed_display) {
        taskbar_guard_stop();
        display_select(app.cfg.monitor);
    }
    taskbar_apply();
    if (theme) resolve_theme();
    if (appearance_change) {
        popup_appearance_changed();
        notice_appearance_changed();
    }
    dock_apply(false);
    menubar_apply();
    edges_apply();
    usage_apply();
    search_apply();
    notice_apply();
    check_fullscreen();
    restart_glass_timer();
    SetTimer(m.wnd, T_SAVE, 400, NULL);
    app_wake();
}

static void save_now(void)
{
    KillTimer(m.wnd, T_SAVE);
    if (config_save(app.cfg_path, &app.cfg)) file_time(app.cfg_path, &m.cfg_time);
}

bool app_set_pin_icon(int entry, const wchar_t *path, const wchar_t *icon)
{
    if (KillTimer(m.wnd, T_SAVE) && !config_save(app.cfg_path, &app.cfg)) {
        SetTimer(m.wnd, T_SAVE, 400, NULL);
        return false;
    }
    if (!config_set_app_icon(app.cfg_path, entry, path, icon)) return false;
    app_reload();
    return true;
}

void app_open_settings(void) { settings_open(); }

void app_edit_ini(void)
{
    save_now();
    open_uri(app.cfg_path);
}

void app_quit(void)
{
    if (m.quitting) return;
    m.quitting = true;
    RemoveClipboardFormatListener(m.wnd);
    clipboard_hist_clear();
    keys_apply(m.wnd, WM_KEY_ACTION, 0);
    taskbar_guard_stop();
    taskbar_autohide(false);
    save_now();
    PostQuitMessage(0);
}


void app_restart(void)
{
    wchar_t exe[PATH_CAP], cmd[PATH_CAP + 48];
    DWORD n = GetModuleFileNameW(NULL, exe, ARRAYSIZE(exe));
    if (!n || n >= ARRAYSIZE(exe) ||
        swprintf(cmd, ARRAYSIZE(cmd), L"\"%ls\" --restart %lu", exe, GetCurrentProcessId()) <= 0) return;
    STARTUPINFOW startup = { .cb = sizeof startup };
    PROCESS_INFORMATION process = {0};
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &process)) return;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    app_quit();
}

static void await_previous_instance(const wchar_t *pid)
{
    HANDLE previous = OpenProcess(SYNCHRONIZE, FALSE, (DWORD)wcstoul(pid, NULL, 10));
    if (!previous) return;
    WaitForSingleObject(previous, 10000);
    CloseHandle(previous);
}

static const wchar_t kPreviousName[] = L"LiteDock";
static const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

static void adopt_previous_folder(REFKNOWNFOLDERID root)
{
    PWSTR base = NULL;
    wchar_t before[MAX_PATH], after[MAX_PATH];
    if (SUCCEEDED(SHGetKnownFolderPath(root, KF_FLAG_DEFAULT, NULL, &base)) && base &&
        swprintf(before, MAX_PATH, L"%ls\\%ls", base, kPreviousName) > 0 &&
        swprintf(after, MAX_PATH, L"%ls\\%ls", base, APP_NAME) > 0 &&
        GetFileAttributesW(before) != INVALID_FILE_ATTRIBUTES && GetFileAttributesW(after) == INVALID_FILE_ATTRIBUTES)
        MoveFileExW(before, after, 0);
    CoTaskMemFree(base);
}

static void adopt_previous_startup(void)
{
    HKEY k;
    wchar_t cmd[MAX_PATH + 4];
    DWORD size = sizeof cmd;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_QUERY_VALUE | KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (RegGetValueW(k, NULL, kPreviousName, RRF_RT_REG_SZ, NULL, cmd, &size) == ERROR_SUCCESS &&
        RegSetValueExW(k, APP_NAME, 0, REG_SZ, (const BYTE *)cmd, size) == ERROR_SUCCESS)
        RegDeleteValueW(k, kPreviousName);
    RegCloseKey(k);
}

static void close_previous_app(void)
{
    HWND old = FindWindowW(L"LiteDockApp", NULL);
    DWORD pid = 0;
    if (!old || !GetWindowThreadProcessId(old, &pid)) return;
    HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, pid);
    PostMessageW(old, WM_CLOSE, 0, 0);
    if (!process) return;
    WaitForSingleObject(process, 8000);
    CloseHandle(process);
}

bool app_startup_enabled(void)
{
    DWORD sz = 0;
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"Dock", RRF_RT_REG_SZ, NULL, NULL, &sz) == ERROR_SUCCESS;
}

void app_set_startup(bool on)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (!on) {
        RegDeleteValueW(k, L"Dock");
    } else {
        wchar_t exe[MAX_PATH], cmd[MAX_PATH + 4];
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        swprintf(cmd, MAX_PATH + 4, L"\"%ls\"", exe);
        RegSetValueExW(k, L"Dock", 0, REG_SZ, (const BYTE *)cmd, (DWORD)((wcslen(cmd) + 1) * sizeof(wchar_t)));
    }
    RegCloseKey(k);
}


static void check_fullscreen(void)
{
    HWND fg = GetForegroundWindow();
    bool fs = app.cfg.hide_on_fullscreen && is_fullscreen_window(fg);
    if (fs != app.fullscreen) {
        app.fullscreen = fs;
        dock_fullscreen_changed();
        menubar_fullscreen_changed();
        restart_glass_timer();
        usage_apply();
        index_pause(fs);
        edges_apply();
        trace("game mode: %s", fs ? "suspended" : "resumed");
        app_wake();
    }
    dock_foreground_changed(fg);
}

void app_displays_changed(void)
{
    preview_hide();
    dock_apply(false);
    menubar_apply();
    edges_apply();
    check_fullscreen();
    settings_sync();
}

static void background_changed_soon(bool moving)
{
    if (moving || !m.background_pending)
        m.background_pending = SetTimer(m.wnd, T_BACKGROUND, 72, NULL) != 0;
}

static void overlap_changed_soon(void)
{
    if (!m.overlap_pending)
        m.overlap_pending = SetTimer(m.wnd, T_FULLSCREEN, 16, NULL) != 0;
}

static void CALLBACK on_win_event(HWINEVENTHOOK hook, DWORD ev, HWND h, LONG obj, LONG child,
                                  DWORD thread, DWORD time);

static void watch_foreground_moves(HWND fg)
{
    if (m.hook_loc) {
        UnhookWinEvent(m.hook_loc);
        m.hook_loc = NULL;
    }
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    if (pid && pid != GetCurrentProcessId())
        m.hook_loc = SetWinEventHook(EVENT_OBJECT_LOCATIONCHANGE, EVENT_OBJECT_LOCATIONCHANGE, NULL,
                                     on_win_event, pid, 0, WINEVENT_OUTOFCONTEXT);
}

static void CALLBACK on_win_event(HWINEVENTHOOK hook, DWORD ev, HWND h, LONG obj, LONG child,
                                  DWORD thread, DWORD time)
{
    (void)hook; (void)thread; (void)time;
    if (ev == EVENT_SYSTEM_FOREGROUND) {
        if (!app_owns(h)) app.last_app = h;
        switcher_note_foreground(h);
        watch_foreground_moves(h);
        check_fullscreen();
        menubar_foreground_changed(h);
        background_changed_soon(false);
    } else if (ev == EVENT_SYSTEM_MINIMIZEEND || ev == EVENT_SYSTEM_MINIMIZESTART) {
        if (ev == EVENT_SYSTEM_MINIMIZESTART && obj == OBJID_WINDOW && child == CHILDID_SELF)
            dock_window_minimized(h);
        overlap_changed_soon();
        dock_windows_changed();
        background_changed_soon(false);
    } else if (ev == EVENT_OBJECT_LOCATIONCHANGE && obj == OBJID_WINDOW && child == CHILDID_SELF &&
               h == GetForegroundWindow()) {
        overlap_changed_soon();
        background_changed_soon(true);
    }
}


static void request_launcher(bool toggle)
{
    if (m.quitting) return;
    if (spotlight_open()) {
        if (toggle) spotlight_toggle();
    } else if (popup_any_open()) {
        popup_cancel_all();
        PostMessageW(m.wnd, WM_OPEN_SEARCH, 0, 0);
    } else spotlight_toggle();
}

static void volume_key(DWORD key)
{
    float level;
    bool mute;
    if (!audio_get(&level, &mute)) return;
    if (key == VK_VOLUME_MUTE) audio_set_mute(!mute);
    else {
        if (mute && key == VK_VOLUME_UP) audio_set_mute(false);
        audio_step_volume(key == VK_VOLUME_UP ? 0.02f : -0.02f);
    }
    if (audio_get(&level, &mute)) volume_hud_show(level, mute);
}

static void indicator_key(DWORD key)
{
    if (key == VK_CAPITAL)
        volume_hud_show_message(GL_CAPSLOCK, GetKeyState(VK_CAPITAL) & 1 ? L"Caps Lock On" : L"Caps Lock Off");
    else volume_hud_show_media(key);
}

static LRESULT CALLBACK app_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == m.msg_frame_probe && msg) {
        if (wp == 1) frame_probe_begin((HWND)lp);
        else if (wp == 0) frame_probe_finish();
        return 0;
    }
    if (msg == m.msg_open_settings && msg) {
        if (wp == 0) settings_open();
        else if (wp == 1 || wp == 2) request_launcher(false);
        return 0;
    }
    if (msg == m.msg_taskbar_created && msg) {
        if (!m.quitting && dock_hwnd()) taskbar_apply();
        return 0;
    }
    switch (msg) {
    case WM_CLOSE:
        app_quit();
        return 0;
    case WM_ENDSESSION:
        if (wp) { taskbar_guard_stop(); taskbar_autohide(false); }
        return 0;
    case WM_DEVICECHANGE:
        notice_device_event(wp, lp);
        return TRUE;
    case WM_USAGE_CHANGED:
        menubar_usage_changed();
        if (stats_held()) popup_invalidate();
        return 0;
    case WM_SYSTEM_CHANGED:
        menubar_system_changed();
        settings_system_changed();
        popup_invalidate();
        return 0;
    case WM_TIMER:
        if (wp != T_GLASS) KillTimer(h, wp);
        if (wp == T_SAVE) save_now();
        else if (wp == T_RELOAD) app_reload();
        else if (wp == T_LAUNCHER_IDLE) {
            if (popup_any_open() || !launchpad_trim_idle_icons() || !index_release_idle()) app_schedule_idle_release();
            else release_idle_memory();
        }
        else if (wp == T_FULLSCREEN) {
            m.overlap_pending = false;
            check_fullscreen();
        }
        else if ((wp == T_BACKGROUND || wp == T_GLASS) && popup_moving()) {
            if (wp == T_BACKGROUND) SetTimer(m.wnd, T_BACKGROUND, 72, NULL);
        } else if (wp == T_BACKGROUND || wp == T_GLASS) {
            if (wp == T_BACKGROUND) {
                m.background_pending = false;
                if (m.glass_timer_ms > (UINT)app.cfg.glass_refresh) restart_glass_timer();
                dock_background_changed();
                menubar_background_changed();
            } else if (m.background_pending || dock_animating()) return 0;
            else {
                UINT base = (UINT)app.cfg.glass_refresh;
                ULONGLONG now = GetTickCount64();
                UINT dp = dock_glass_poll(base, now);
                UINT mp = menubar_glass_poll(base, now);
                UINT next = dp && mp ? (dp < mp ? dp : mp) : (dp ? dp : (mp ? mp : base));
                if (next != m.glass_timer_ms) {
                    m.glass_timer_ms = next;
                    SetTimer(m.wnd, T_GLASS, m.glass_timer_ms, NULL);
                }
            }
        }
        return 0;
    case WM_OPEN_SEARCH:
        if (!m.quitting && !popup_any_open()) spotlight_toggle();
        return 0;
    case WM_KEY_ACTION:
        if (wp == KEYS_LAUNCHER) request_launcher(true);
        else if (wp == KEYS_VOLUME) volume_key((DWORD)lp);
        else if (wp == KEYS_SWITCHER) switcher_key(LOWORD(lp), (wchar_t)HIWORD(lp));
        else if (wp == KEYS_INDICATORS) indicator_key((DWORD)lp);
        else if (wp == KEYS_QUICKLOOK) {
            if (!m.quitting && !popup_any_open() && !quicklook_explorer((HWND)lp)) keys_replay_space();
        }
        else menubar_layout_key(lp != 0);
        return 0;
    case WM_POWERBROADCAST: {
        int level = display_brightness_event(wp, lp);
        if (level >= 0 && app.cfg.osd_indicators && !popup_any_open()) volume_hud_show_brightness((float)level / 100.f);
        return TRUE;
    }
    case WM_HOTKEY:
        if (wp == HOTKEY_SEARCH) {
            request_launcher(true);
            return 0;
        }
        if (wp == HOTKEY_TILE_LEFT)    { layouts_tile_active(LAYOUT_LEFT); return 0; }
        if (wp == HOTKEY_TILE_RIGHT)   { layouts_tile_active(LAYOUT_RIGHT); return 0; }
        if (wp == HOTKEY_TILE_FILL)    { layouts_tile_active(LAYOUT_FILL); return 0; }
        if (wp == HOTKEY_TILE_RESTORE) { layouts_restore_active(); return 0; }
        if (wp == HOTKEY_TILE_CENTER)  { layouts_tile_active(LAYOUT_CENTER); return 0; }
        if (wp == HOTKEY_TILE_TL)      { layouts_tile_active(LAYOUT_TOP_LEFT); return 0; }
        if (wp == HOTKEY_TILE_TR)      { layouts_tile_active(LAYOUT_TOP_RIGHT); return 0; }
        if (wp == HOTKEY_TILE_BL)      { layouts_tile_active(LAYOUT_BOTTOM_LEFT); return 0; }
        if (wp == HOTKEY_TILE_BR)      { layouts_tile_active(LAYOUT_BOTTOM_RIGHT); return 0; }
        if (wp == HOTKEY_AUTOHIDE) {
            Config c = app.cfg;
            c.autohide = !c.autohide;
            app_set_config(&c);
            settings_sync();
        }
        return 0;
    case WM_CLIPBOARDUPDATE:
        if (!m.quitting) clipboard_hist_capture(h);
        return 0;
    case WM_DISPLAYCHANGE:
        if (dock_hwnd()) {
            display_select(app.cfg.monitor);
            app_displays_changed();
        }
        return 0;
    case WM_SETTINGCHANGE: {
        bool was = app.dark;
        bool was_transparent = app.transparency;
        system_motion_changed();
        resolve_theme();
        if (was != app.dark || was_transparent != app.transparency) {
            dock_theme_changed();
            menubar_theme_changed();
            popup_appearance_changed();
            notice_appearance_changed();
            restart_glass_timer();
            settings_sync();
            app_wake();
        }
        if (wp == SPI_SETDESKWALLPAPER) background_changed_soon(false);
        return 0;
    }
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void on_dir_change(void)
{
    FindNextChangeNotification(m.dir_change);
    FILETIME ft;
    if (file_time(app.cfg_path, &ft) && CompareFileTime(&ft, &m.cfg_time) != 0)
        SetTimer(m.wnd, T_RELOAD, 200, NULL);
}


static bool busy(void)
{
    return m.wake || dock_busy() || menubar_busy() || popup_fading() || notice_busy() || volume_hud_busy() ||
           settings_busy();
}

static void frame(void)
{
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    float dt = (float)((double)(now.QuadPart - m.last.QuadPart) / (double)m.freq.QuadPart);
    m.last = now;
    if (dt > 0.05f) dt = 0.05f;
    if (dt < 0.f) dt = 0.f;
    m.wake = false;
    popup_fade_tick();
    notice_frame(dt);
    volume_hud_frame(dt);
    settings_tick();
    dock_frame(dt);
    menubar_frame(dt, dock_sliding());
}

void app_frame_now(void) { frame(); }
bool app_busy(void) { return busy(); }

static double refresh_period(void)
{
    static double period;
    static ULONGLONG read_at;
    ULONGLONG now = GetTickCount64();
    if (period > 0.0 && now - read_at < 2000) return period;
    DWM_TIMING_INFO info = { .cbSize = sizeof info };
    period = SUCCEEDED(DwmGetCompositionTimingInfo(NULL, &info)) && info.qpcRefreshPeriod
                 ? (double)info.qpcRefreshPeriod / (double)m.freq.QuadPart
                 : 1.0 / 60.0;
    read_at = now;
    return period;
}

static void wait_for_late_frame(double frame_cost)
{
    double wait = refresh_period() - frame_cost * 1.25 - 0.002;
    if (wait >= 0.002) Sleep((DWORD)(wait * 1000.0));
}

static bool pump(void)
{
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return false;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return true;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show)
{
    (void)prev; (void)show;
    if (!cmd || !wcsstr(cmd, L"--launcher-icon-worker")) {
        if (!cmd || wcsncmp(cmd, L"--claude-usage-status", 21)) close_previous_app();
        adopt_previous_folder(&FOLDERID_LocalAppData);
        adopt_previous_folder(&FOLDERID_RoamingAppData);
    }
    if (cmd && !wcscmp(cmd, L"--launcher-icon-worker")) return icon_worker_run();
    if (cmd && !wcscmp(cmd, L"--claude-usage-status")) return ai_usage_claude_status();
    if (cmd && !wcsncmp(cmd, L"--taskbar-guard ", 16)) return taskbar_guard_run(inst, cmd + 16);
    if (cmd && !wcsncmp(cmd, L"--restart ", 10)) await_previous_instance(cmd + 10);
    bool want_settings = cmd && wcsstr(cmd, L"--settings");
    m.msg_open_settings = RegisterWindowMessageW(L"Dock.OpenSettings");
    m.msg_taskbar_created = RegisterWindowMessageW(L"TaskbarCreated");
    if (trace_time_us()) m.msg_frame_probe = RegisterWindowMessageW(L"Dock.FrameProbe");

    HANDLE single = CreateMutexW(NULL, TRUE, L"Dock.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(L"DockApp", NULL);
        if (other) {
            DWORD pid = 0;
            GetWindowThreadProcessId(other, &pid);
            AllowSetForegroundWindow(pid);
            WPARAM what = (cmd && wcsstr(cmd, L"--launchpad")) ? 1 : (cmd && wcsstr(cmd, L"--search")) ? 2 : 0;
            PostMessageW(other, m.msg_open_settings, what, 0);
        }
        return 0;
    }

    adopt_previous_startup();
    enable_per_monitor_dpi();
    timeBeginPeriod(1);
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    QueryPerformanceFrequency(&m.freq);
    QueryPerformanceCounter(&m.last);
    app.inst = inst;

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.hInstance = inst;
    wc.lpfnWndProc = app_proc;
    app_window_icons(&wc);
    wc.lpszClassName = L"DockApp";
    RegisterClassExW(&wc);
    m.wnd = CreateWindowExW(0, L"DockApp", APP_NAME, WS_OVERLAPPED, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!m.wnd) return 1;

    trace("start");
    choose_config_path();
    if (!load_config()) config_defaults(&app.cfg);
    display_select(app.cfg.monitor);
    resolve_theme();
    app.last_app = GetForegroundWindow();

    trace("config loaded, style %d, position %d", app.cfg.style, app.cfg.position);
    bool mb = menubar_create();
    trace("menu bar created: %d", (int)mb);
    if (!dock_create()) { trace("dock_create failed"); return 1; }
    trace("dock created");
    display_brightness_watch(m.wnd);
    tray_host_start(dock_hwnd(), WM_DOCK_OVERLAY);
    taskbar_apply();
    edges_apply();
    usage_apply();
    search_apply();
    restart_glass_timer();

    m.hook_fg = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, NULL,
                                on_win_event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, NULL,
                    on_win_event, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    watch_foreground_moves(GetForegroundWindow());
    check_fullscreen();
    RegisterHotKey(m.wnd, HOTKEY_AUTOHIDE, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'D');
    RegisterHotKey(m.wnd, HOTKEY_TILE_LEFT, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_LEFT);
    RegisterHotKey(m.wnd, HOTKEY_TILE_RIGHT, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_RIGHT);
    RegisterHotKey(m.wnd, HOTKEY_TILE_FILL, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_UP);
    RegisterHotKey(m.wnd, HOTKEY_TILE_RESTORE, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_DOWN);
    RegisterHotKey(m.wnd, HOTKEY_TILE_CENTER, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'C');
    RegisterHotKey(m.wnd, HOTKEY_TILE_TL, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, '1');
    RegisterHotKey(m.wnd, HOTKEY_TILE_TR, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, '2');
    RegisterHotKey(m.wnd, HOTKEY_TILE_BL, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, '3');
    RegisterHotKey(m.wnd, HOTKEY_TILE_BR, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, '4');
    clipboard_hist_load();
    AddClipboardFormatListener(m.wnd);

    m.dir_change = FindFirstChangeNotificationW(m.cfg_dir, FALSE,
                                                FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME);
    if (m.dir_change == INVALID_HANDLE_VALUE) m.dir_change = NULL;

    if (want_settings) settings_open();
    app_wake();
    app_schedule_idle_release();
    trace("entering the message loop");

    bool was_idle = true;
    double frame_cost = 0.004;
    for (;;) {
        if (busy()) {
            if (was_idle) {
                QueryPerformanceCounter(&m.last);
                was_idle = false;
            } else {
                wait_for_late_frame(frame_cost);
            }
            LARGE_INTEGER t0, t1;
            QueryPerformanceCounter(&t0);
            if (!pump()) break;
            if (m.dir_change && WaitForSingleObject(m.dir_change, 0) == WAIT_OBJECT_0) on_dir_change();
            if (!busy()) continue;
            frame();
            QueryPerformanceCounter(&t1);
            frame_cost = frame_cost * 0.8 + 0.2 * (double)(t1.QuadPart - t0.QuadPart) / (double)m.freq.QuadPart;
            frame_sync(app.cfg.frame_rate);
        } else {
            was_idle = true;
            DWORD nh = m.dir_change ? 1u : 0u;
            DWORD r = MsgWaitForMultipleObjectsEx(nh, nh ? &m.dir_change : NULL, INFINITE,
                                                  QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (nh && r == WAIT_OBJECT_0) on_dir_change();
            if (!pump()) break;
        }
    }

    display_brightness_watch(NULL);
    tray_host_stop();
    taskbar_guard_stop();
    taskbar_autohide(false);
    save_now();
    frame_probe_finish();
    edges_stop();
    preview_hide();
    notice_shutdown();
    index_shutdown();
    stats_shutdown();
    system_shutdown();
    UnregisterHotKey(m.wnd, HOTKEY_AUTOHIDE);
    UnregisterHotKey(m.wnd, HOTKEY_SEARCH);
    for (int hk = HOTKEY_TILE_LEFT; hk <= HOTKEY_TILE_BR; hk++) UnregisterHotKey(m.wnd, hk);
    if (m.hook_loc) UnhookWinEvent(m.hook_loc);
    if (m.hook_fg) UnhookWinEvent(m.hook_fg);
    if (m.dir_change) FindCloseChangeNotification(m.dir_change);
    dock_destroy();
    menubar_destroy();
    DestroyWindow(m.wnd);
    timeEndPeriod(1);
    CoUninitialize();
    if (single) CloseHandle(single);
    return 0;
}
