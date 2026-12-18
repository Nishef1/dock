/*
 * settings.c - the Dock Settings window.
 *
 * Built from the same schema table (kSettings) that reads and writes
 * dock.ini, with standard Windows controls: a sidebar of sections, and for
 * each setting a slider, a switch or a list. Every change is applied to the
 * dock and the menu bar at once (live preview) and saved a moment later.
 */
#include "settings.h"
#include "core/platform.h"
#include <commctrl.h>
#include <math.h>
#include <uxtheme.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#define ID_SIDEBAR   10
#define ID_DEFAULTS  11
#define ID_EDITINI   12
#define ID_DONE      13
#define ID_STARTUP   14
#define ID_CTRL0     1000     /* + setting index */
#define ID_VALUE0    2000     /* + setting index */
#define MAX_ROWS     16

static struct {
    HWND   wnd, sidebar, heading;
    HWND   rows[MAX_ROWS][3];   /* title, control, value */
    int    row_setting[MAX_ROWS];
    int    nrows;
    HWND   startup;
    HFONT  font, bold;
    int    group;
    float  s;
    bool   syncing;
} w;

HWND settings_hwnd(void) { return w.wnd; }

static int S(float v) { return (int)(v * w.s + 0.5f); }

static HWND make(const wchar_t *cls, const wchar_t *text, DWORD style, int x, int y, int cw, int ch, int id)
{
    HWND h = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, x, y, cw, ch, w.wnd,
                             (HMENU)(INT_PTR)id, app.inst, NULL);
    SendMessageW(h, WM_SETFONT, (WPARAM)w.font, TRUE);
    return h;
}

static void format_value(const Setting *s, float v, wchar_t *out, int cap)
{
    if (fabsf(v - roundf(v)) < 0.001f) swprintf(out, (size_t)cap, L"%d %hs", (int)roundf(v), s->unit);
    else swprintf(out, (size_t)cap, L"%.1f %hs", (double)v, s->unit);
    if (s->offset == offsetof(Config, glass_refresh) && v < 50.f) wcscpy(out, L"on changes");
}

static void fill_controls(void)
{
    w.syncing = true;
    for (int r = 0; r < w.nrows; r++) {
        const Setting *s = &kSettings[w.row_setting[r]];
        float v = setting_get(&app.cfg, s);
        HWND c = w.rows[r][1];
        if (s->type == SET_BOOL) {
            SendMessageW(c, BM_SETCHECK, v >= 0.5f ? BST_CHECKED : BST_UNCHECKED, 0);
        } else if (s->type == SET_ENUM) {
            SendMessageW(c, CB_SETCURSEL, (WPARAM)(int)(v + 0.5f), 0);
        } else {
            SendMessageW(c, TBM_SETPOS, TRUE, (LPARAM)(int)roundf((v - s->lo) / s->step));
            wchar_t buf[64];
            format_value(s, v, buf, 64);
            SetWindowTextW(w.rows[r][2], buf);
        }
    }
    if (w.startup) SendMessageW(w.startup, BM_SETCHECK, app_startup_enabled() ? BST_CHECKED : BST_UNCHECKED, 0);
    w.syncing = false;
}

static void build_page(int group)
{
    for (int r = 0; r < w.nrows; r++)
        for (int k = 0; k < 3; k++)
            if (w.rows[r][k]) DestroyWindow(w.rows[r][k]);
    memset(w.rows, 0, sizeof w.rows);
    if (w.startup) DestroyWindow(w.startup);
    w.startup = NULL;
    w.nrows = 0;
    w.group = group;
    SetWindowTextW(w.heading, kGroupTitles[group]);

    int x0 = S(200), y = S(58), title_w = S(250), ctrl_x = x0 + title_w + S(8);
    for (int i = 0; i < kSettingCount && w.nrows < MAX_ROWS; i++) {
        const Setting *s = &kSettings[i];
        if (s->group != group) continue;
        int r = w.nrows++;
        w.row_setting[r] = i;
        if (s->type == SET_BOOL) {
            w.rows[r][1] = make(L"BUTTON", s->title, BS_AUTOCHECKBOX | WS_TABSTOP, x0, y, S(420), S(24), ID_CTRL0 + i);
        } else {
            w.rows[r][0] = make(L"STATIC", s->title, SS_LEFT | SS_CENTERIMAGE, x0, y, title_w, S(26), 0);
            if (s->type == SET_ENUM) {
                HWND c = make(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, ctrl_x, y, S(200), S(200), ID_CTRL0 + i);
                const wchar_t *p = s->labels;
                wchar_t item[64];
                while (p && *p) {
                    int k = 0;
                    while (p[k] && p[k] != L'|' && k < 63) { item[k] = p[k]; k++; }
                    item[k] = 0;
                    SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)item);
                    p += k;
                    if (*p == L'|') p++;
                }
                w.rows[r][1] = c;
            } else {
                HWND c = make(TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS | WS_TABSTOP, ctrl_x - S(4), y, S(190), S(28), ID_CTRL0 + i);
                SendMessageW(c, TBM_SETRANGEMIN, FALSE, 0);
                SendMessageW(c, TBM_SETRANGEMAX, TRUE, (LPARAM)(int)roundf((s->hi - s->lo) / s->step));
                w.rows[r][1] = c;
                w.rows[r][2] = make(L"STATIC", L"", SS_LEFT | SS_CENTERIMAGE, ctrl_x + S(190), y, S(90), S(26), ID_VALUE0 + i);
            }
        }
        y += S(36);
    }
    if (group == GROUP_BEHAVIOUR)
        w.startup = make(L"BUTTON", L"Start LiteDock with Windows", BS_AUTOCHECKBOX | WS_TABSTOP, x0, y, S(420), S(24), ID_STARTUP);
    fill_controls();
}

static void changed(int id)
{
    if (w.syncing) return;
    int i = id - ID_CTRL0;
    if (i < 0 || i >= kSettingCount) return;
    const Setting *s = &kSettings[i];
    HWND c = GetDlgItem(w.wnd, id);
    Config cfg = app.cfg;
    float v;
    if (s->type == SET_BOOL) v = SendMessageW(c, BM_GETCHECK, 0, 0) == BST_CHECKED ? 1.f : 0.f;
    else if (s->type == SET_ENUM) v = (float)SendMessageW(c, CB_GETCURSEL, 0, 0);
    else v = s->lo + (float)SendMessageW(c, TBM_GETPOS, 0, 0) * s->step;
    setting_put(&cfg, s, v);
    /* magnified size never below the resting size */
    if (cfg.max_size < cfg.icon_size) cfg.max_size = cfg.icon_size;
    if (s->type == SET_FLOAT) {
        wchar_t buf[64];
        format_value(s, setting_get(&cfg, s), buf, 64);
        SetWindowTextW(GetDlgItem(w.wnd, ID_VALUE0 + i), buf);
    }
    app_set_config(&cfg);
}

static LRESULT CALLBACK settings_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_HSCROLL:
        if (lp) changed(GetDlgCtrlID((HWND)lp));
        return 0;
    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        if (id == ID_SIDEBAR && code == LBN_SELCHANGE) {
            int sel = (int)SendMessageW(w.sidebar, LB_GETCURSEL, 0, 0);
            if (sel >= 0 && sel != w.group) build_page(sel);
        } else if (id == ID_DONE || id == IDCANCEL) {
            DestroyWindow(h);
        } else if (id == ID_EDITINI) {
            app_edit_ini();
        } else if (id == ID_DEFAULTS) {
            Config c;
            config_defaults(&c);
            app_set_config(&c);
            fill_controls();
        } else if (id == ID_STARTUP && code == BN_CLICKED && !w.syncing) {
            app_set_startup(SendMessageW(w.startup, BM_GETCHECK, 0, 0) == BST_CHECKED);
        } else if (id >= ID_CTRL0 && id < ID_CTRL0 + kSettingCount &&
                   (code == BN_CLICKED || code == CBN_SELCHANGE)) {
            changed(id);
        }
        return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLORBTN:
        SetBkMode((HDC)wp, TRANSPARENT);
        return (LRESULT)GetSysColorBrush(COLOR_WINDOW);
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        if (w.font) DeleteObject(w.font);
        if (w.bold) DeleteObject(w.bold);
        memset(&w, 0, sizeof w);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void settings_sync(void)
{
    if (w.wnd) fill_controls();
}

void settings_open(void)
{
    if (w.wnd) {
        ShowWindow(w.wnd, SW_RESTORE);
        SetForegroundWindow(w.wnd);
        return;
    }
    static bool registered;
    if (!registered) {
        INITCOMMONCONTROLSEX icc = { sizeof icc, ICC_BAR_CLASSES | ICC_STANDARD_CLASSES };
        InitCommonControlsEx(&icc);
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof wc);
        wc.cbSize = sizeof wc;
        wc.hInstance = app.inst;
        wc.lpfnWndProc = settings_proc;
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        wc.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
        wc.hIcon = LoadIconW(app.inst, MAKEINTRESOURCEW(1));
        wc.lpszClassName = L"LiteDockSettings";
        RegisterClassExW(&wc);
        registered = true;
    }
    RECT mon, work;
    primary_monitor(&mon, &work);
    UINT dpi = win_dpi(NULL);
    w.s = (float)dpi / 96.f;
    RECT rc = { 0, 0, S(760), S(560) };
    DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    AdjustWindowRectEx(&rc, style, FALSE, 0);
    int ww = rc.right - rc.left, wh = rc.bottom - rc.top;
    w.wnd = CreateWindowExW(0, L"LiteDockSettings", L"LiteDock Settings", style,
                            (work.left + work.right - ww) / 2, (work.top + work.bottom - wh) / 2, ww, wh,
                            NULL, NULL, app.inst, NULL);
    if (!w.wnd) return;
    /* the window may have landed on a monitor with another scale */
    w.s = (float)win_dpi(w.wnd) / 96.f;
    set_window_dark_title(w.wnd, app.dark);

    w.font = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    w.bold = CreateFontW(-S(22), 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");

    w.sidebar = make(L"LISTBOX", L"", LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | WS_TABSTOP, S(16), S(16), S(164), S(470), ID_SIDEBAR);
    SetWindowTheme(w.sidebar, L"Explorer", NULL);
    SendMessageW(w.sidebar, LB_SETITEMHEIGHT, 0, S(30));
    for (int g = 0; g < GROUP_COUNT; g++) SendMessageW(w.sidebar, LB_ADDSTRING, 0, (LPARAM)kGroupTitles[g]);
    SendMessageW(w.sidebar, LB_SETCURSEL, 0, 0);

    w.heading = make(L"STATIC", L"", SS_LEFT, S(200), S(14), S(520), S(34), 0);
    SendMessageW(w.heading, WM_SETFONT, (WPARAM)w.bold, TRUE);

    make(L"BUTTON", L"Restore Defaults", BS_PUSHBUTTON | WS_TABSTOP, S(16), S(508), S(150), S(34), ID_DEFAULTS);
    make(L"BUTTON", L"Open dock.ini", BS_PUSHBUTTON | WS_TABSTOP, S(176), S(508), S(130), S(34), ID_EDITINI);
    make(L"BUTTON", L"Done", BS_DEFPUSHBUTTON | WS_TABSTOP, S(624), S(508), S(120), S(34), ID_DONE);

    w.group = -1;
    build_page(0);
    ShowWindow(w.wnd, SW_SHOWNORMAL);
    SetForegroundWindow(w.wnd);
}
