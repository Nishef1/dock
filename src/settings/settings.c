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
#include "system/system.h"
#include "ui/ui.h"
#include "launchpad/launchpad.h"
#include <commctrl.h>
#include <commdlg.h>
#include <shlobj.h>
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
#define ID_APPLIST   15
#define ID_APP_UP    16
#define ID_APP_DOWN  17
#define ID_APP_DEL   18
#define ID_APP_ADD   19
#define ID_ADDFOLDER 20
#define ID_FINDPLACE 21
#define MAX_ROWS     24
#define MAX_EXTRA    10

static struct {
    HWND   wnd, sidebar, heading;
    HWND   rows[MAX_ROWS][3];   /* title, control, value */
    int    row_setting[MAX_ROWS];
    int    nrows;
    HWND   startup;
    HWND   extra[MAX_EXTRA];    /* page-specific controls (Apps list, buttons) */
    int    nextra;
    HWND   applist, place_status;
    bool   geocoding;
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

/* text settings, and numbers too fine for a slider (latitude), use an edit box */
static bool is_edit(const Setting *s)
{
    return s->type == SET_TEXT || (s->type == SET_FLOAT && s->step < 0.01f);
}

static bool is_font(const Setting *s) { return s->offset == offsetof(Config, font); }

static HWND extra(HWND h)
{
    if (w.nextra < MAX_EXTRA) w.extra[w.nextra++] = h;
    return h;
}

static void fill_apps(int sel)
{
    if (!w.applist) return;
    SendMessageW(w.applist, LB_RESETCONTENT, 0, 0);
    for (int i = 0; i < app.napps; i++) {
        const AppEntry *e = &app.apps[i];
        const wchar_t *name = e->separator ? L"\x2014 separator \x2014" : e->label[0] ? e->label : e->path;
        SendMessageW(w.applist, LB_ADDSTRING, 0, (LPARAM)name);
    }
    if (sel >= app.napps) sel = app.napps - 1;
    if (sel >= 0) SendMessageW(w.applist, LB_SETCURSEL, (WPARAM)sel, 0);
}

static int CALLBACK add_family(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type, LPARAM lp)
{
    (void)tm; (void)type;
    HWND c = (HWND)lp;
    if (lf->lfFaceName[0] != L'@' && SendMessageW(c, CB_FINDSTRINGEXACT, (WPARAM)-1, (LPARAM)lf->lfFaceName) == CB_ERR)
        SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)lf->lfFaceName);
    return 1;
}

static void fill_fonts(HWND c)
{
    HDC dc = GetDC(NULL);
    LOGFONTW lf;
    memset(&lf, 0, sizeof lf);
    lf.lfCharSet = DEFAULT_CHARSET;
    EnumFontFamiliesExW(dc, &lf, add_family, (LPARAM)c, 0);
    ReleaseDC(NULL, dc);
    SendMessageW(c, CB_INSERTSTRING, 0, (LPARAM)L"auto");
}

static void fill_controls(void)
{
    w.syncing = true;
    for (int r = 0; r < w.nrows; r++) {
        const Setting *s = &kSettings[w.row_setting[r]];
        float v = setting_get(&app.cfg, s);
        HWND c = w.rows[r][1];
        if (is_edit(s)) {
            if (GetFocus() == c || (GetParent(GetFocus()) == c)) continue;   /* the user is typing there */
            wchar_t buf[1024];
            if (s->type == SET_TEXT) wcsncpy(buf, setting_text(&app.cfg, s), 1023);
            else swprintf(buf, 64, L"%.4f", (double)v);
            buf[1023] = 0;
            SetWindowTextW(c, buf);
            continue;
        }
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
    for (int i = 0; i < w.nextra; i++) DestroyWindow(w.extra[i]);
    w.nextra = 0;
    w.applist = w.place_status = NULL;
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
        } else if (is_edit(s)) {
            bool wide = s->offset == offsetof(Config, lp_folders);
            w.rows[r][0] = make(L"STATIC", s->title, SS_LEFT | SS_CENTERIMAGE, x0, y, wide ? S(520) : title_w, S(26), 0);
            int ex = wide ? x0 : ctrl_x, ey = wide ? y + S(30) : y, ew = wide ? S(520) : S(260);
            if (is_font(s)) {
                HWND c = make(L"COMBOBOX", L"", CBS_DROPDOWN | CBS_SORT | CBS_AUTOHSCROLL | WS_TABSTOP | WS_VSCROLL,
                              ex, ey, ew, S(300), ID_CTRL0 + i);
                fill_fonts(c);
                w.rows[r][1] = c;
            } else {
                HWND c = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
                                         ex, ey, s->offset == offsetof(Config, weather_place) ? ew - S(70) : ew, S(26),
                                         w.wnd, (HMENU)(INT_PTR)(ID_CTRL0 + i), app.inst, NULL);
                SendMessageW(c, WM_SETFONT, (WPARAM)w.font, TRUE);
                w.rows[r][1] = c;
            }
            if (s->offset == offsetof(Config, weather_place)) {
                extra(make(L"BUTTON", L"Find", BS_PUSHBUTTON | WS_TABSTOP, ex + ew - S(64), ey, S(64), S(26), ID_FINDPLACE));
                y += S(30);
                w.place_status = extra(make(L"STATIC", L"Type a city and press Find, or enter latitude and longitude.",
                                            SS_LEFT, x0, y + S(4), S(520), S(22), 0));
            }
            if (wide) {
                y += S(30);
                extra(make(L"BUTTON", L"Add Folder\x2026", BS_PUSHBUTTON | WS_TABSTOP, x0, y + S(34), S(130), S(30), ID_ADDFOLDER));
                y += S(40);
            }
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
    if (group == GROUP_APPS) {
        extra(make(L"STATIC", L"The order of the apps kept in the dock. You can also drag icons in the dock itself.",
                   SS_LEFT, x0, y, S(520), S(40), 0));
        y += S(44);
        w.applist = extra(CreateWindowExW(WS_EX_CLIENTEDGE, L"LISTBOX", L"",
                                          WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_VSCROLL | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT,
                                          x0, y, S(360), S(330), w.wnd, (HMENU)(INT_PTR)ID_APPLIST, app.inst, NULL));
        SendMessageW(w.applist, WM_SETFONT, (WPARAM)w.font, TRUE);
        SendMessageW(w.applist, LB_SETITEMHEIGHT, 0, S(26));
        int bx = x0 + S(372);
        extra(make(L"BUTTON", L"Move Up", BS_PUSHBUTTON | WS_TABSTOP, bx, y, S(148), S(32), ID_APP_UP));
        extra(make(L"BUTTON", L"Move Down", BS_PUSHBUTTON | WS_TABSTOP, bx, y + S(40), S(148), S(32), ID_APP_DOWN));
        extra(make(L"BUTTON", L"Remove", BS_PUSHBUTTON | WS_TABSTOP, bx, y + S(80), S(148), S(32), ID_APP_DEL));
        extra(make(L"BUTTON", L"Add App\x2026", BS_PUSHBUTTON | WS_TABSTOP, bx, y + S(132), S(148), S(32), ID_APP_ADD));
        fill_apps(0);
    }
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

static void text_changed(int id, bool final)
{
    if (w.syncing) return;
    int i = id - ID_CTRL0;
    if (i < 0 || i >= kSettingCount || !is_edit(&kSettings[i])) return;
    const Setting *s = &kSettings[i];
    wchar_t buf[1024];
    GetWindowTextW(GetDlgItem(w.wnd, id), buf, 1024);
    Config cfg = app.cfg;
    if (s->type == SET_FLOAT) {
        if (!final) return;
        wchar_t *end = NULL;
        double v = wcstod(buf, &end);
        if (end == buf || v < s->lo || v > s->hi) { fill_controls(); return; }
        setting_put(&cfg, s, (float)v);
    } else {
        if (is_font(s) && _wcsicmp(buf, L"auto") && buf[0] && !ui_font_exists(buf)) return;   /* still typing */
        if (!wcscmp(buf, setting_text(&cfg, s))) return;
        setting_put_text(&cfg, s, buf);
    }
    app_set_config(&cfg);
    if (s->offset == offsetof(Config, lp_folders)) launchpad_refresh();
}

static void add_folder(void)
{
    BROWSEINFOW bi;
    memset(&bi, 0, sizeof bi);
    bi.hwndOwner = w.wnd;
    bi.lpszTitle = L"Choose a folder with apps for Launchpad";
    bi.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (!pidl) return;
    wchar_t dir[MAX_PATH];
    bool ok = SHGetPathFromIDListW(pidl, dir) != 0;
    CoTaskMemFree(pidl);
    if (!ok) return;
    Config cfg = app.cfg;
    size_t len = wcslen(cfg.lp_folders);
    if (len + wcslen(dir) + 2 >= sizeof cfg.lp_folders / sizeof cfg.lp_folders[0]) return;
    if (len) wcscat(cfg.lp_folders, L"|");
    wcscat(cfg.lp_folders, dir);
    app_set_config(&cfg);
    launchpad_refresh();
    fill_controls();
}

static void find_place(void)
{
    wchar_t q[96];
    for (int r = 0; r < w.nrows; r++)
        if (kSettings[w.row_setting[r]].offset == offsetof(Config, weather_place)) GetWindowTextW(w.rows[r][1], q, 96);
    if (!q[0]) return;
    places_search(q);
    w.geocoding = true;
    if (w.place_status) SetWindowTextW(w.place_status, L"Searching\x2026");
}

void settings_system_changed(void)
{
    if (!w.wnd || !w.geocoding) return;
    Place pl[8];
    bool loading = false;
    int n = places_get(pl, 8, &loading);
    if (loading) return;
    w.geocoding = false;
    wchar_t msg[256];
    if (n <= 0) {
        wcscpy(msg, L"No place was found with that name.");
    } else {
        Config cfg = app.cfg;
        wcsncpy(cfg.weather_place, pl[0].name, 95);
        cfg.weather_place[95] = 0;
        cfg.weather_lat = pl[0].lat;
        cfg.weather_lon = pl[0].lon;
        app_set_config(&cfg);
        swprintf(msg, 256, L"Using %ls, %ls (%.3f, %.3f).", pl[0].name, pl[0].detail, (double)pl[0].lat, (double)pl[0].lon);
        fill_controls();
    }
    if (w.place_status) SetWindowTextW(w.place_status, msg);
}

static void move_app(int dir)
{
    int sel = (int)SendMessageW(w.applist, LB_GETCURSEL, 0, 0);
    int to = sel + dir;
    if (sel < 0 || to < 0 || to >= app.napps) return;
    int entries[APP_MAX_ITEMS];
    for (int i = 0; i < app.napps; i++) entries[i] = app.apps[i].entry;
    int t = entries[sel];
    entries[sel] = entries[to];
    entries[to] = t;
    if (config_reorder(app.cfg_path, entries, app.napps)) app_reload();
    fill_apps(to);
}

static void remove_app(void)
{
    int sel = (int)SendMessageW(w.applist, LB_GETCURSEL, 0, 0);
    if (sel < 0 || sel >= app.napps || app.apps[sel].separator) return;
    if (config_unpin(app.cfg_path, app.apps[sel].path)) app_reload();
    fill_apps(sel);
}

static void add_app(void)
{
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW of;
    memset(&of, 0, sizeof of);
    of.lStructSize = sizeof of;
    of.hwndOwner = w.wnd;
    of.lpstrFilter = L"Apps and shortcuts\0*.exe;*.lnk\0All files\0*.*\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH;
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NODEREFERENCELINKS | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&of)) return;
    if (config_pin(app.cfg_path, file)) app_reload();
    fill_apps(app.napps - 1);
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
        } else if (id == ID_APP_UP) {
            move_app(-1);
        } else if (id == ID_APP_DOWN) {
            move_app(1);
        } else if (id == ID_APP_DEL) {
            remove_app();
        } else if (id == ID_APP_ADD) {
            add_app();
        } else if (id == ID_ADDFOLDER) {
            add_folder();
        } else if (id == ID_FINDPLACE) {
            find_place();
        } else if (id >= ID_CTRL0 && id < ID_CTRL0 + kSettingCount && is_edit(&kSettings[id - ID_CTRL0])) {
            if (is_font(&kSettings[id - ID_CTRL0]) && code == CBN_SELCHANGE) {
                /* the list's new text is not in the edit part yet */
                HWND c = (HWND)lp;
                int sel = (int)SendMessageW(c, CB_GETCURSEL, 0, 0);
                wchar_t face[64];
                if (sel >= 0 && SendMessageW(c, CB_GETLBTEXTLEN, (WPARAM)sel, 0) < 64) {
                    SendMessageW(c, CB_GETLBTEXT, (WPARAM)sel, (LPARAM)face);
                    SetWindowTextW(c, face);
                }
                text_changed(id, true);
            } else if (code == EN_CHANGE || code == CBN_EDITCHANGE) {
                text_changed(id, false);
            } else if (code == EN_KILLFOCUS || code == CBN_KILLFOCUS) {
                text_changed(id, true);
                fill_controls();
            }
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
