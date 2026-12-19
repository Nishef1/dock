/*
 * main.c - entry point and frame loop.
 *
 * Everything runs on one thread. While something moves we render once per
 * display refresh (DwmFlush paces us to vsync); when everything has settled
 * we block in MsgWaitForMultipleObjects and use no CPU at all.
 */
#include "ui/notice.h"
#include "app.h"
#include "core/platform.h"
#include "dock/dock.h"
#include "menubar/menubar.h"
#include "settings/settings.h"
#include "system/system.h"
#include "ui/popup.h"
#include "dock/preview.h"
#include "edges.h"
#include "search/index.h"
#include "launchpad/launchpad.h"
#include "search/spotlight.h"
#include <shellapi.h>
#include <shlobj.h>
#include <dwmapi.h>
#include <mmsystem.h>
#include <wchar.h>
#include <stdio.h>
#include <string.h>

App app;

enum { T_SAVE = 1, T_RELOAD, T_BACKGROUND, T_GLASS, T_FULLSCREEN, T_LAUNCHPAD_WARM };
#define HOTKEY_AUTOHIDE 1
#define HOTKEY_SEARCH   2
#define WM_OPEN_SEARCH  (WM_APP + 52)

static struct {
    HWND          wnd;             /* hidden message window */
    bool          wake;
    UINT          msg_open_settings;
    bool          background_pending, overlap_pending;
    FILETIME      cfg_time;
    wchar_t       cfg_dir[MAX_PATH];
    HANDLE        dir_change;
    HWINEVENTHOOK hook_fg, hook_loc;
    LARGE_INTEGER freq, last;
    bool          quitting;
} m;

void app_wake(void) { m.wake = true; }

#define WM_SYSTEM_CHANGED (WM_APP + 50)
#define WM_USAGE_CHANGED  (WM_APP + 51)

/* worker threads in system/ call this when they have new data */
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
    HWND all[] = { dock_hwnd(), menubar_hwnd(), notice_hwnd() };
    for (int i = 0; i < (int)ARRAYSIZE(all) && n < cap; i++)
        if (all[i]) out[n++] = all[i];
    for (HWND h = FindWindowExW(NULL, NULL, L"LiteDockPopup", NULL); h && n < cap;
         h = FindWindowExW(NULL, h, L"LiteDockPopup", NULL))
        if (app_owns(h)) out[n++] = h;
    HWND pv = preview_hwnd();
    if (pv && n < cap) out[n++] = pv;
    return n;
}

/* ---------- theme ---------- */

static void resolve_theme(void)
{
    app.dark = app.cfg.theme == THEME_DARK || (app.cfg.theme == THEME_AUTO && system_is_dark());
}

/* ---------- dock.ini ---------- */

static void choose_config_path(void)
{
    wchar_t exe[MAX_PATH];
    GetModuleFileNameW(NULL, exe, MAX_PATH);
    wchar_t *s = wcsrchr(exe, L'\\');
    if (s) *s = 0;
    swprintf(app.cfg_path, MAX_PATH, L"%ls\\dock.ini", exe);
    if (GetFileAttributesW(app.cfg_path) == INVALID_FILE_ATTRIBUTES && !config_write_default(app.cfg_path)) {
        /* exe folder not writable: fall back to %APPDATA%\LiteDock */
        wchar_t dir[MAX_PATH];
        if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, 0, dir))) {
            swprintf(app.cfg_path, MAX_PATH, L"%ls\\LiteDock", dir);
            CreateDirectoryW(app.cfg_path, NULL);
            swprintf(app.cfg_path, MAX_PATH, L"%ls\\LiteDock\\dock.ini", dir);
            if (GetFileAttributesW(app.cfg_path) == INVALID_FILE_ATTRIBUTES) config_write_default(app.cfg_path);
        }
    }
    wcsncpy(m.cfg_dir, app.cfg_path, MAX_PATH - 1);
    s = wcsrchr(m.cfg_dir, L'\\');
    if (s) *s = 0;
}

static bool load_config(void)
{
    Config c;
    int n = 0;
    if (!config_load(app.cfg_path, &c, app.apps, &n, APP_MAX_ITEMS)) return false;
    app.cfg = c;
    app.napps = n;
    if (c.legacy_file) {                 /* version 1 file: rewrite its keys once */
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
    if (glass && app.cfg.glass_refresh >= 50.f)
        SetTimer(m.wnd, T_GLASS, (UINT)app.cfg.glass_refresh, NULL);
    else
        KillTimer(m.wnd, T_GLASS);
}

/* Usage reads follow visibility in the menu bar and open panels. */
static void usage_apply(void)
{
    bool bar = app.cfg.mb_enabled && app.cfg.st_menubar;
    int mode = app.cfg.st_display[2];
    bool vram = app.cfg.st_gpu && (mode == 2 || mode == 3);
    stats_want(bar, app.cfg.st_gpu || (bar && app.cfg.st_gpu_temp),
               bar && (app.cfg.st_gpu_temp || vram),
               (int)app.cfg.st_interval);
}

/* the search hotkey and the file index follow the Search settings */
static void search_apply(void)
{
    static int registered = 3;             /* 0..2: that hotkey is held; 3: none; -1: failed, retry */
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

void app_reload(void)
{
    if (!load_config()) return;          /* keep what we have if the file is unreadable */
    display_select(app.cfg.monitor);
    resolve_theme();
    dock_apply(true);
    menubar_apply();
    edges_apply();
    usage_apply();
    search_apply();
    settings_sync();
    check_fullscreen();
    restart_glass_timer();
    app_wake();
}

void app_set_config(const Config *c)
{
    bool theme = c->theme != app.cfg.theme;
    bool changed_display = _wcsicmp(c->monitor, app.cfg.monitor) != 0;
    app.cfg = *c;
    if (changed_display) display_select(app.cfg.monitor);
    if (theme) resolve_theme();
    dock_apply(false);
    menubar_apply();
    edges_apply();
    usage_apply();
    search_apply();
    if (changed_display) check_fullscreen();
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
    ShellExecuteW(NULL, L"open", app.cfg_path, NULL, NULL, SW_SHOWNORMAL);
}

void app_quit(void)
{
    if (m.quitting) return;
    m.quitting = true;
    save_now();
    PostQuitMessage(0);
}

/* ---------- start with Windows ---------- */

static const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

bool app_startup_enabled(void)
{
    DWORD sz = 0;
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"LiteDock", RRF_RT_REG_SZ, NULL, NULL, &sz) == ERROR_SUCCESS;
}

void app_set_startup(bool on)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (!on) {
        RegDeleteValueW(k, L"LiteDock");
    } else {
        wchar_t exe[MAX_PATH], cmd[MAX_PATH + 4];
        GetModuleFileNameW(NULL, exe, MAX_PATH);
        swprintf(cmd, MAX_PATH + 4, L"\"%ls\"", exe);
        RegSetValueExW(k, L"LiteDock", 0, REG_SZ, (const BYTE *)cmd, (DWORD)((wcslen(cmd) + 1) * sizeof(wchar_t)));
    }
    RegCloseKey(k);
}

/* ---------- full screen, foreground, background ---------- */

static void check_fullscreen(void)
{
    HWND fg = GetForegroundWindow();
    bool fs = app.cfg.hide_on_fullscreen && is_fullscreen_window(fg);
    if (fs != app.fullscreen) {
        app.fullscreen = fs;
        dock_fullscreen_changed();
        menubar_fullscreen_changed();
        app_wake();
    }
    dock_foreground_changed(fg);
}

static void background_changed_soon(void)
{
    if (!m.background_pending)
        m.background_pending = SetTimer(m.wnd, T_BACKGROUND, 72, NULL) != 0;
}

static void overlap_changed_soon(void)
{
    if (!m.overlap_pending)
        m.overlap_pending = SetTimer(m.wnd, T_FULLSCREEN, 32, NULL) != 0;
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
        watch_foreground_moves(h);
        check_fullscreen();
        menubar_foreground_changed(h);
        background_changed_soon();
    } else if (ev == EVENT_SYSTEM_MINIMIZEEND || ev == EVENT_SYSTEM_MINIMIZESTART) {
        overlap_changed_soon();
        background_changed_soon();
    } else if (ev == EVENT_OBJECT_LOCATIONCHANGE && obj == OBJID_WINDOW && child == CHILDID_SELF &&
               h == GetForegroundWindow()) {
        overlap_changed_soon();
        background_changed_soon();
    }
}

/* ---------- message window ---------- */

static LRESULT CALLBACK app_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == m.msg_open_settings && msg) {
        /* a second start: --settings (0), --launchpad (1) or --search (2) */
        if (wp == 0) settings_open();
        else if (popup_any_open()) { popup_cancel_all(); PostMessageW(h, msg, wp, lp); }
        else if (wp == 1) launchpad_show(false);
        else if (wp == 2) spotlight_toggle();
        return 0;
    }
    switch (msg) {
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
    case WM_LAUNCHPAD_WARM:
        if (app.cfg.launchpad_floating) launchpad_warm_icons(win_dpi(dock_hwnd()));
        return 0;
    case WM_TIMER:
        if (wp != T_GLASS) KillTimer(h, wp);
        if (wp == T_SAVE) save_now();
        else if (wp == T_RELOAD) app_reload();
        else if (wp == T_LAUNCHPAD_WARM && app.cfg.launchpad_floating && !popup_any_open()) launchpad_warm_start(h);
        else if (wp == T_FULLSCREEN) {
            m.overlap_pending = false;
            check_fullscreen();
        }
        else if (wp == T_BACKGROUND || wp == T_GLASS) {
            if (wp == T_BACKGROUND) m.background_pending = false;
            dock_background_changed();
            menubar_background_changed();
        }
        return 0;
    case WM_OPEN_SEARCH:
        if (!popup_any_open()) spotlight_toggle();
        return 0;
    case WM_HOTKEY:
        if (wp == HOTKEY_SEARCH) {
            /* close whatever menu is open first; Spotlight opens once its loop has ended */
            if (spotlight_open()) spotlight_toggle();
            else if (popup_any_open()) { popup_cancel_all(); PostMessageW(h, WM_OPEN_SEARCH, 0, 0); }
            else spotlight_toggle();
            return 0;
        }
        if (wp == HOTKEY_AUTOHIDE) {
            Config c = app.cfg;
            c.autohide = !c.autohide;
            app_set_config(&c);
            settings_sync();
        }
        return 0;
    case WM_DISPLAYCHANGE:
        if (dock_hwnd()) {
            preview_hide();
            display_select(app.cfg.monitor);
            dock_apply(false);
            menubar_apply();
            edges_apply();
            check_fullscreen();
            settings_sync();
        }
        return 0;
    case WM_SETTINGCHANGE:
        if (lp && !wcscmp((const wchar_t *)lp, L"ImmersiveColorSet")) {
            bool was = app.dark;
            resolve_theme();
            if (was != app.dark) {
                dock_theme_changed();
                menubar_theme_changed();
                app_wake();
            }
        }
        if (wp == SPI_SETDESKWALLPAPER) background_changed_soon();
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void on_dir_change(void)
{
    FindNextChangeNotification(m.dir_change);
    FILETIME ft;
    if (file_time(app.cfg_path, &ft) && CompareFileTime(&ft, &m.cfg_time) != 0)
        SetTimer(m.wnd, T_RELOAD, 200, NULL);   /* let the editor finish writing */
}

/* ---------- frame loop ---------- */

static bool busy(void)
{
    return m.wake || dock_busy() || menubar_busy() || popup_fading() || notice_busy();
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
    dock_frame(dt);
    menubar_frame(dt);
}

void app_frame_now(void) { frame(); }
bool app_busy(void) { return busy(); }

static bool pump(void)
{
    MSG msg;
    while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return false;
        HWND s = settings_hwnd();
        if (s && IsDialogMessageW(s, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return true;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE prev, PWSTR cmd, int show)
{
    (void)prev; (void)show;
    bool want_settings = cmd && wcsstr(cmd, L"--settings");
    m.msg_open_settings = RegisterWindowMessageW(L"LiteDock.OpenSettings");

    HANDLE single = CreateMutexW(NULL, TRUE, L"LiteDock.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        /* already running: starting it again opens the settings (or Launchpad
           with --launchpad, Spotlight with --search) */
        HWND other = FindWindowW(L"LiteDockApp", NULL);
        if (other) {
            DWORD pid = 0;
            GetWindowThreadProcessId(other, &pid);
            AllowSetForegroundWindow(pid);
            WPARAM what = (cmd && wcsstr(cmd, L"--launchpad")) ? 1 : (cmd && wcsstr(cmd, L"--search")) ? 2 : 0;
            PostMessageW(other, m.msg_open_settings, what, 0);
        }
        return 0;
    }

    enable_per_monitor_dpi();
    /* a 1 ms timer period: without it the Sleep() fallbacks in the frame loops
       land on the 15.6 ms default tick, which is slower than one frame of a
       fast display and shows up as choppy animation */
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
    wc.lpszClassName = L"LiteDockApp";
    RegisterClassExW(&wc);
    m.wnd = CreateWindowExW(0, L"LiteDockApp", APP_NAME, WS_OVERLAPPED, 0, 0, 0, 0, NULL, NULL, inst, NULL);
    if (!m.wnd) return 1;

    trace("start");
    choose_config_path();
    if (!load_config()) config_defaults(&app.cfg);
    display_select(app.cfg.monitor);
    resolve_theme();
    app.last_app = GetForegroundWindow();

    /* the menu bar first, so its reservation at the top is in place when the dock measures */
    trace("config loaded, style %d, position %d", app.cfg.style, app.cfg.position);
    bool mb = menubar_create();
    trace("menu bar created: %d", (int)mb);
    if (!dock_create()) { trace("dock_create failed"); return 1; }
    trace("dock created");
    SetTimer(m.wnd, T_LAUNCHPAD_WARM, 750, NULL);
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

    m.dir_change = FindFirstChangeNotificationW(m.cfg_dir, FALSE,
                                                FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_FILE_NAME);
    if (m.dir_change == INVALID_HANDLE_VALUE) m.dir_change = NULL;

    if (want_settings) settings_open();
    app_wake();
    trace("entering the message loop");

    bool was_idle = true;
    for (;;) {
        if (busy()) {
            if (was_idle) {
                QueryPerformanceCounter(&m.last);
                was_idle = false;
            }
            if (!pump()) break;
            if (m.dir_change && WaitForSingleObject(m.dir_change, 0) == WAIT_OBJECT_0) on_dir_change();
            if (!busy()) continue;
            LARGE_INTEGER t0, t1;
            QueryPerformanceCounter(&t0);
            frame();
            /* pace to the compositor (vsync); fall back to a short sleep */
            if (FAILED(DwmFlush())) Sleep(7);
            QueryPerformanceCounter(&t1);
            if ((double)(t1.QuadPart - t0.QuadPart) / (double)m.freq.QuadPart < 0.001) Sleep(1);
        } else {
            was_idle = true;
            DWORD nh = m.dir_change ? 1u : 0u;
            DWORD r = MsgWaitForMultipleObjectsEx(nh, nh ? &m.dir_change : NULL, INFINITE,
                                                  QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            if (nh && r == WAIT_OBJECT_0) on_dir_change();
            if (!pump()) break;
        }
    }

    save_now();
    edges_stop();
    preview_hide();
    notice_shutdown();
    index_shutdown();
    stats_shutdown();
    system_shutdown();
    UnregisterHotKey(m.wnd, HOTKEY_AUTOHIDE);
    UnregisterHotKey(m.wnd, HOTKEY_SEARCH);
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
