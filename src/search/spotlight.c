#include "spotlight.h"
#include "index.h"
#include "match_model.h"
#include "spotlight_layout.h"
#include "calculator.h"
#include "quicklook.h"
#include "system/system.h"
#include "shell/shell.h"
#include "app/app.h"
#include "core/platform.h"
#include "launchpad/launchpad.h"
#include "menubar/menubar.h"
#include "ui/popup.h"
#include "ui/menu.h"
#include "ui/clipboard_hist.h"
#include "ui/tools.h"
#include "ui/timer_panel.h"
#include "ui/disk_usage.h"
#include "ui/notice.h"
#include "core/calendar.h"
#include "dock/dock.h"
#include "settings/settings.h"
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#define MAX_APPS  8
#define MAX_FILES 8
#define MAX_RESULTS LP_FIND_MAX

enum { SP_MODE_ALL, SP_MODE_APPS, SP_MODE_FILES, SP_MODE_ACTIONS };
enum { SP_OPEN = 1, SP_PIN, SP_HIDE, SP_REVEAL, SP_ADMIN, SP_WINDOWS, SP_COPY, SP_PROPERTIES, SP_MORE };

typedef struct Row {
    bool    app, dir, action, answer, pinned, hidden, window, web;
    HWND    hwnd;
    wchar_t name[128];
    wchar_t path[300], artwork[MAX_PATH];
} Row;

static struct {
    bool     open, show_hidden, context_pending, grid_requested, searching_files, power_pending, dragging;
    RECT     power_at;
    float    press_x, press_y;
    POINT    context_at;
    Row      context_row;
    wchar_t  copied_path[300];
    DWORD    copied_sequence;
    unsigned home_icon_rows;
    bool row_position_logged;
    bool     browsing, look_pending;
    wchar_t  command[40], look_path[300], look_name[128];
    Popup   *p;
    wchar_t  query[128];
    wchar_t  asked[128];
    wchar_t  pressed_path[300], action_path[300];
    Row      rows[MAX_RESULTS];
    int      nrows, napps;
    SwitchWindow *win_cache;
    int      win_count;
    int      sel, mode, asked_mode, page, total_apps, action_focus;
    ULONGLONG file_query_after;
    bool     files_current;
    float    hover_x, hover_y;
    int      max_rows, home_columns, home_cap;
} S;

static bool match_action(const wchar_t *name, const wchar_t *query)
{
    if (!*query) return true;
    return search_match_tokens_w(name, query) > 0;
}

static bool is_command(const Row *r) { return !wcsncmp(r->path, L"dock://", 7); }

static void run_command(const wchar_t *command)
{
    if (!wcscmp(command, L"dock://lock")) LockWorkStation();
    else if (!wcscmp(command, L"dock://sleep")) power_suspend(false);
    else if (!wcscmp(command, L"dock://dark")) dark_mode_set(!dark_mode());
    else if (!wcscmp(command, L"dock://night")) night_shift_set(night_shift() > 0.f ? 0.f : 0.6f);
    else if (!wcscmp(command, L"dock://trash")) SHEmptyRecycleBinW(NULL, NULL, 0);
    else if (!wcscmp(command, L"dock://clipboard") || !wcscmp(command, L"dock://snippets")) {
        RECT mon = {0};
        POINT pt = {0};
        GetCursorPos(&pt);
        MONITORINFO mi = { .cbSize = sizeof mi };
        if (GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi)) mon = mi.rcWork;
        LONG cx = (mon.left + mon.right) / 2 + 170;
        RECT anchor = { cx, mon.top + 36, cx + 1, mon.top + 37 };
        if (!wcscmp(command, L"dock://snippets")) clipboard_hist_open_snippets(anchor);
        else clipboard_hist_open(anchor, NULL);
    }
    else if (!wcscmp(command, L"dock://picker")) tools_color_picker();
    else if (!wcscmp(command, L"dock://screenshot")) tools_screenshot(false);
    else if (!wcscmp(command, L"dock://screenshot-save")) tools_screenshot(true);
    else if (!wcscmp(command, L"dock://disk-usage")) disk_usage_open();
    else if (!wcsncmp(command, L"dock://focus:", 13)) {
        if (!wcscmp(command + 13, L"off") || !wcscmp(command + 13, L"0")) notice_focus_set(0);
        else { int mins = _wtoi(command + 13); if (mins > 0) notice_focus_set(mins); }
    }
    else if (!wcsncmp(command, L"dock://timer:", 13)) {
        int mins = _wtoi(command + 13);
        if (mins > 0) timer_panel_start_minutes(mins);
    }
    else if (!wcsncmp(command, L"dock://shutdown:", 16)) {
        if (!wcscmp(command + 16, L"cancel")) {
            ShellExecuteW(NULL, L"open", L"shutdown.exe", L"/a", NULL, SW_HIDE);
        } else {
            int mins = _wtoi(command + 16);
            if (mins > 0 && mins <= 1440) {
                wchar_t args[64];
                swprintf(args, ARRAYSIZE(args), L"/s /t %d", mins * 60);
                ShellExecuteW(NULL, L"open", L"shutdown.exe", args, NULL, SW_HIDE);
            }
        }
    }
    else if (!wcscmp(command, L"dock://restart")) app_restart();
}

static bool add_smart_query(int cap)
{
    if (!S.query[0] || (S.mode != SP_MODE_ALL && S.mode != SP_MODE_ACTIONS) || cap < 1) return false;
    wchar_t q[128];
    int n = 0;
    const wchar_t *p = S.query;
    while (*p && iswspace(*p)) p++;
    while (*p && n < 127) q[n++] = (wchar_t)towlower(*p++);
    while (n > 0 && iswspace(q[n - 1])) n--;
    q[n] = 0;
    if (!n) return false;

    wchar_t label[128] = L"", raw[300] = L"";
    bool is_cmd = false;

    if (!_wcsnicmp(q, L"focus ", 6)) {
        const wchar_t *arg = q + 6;
        while (*arg == L' ') arg++;
        if (!wcscmp(arg, L"off") || !wcscmp(arg, L"0")) {
            wcscpy(label, L"Turn Off Focus Mode");
            wcscpy(raw, L"dock://focus:off");
            is_cmd = true;
        } else {
            int mins = _wtoi(arg);
            if (mins >= 1 && mins <= 720) {
                swprintf(label, ARRAYSIZE(label), L"Start Focus for %d minutes", mins);
                swprintf(raw, ARRAYSIZE(raw), L"dock://focus:%d", mins);
                is_cmd = true;
            }
        }
    } else if (!_wcsnicmp(q, L"timer ", 6)) {
        int mins = _wtoi(q + 6);
        if (mins >= 1 && mins <= 600) {
            swprintf(label, ARRAYSIZE(label), L"Start Timer for %d minutes", mins);
            swprintf(raw, ARRAYSIZE(raw), L"dock://timer:%d", mins);
            is_cmd = true;
        }
    } else if (!_wcsnicmp(q, L"shutdown ", 9)) {
        const wchar_t *arg = q + 9;
        while (*arg == L' ') arg++;
        if (!wcscmp(arg, L"cancel") || !wcscmp(arg, L"abort") || !wcscmp(arg, L"off")) {
            wcscpy(label, L"Cancel Scheduled Shutdown");
            wcscpy(raw, L"dock://shutdown:cancel");
            is_cmd = true;
        } else {
            int mins = _wtoi(arg);
            if (mins >= 1 && mins <= 1440) {
                swprintf(label, ARRAYSIZE(label), L"Shut down in %d minutes", mins);
                swprintf(raw, ARRAYSIZE(raw), L"dock://shutdown:%d", mins);
                is_cmd = true;
            }
        }
    } else if (!wcscmp(q, L"today") || !wcscmp(q, L"now") || !wcscmp(q, L"jdate") || !wcscmp(q, L"shamsi") ||
               !_wcsnicmp(q, L"today+", 6) || !_wcsnicmp(q, L"today ", 6) || !_wcsnicmp(q, L"today-", 6)) {
        int offset_days = 0;
        if (q[5] == L'+' || q[5] == L'-') offset_days = _wtoi(q + 5);
        else if (q[5] == L' ') {
            const wchar_t *a = q + 6;
            while (*a == L' ') a++;
            if (*a == L'+' || *a == L'-') offset_days = _wtoi(a);
            else return false;
        }
        SYSTEMTIME st;
        GetLocalTime(&st);
        FILETIME ft;
        SystemTimeToFileTime(&st, &ft);
        ULARGE_INTEGER u = { .LowPart = ft.dwLowDateTime, .HighPart = ft.dwHighDateTime };
        LONGLONG delta = (LONGLONG)offset_days * 86400ll * 10000000ll;
        u.QuadPart = (ULONGLONG)((LONGLONG)u.QuadPart + delta);
        ft.dwLowDateTime = u.LowPart;
        ft.dwHighDateTime = u.HighPart;
        FileTimeToSystemTime(&ft, &st);
        CalDate g = { st.wYear, st.wMonth, st.wDay };
        CalDate j = solar_from_gregorian(g);
        swprintf(label, ARRAYSIZE(label), L"%04d/%02d/%02d  \x00B7  %04d-%02d-%02d",
                 j.year, j.month, j.day, g.year, g.month, g.day);
        swprintf(raw, ARRAYSIZE(raw), L"%04d/%02d/%02d", j.year, j.month, j.day);
    } else if (!_wcsnicmp(q, L"time ", 5)) {
        const wchar_t *city = q + 5;
        while (*city == L' ') city++;
        static const struct { const wchar_t *name, *shown; int offset_min; } zones[] = {
            { L"tehran", L"Tehran", 210 }, { L"iran", L"Tehran", 210 },
            { L"dubai", L"Dubai", 240 }, { L"istanbul", L"Istanbul", 180 },
            { L"london", L"London", 0 }, { L"utc", L"UTC", 0 }, { L"gmt", L"GMT", 0 },
            { L"paris", L"Paris", 60 }, { L"berlin", L"Berlin", 60 }, { L"amsterdam", L"Amsterdam", 60 },
            { L"tokyo", L"Tokyo", 540 }, { L"seoul", L"Seoul", 540 }, { L"beijing", L"Beijing", 480 },
            { L"sydney", L"Sydney", 600 }, { L"new york", L"New York", -300 }, { L"nyc", L"New York", -300 },
            { L"toronto", L"Toronto", -300 }, { L"chicago", L"Chicago", -360 },
            { L"la", L"Los Angeles", -480 }, { L"los angeles", L"Los Angeles", -480 },
        };
        int match = -1;
        for (size_t i = 0; i < ARRAYSIZE(zones); i++)
            if (!wcscmp(city, zones[i].name) || (wcslen(city) >= 3 && !_wcsnicmp(city, zones[i].name, wcslen(city)))) { match = (int)i; break; }
        if (match < 0) return false;
        SYSTEMTIME utc;
        GetSystemTime(&utc);
        FILETIME ft;
        SystemTimeToFileTime(&utc, &ft);
        ULARGE_INTEGER u = { .LowPart = ft.dwLowDateTime, .HighPart = ft.dwHighDateTime };
        u.QuadPart = (ULONGLONG)((LONGLONG)u.QuadPart + (LONGLONG)zones[match].offset_min * 60ll * 10000000ll);
        ft.dwLowDateTime = u.LowPart;
        ft.dwHighDateTime = u.HighPart;
        FileTimeToSystemTime(&ft, &utc);
        swprintf(label, ARRAYSIZE(label), L"%ls  \x00B7  %02u:%02u", zones[match].shown, utc.wHour, utc.wMinute);
        swprintf(raw, ARRAYSIZE(raw), L"%02u:%02u", utc.wHour, utc.wMinute);
    } else {
        return false;
    }

    if (S.nrows >= cap) S.nrows = cap - 1;
    memmove(S.rows + 1, S.rows, (size_t)S.nrows * sizeof *S.rows);
    S.nrows++;
    Row *r = &S.rows[0];
    memset(r, 0, sizeof *r);
    r->action = true;
    r->answer = !is_cmd;
    wcsncpy(r->name, label, ARRAYSIZE(r->name) - 1);
    wcsncpy(r->path, raw, ARRAYSIZE(r->path) - 1);
    return true;
}

static void add_answer(int cap)
{
    CalcAnswer answer;
    if (!S.query[0] || (S.mode != SP_MODE_ALL && S.mode != SP_MODE_ACTIONS) || cap < 1 ||
        !calculator_answer(S.query, &answer)) return;
    if (S.nrows >= cap) S.nrows = cap - 1;
    memmove(S.rows + 1, S.rows, (size_t)S.nrows * sizeof *S.rows);
    S.nrows++;
    Row *r = &S.rows[0];
    memset(r, 0, sizeof *r);
    r->action = r->answer = true;
    swprintf(r->name, ARRAYSIZE(r->name), answer.conversion ? L"%ls" : L"= %ls", answer.shown);
    wcscpy(r->path, answer.raw);
}

static bool browse_apps(void) { return !S.query[0] && (S.mode == SP_MODE_APPS || S.mode == SP_MODE_ALL); }
static bool home_view(void)
{
    return !S.query[0] && S.mode == SP_MODE_ALL;
}

static void select_scope(int mode)
{
    if (S.mode == mode) return;
    S.mode = mode;
    S.show_hidden = false;
    S.sel = S.page = 0;
    S.pressed_path[0] = 0;
    S.home_icon_rows = 0;
}

static int app_page_size(void)
{
    if (home_view() && !S.show_hidden) return S.home_cap;
    return S.max_rows < MAX_APPS ? S.max_rows : MAX_APPS;
}

static void refresh_rows(void)
{
    S.nrows = 0;
    AppHit apps[MAX_RESULTS];
    bool home = home_view() && !S.show_hidden;
    int app_cap = app_page_size();
    if (S.query[0] && S.mode == SP_MODE_ALL && app_cap > 4) app_cap = 4;
    int na = 0;
    if (S.mode == SP_MODE_ALL || S.mode == SP_MODE_APPS)
        na = launchpad_find(S.query, apps, app_cap, S.show_hidden, &S.page, &S.total_apps);
    for (int i = 0; i < na; i++) {
        Row *r = &S.rows[S.nrows++];
        memset(r, 0, sizeof *r);
        r->app = true;
        wcsncpy(r->name, apps[i].name, 127);
        wcscpy(r->path, apps[i].path);
        wcscpy(r->artwork, apps[i].artwork);
        r->pinned = apps[i].pinned;
        r->hidden = apps[i].hidden;
    }
    S.napps = S.nrows;
    static SearchHit hits[HIT_MAX];
    wchar_t for_q[128] = L"";
    bool files = S.query[0] && (S.mode == SP_MODE_ALL || S.mode == SP_MODE_FILES) && app.cfg.sr_enabled;
    int nh = files ? index_results(hits, HIT_MAX, for_q, 128) : 0;
    S.files_current = !files || !wcscmp(for_q, S.query);
    if (!S.files_current) nh = 0;
    int cap = home ? S.home_cap : S.max_rows;
    bool reserve_web = S.mode == SP_MODE_ALL && wcslen(S.query) >= 2 && cap >= 4;
    int list_cap = reserve_web ? cap - 1 : cap;
    if (S.nrows > list_cap) S.nrows = S.napps = list_cap;
    int win_reserved = 0;
    if (S.mode == SP_MODE_ALL && wcslen(S.query) >= 2 && S.win_cache) {
        for (int i = 0; i < S.win_count && win_reserved < 2; i++) {
            const SwitchWindow *sw = &S.win_cache[i];
            if (!IsWindow(sw->hwnd) || !IsWindowVisible(sw->hwnd)) continue;
            const wchar_t *exe = wcsrchr(sw->exe, L'\\');
            exe = exe ? exe + 1 : sw->exe;
            if (match_action(sw->title, S.query) || match_action(exe, S.query)) win_reserved++;
        }
    }
    int body_cap = list_cap - win_reserved;
    if (body_cap < 1) body_cap = 1;
    if (S.nrows > body_cap) S.nrows = S.napps = body_cap;
    if (S.mode == SP_MODE_ACTIONS || (S.mode == SP_MODE_ALL && S.query[0])) {
        static const struct { const wchar_t *name, *uri; } actions[] = {
            {L"Lock Screen", L"dock://lock"}, {L"Sleep", L"dock://sleep"},
            {L"Clipboard History", L"dock://clipboard"},
            {L"Snippets", L"dock://snippets"},
            {L"Color Picker", L"dock://picker"},
            {L"Screenshot Region", L"dock://screenshot"},
            {L"Save Screenshot to Desktop", L"dock://screenshot-save"},
            {L"Disk Space Analyzer", L"dock://disk-usage"},
            {L"Toggle Dark Mode", L"dock://dark"}, {L"Toggle Night Shift", L"dock://night"},
            {L"Empty Trash", L"dock://trash"}, {L"Restart Dock", L"dock://restart"},
            {L"Sound settings", L"ms-settings:sound"}, {L"Display settings", L"ms-settings:display"},
            {L"Network settings", L"ms-settings:network"}, {L"Bluetooth settings", L"ms-settings:bluetooth"},
            {L"Keyboard settings", L"ms-settings:keyboard"}, {L"Installed apps", L"ms-settings:appsfeatures"},
            {L"Date and time settings", L"ms-settings:dateandtime"}
        };
        int action_cap = S.mode == SP_MODE_ALL && S.nrows + 2 < body_cap ? S.nrows + 2 : body_cap;
        for (int i = 0; i < (int)ARRAYSIZE(actions) && S.nrows < action_cap; i++) {
            if (!match_action(actions[i].name, S.query)) continue;
            if (S.mode == SP_MODE_ALL && wcslen(S.query) < 3 && !wcsncmp(actions[i].uri, L"dock://", 7)) continue;
            Row *r = &S.rows[S.nrows++];
            memset(r, 0, sizeof *r);
            r->action = true;
            wcscpy(r->name, actions[i].name);
            wcscpy(r->path, actions[i].uri);
        }
    }
    int file_start = S.nrows;
    bool files_first = false;
    for (int priority = 1; priority >= 0 && S.nrows < body_cap; --priority) for (int i = 0; i < nh && S.nrows < body_cap; i++) {
        int policy = launchpad_result_policy(hits[i].path);
        bool pinned = (policy & LP_RESULT_PIN) != 0, hidden = (policy & LP_RESULT_HIDE) != 0;
        if (pinned != priority || (hidden && !S.show_hidden)) continue;
        bool dup = false;
        for (int k = 0; k < S.napps; k++)
            if (!_wcsicmp(S.rows[k].path, hits[i].path)) dup = true;
        if (dup) continue;
        if (S.nrows == file_start && S.napps && !apps[0].pinned &&
            ((apps[0].score == 1 && hits[i].executable_match) || (apps[0].score <= 2 && hits[i].score >= 30.0)))
            files_first = true;
        Row *r = &S.rows[S.nrows++];
        memset(r, 0, sizeof *r);
        r->dir = hits[i].dir;
        r->pinned = pinned;
        r->hidden = hidden;
        wcsncpy(r->name, hits[i].name, ARRAYSIZE(r->name) - 1);
        wcsncpy(r->path, hits[i].path, ARRAYSIZE(r->path) - 1);
    }
    if (files_first && file_start <= MAX_APPS) {
        Row initial[MAX_APPS];
        int files_count = S.nrows - file_start;
        memcpy(initial, S.rows, file_start * sizeof(Row));
        memmove(S.rows, S.rows + file_start, files_count * sizeof(Row));
        memcpy(S.rows + files_count, initial, file_start * sizeof(Row));
    }
    if (S.mode == SP_MODE_ALL && wcslen(S.query) >= 2 && S.win_cache) {
        int added_win = 0;
        for (int i = 0; i < S.win_count && added_win < 2 && S.nrows < list_cap; i++) {
            const SwitchWindow *sw = &S.win_cache[i];
            if (!IsWindow(sw->hwnd) || !IsWindowVisible(sw->hwnd)) continue;
            const wchar_t *exe = wcsrchr(sw->exe, L'\\');
            exe = exe ? exe + 1 : sw->exe;
            if (!match_action(sw->title, S.query) && !match_action(exe, S.query)) continue;
            Row *r = &S.rows[S.nrows++];
            memset(r, 0, sizeof *r);
            r->window = true;
            r->hwnd = sw->hwnd;
            wcsncpy(r->name, sw->title[0] ? sw->title : exe, ARRAYSIZE(r->name) - 1);
            wcsncpy(r->path, sw->exe, ARRAYSIZE(r->path) - 1);
            added_win++;
        }
    }
    add_answer(cap);
    if (!add_smart_query(cap) && (S.mode == SP_MODE_ALL || S.mode == SP_MODE_ACTIONS) && S.query[0]) {
        wchar_t strig[2][32], sexp[2][256];
        int sn = clipboard_snippets_match(S.query, strig, sexp, 2);
        for (int i = 0; i < sn && S.nrows < cap; i++) {
            Row *r = &S.rows[S.nrows++];
            memset(r, 0, sizeof *r);
            r->action = r->answer = true;
            swprintf(r->name, ARRAYSIZE(r->name), L"%ls  \x2192  %ls", strig[i], sexp[i]);
            wcsncpy(r->path, sexp[i], ARRAYSIZE(r->path) - 1);
        }
    }
    if (S.mode == SP_MODE_ALL && wcslen(S.query) >= 2 && S.nrows < cap) {
        Row *r = &S.rows[S.nrows++];
        memset(r, 0, sizeof *r);
        r->web = true;
        swprintf(r->name, ARRAYSIZE(r->name), L"Search web for \x201C%ls\x201D", S.query);
        wcsncpy(r->path, S.query, ARRAYSIZE(r->path) - 1);
    }
    if (S.sel >= S.nrows) S.sel = S.nrows - 1;
    if (S.sel < 0) S.sel = 0;
}

static void move_selection(int step)
{
    if (!step || !S.nrows) return;
    int total = browse_apps() ? S.total_apps : S.nrows;
    int page_size = browse_apps() ? app_page_size() : S.nrows;
    int next = (S.page * page_size + S.sel + step) % total;
    if (next < 0) next += total;
    if (next / page_size != S.page) {
        S.page = next / page_size;
        S.home_icon_rows = 0;
        S.pressed_path[0] = 0;
        refresh_rows();
    }
    S.sel = next % page_size;
}

static void move_app_page(int direction)
{
    if (!S.nrows) return;
    S.page += direction;
    S.home_icon_rows = 0;
    S.pressed_path[0] = 0;
    refresh_rows();
}

static const wchar_t *file_glyph(const Row *r)
{
    if (r->dir) return GL_FOLDER;
    const wchar_t *e = wcsrchr(r->name, L'.');
    if (!e) return GL_FILE;
    static const struct { const wchar_t *ext; const wchar_t *g; } map[] = {
        { L".png", GL_IMAGE }, { L".jpg", GL_IMAGE }, { L".jpeg", GL_IMAGE }, { L".gif", GL_IMAGE },
        { L".bmp", GL_IMAGE }, { L".webp", GL_IMAGE }, { L".heic", GL_IMAGE }, { L".svg", GL_IMAGE },
        { L".mp3", GL_MUSIC }, { L".flac", GL_MUSIC }, { L".wav", GL_MUSIC }, { L".m4a", GL_MUSIC }, { L".ogg", GL_MUSIC },
        { L".mp4", GL_VIDEO }, { L".mkv", GL_VIDEO }, { L".avi", GL_VIDEO }, { L".mov", GL_VIDEO }, { L".webm", GL_VIDEO },
        { L".pdf", GL_DOC }, { L".doc", GL_DOC }, { L".docx", GL_DOC }, { L".xls", GL_DOC }, { L".xlsx", GL_DOC },
        { L".ppt", GL_DOC }, { L".pptx", GL_DOC }, { L".txt", GL_DOC }, { L".md", GL_DOC }, { L".rtf", GL_DOC },
        { L".c", GL_CODE }, { L".h", GL_CODE }, { L".cpp", GL_CODE }, { L".py", GL_CODE }, { L".js", GL_CODE },
        { L".ts", GL_CODE }, { L".go", GL_CODE }, { L".rs", GL_CODE }, { L".json", GL_CODE }, { L".html", GL_CODE },
        { L".css", GL_CODE }, { L".java", GL_CODE }, { L".cs", GL_CODE }, { L".sh", GL_CODE }, { L".ps1", GL_CODE },
        { L".zip", GL_ARCHIVE }, { L".rar", GL_ARCHIVE }, { L".7z", GL_ARCHIVE }, { L".tar", GL_ARCHIVE }, { L".gz", GL_ARCHIVE },
        { L".exe", GL_APPWINDOW }, { L".lnk", GL_APPWINDOW }, { L".msi", GL_APPWINDOW },
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (!_wcsicmp(e, map[i].ext)) return map[i].g;
    return GL_FILE;
}

static const wchar_t *row_glyph(const Row *r)
{
    if (r->web) return GL_SEARCH;
    if (r->window) return GL_APPWINDOW;
    if (r->answer || is_command(r)) return GL_COMMAND;
    return r->action ? GL_SETTINGS : r->app ? GL_APPWINDOW : file_glyph(r);
}

static const wchar_t *row_kind(const Row *r)
{
    if (r->web) return L"Web Search";
    if (r->window) return L"Open Window";
    if (r->answer) return L"Calculator";
    if (is_command(r)) return L"Command";
    return r->action ? L"Windows Settings" : r->app ? L"Application" : r->dir ? L"Folder" : L"File";
}

static bool has_shell_icon(const Row *r)
{
    if (r->app) return true;
    const wchar_t *e = wcsrchr(r->name, L'.');
    return e && (!_wcsicmp(e, L".exe") || !_wcsicmp(e, L".lnk"));
}


static bool on_disk(const Row *r) { return !r->action && !r->window && !r->web && !is_shell_path(r->path); }

static bool can_preview(const Row *r) { return on_disk(r) && !r->app; }

static bool step_preview(int direction, wchar_t path[QUICKLOOK_PATH], wchar_t name[QUICKLOOK_NAME])
{
    int at = S.sel + direction;
    while (at >= 0 && at < S.nrows && !can_preview(&S.rows[at])) at += direction;
    if (at < 0 || at >= S.nrows) return false;
    S.sel = at;
    wcscpy(path, S.rows[at].path);
    wcscpy(name, S.rows[at].name);
    return true;
}

static void url_encode_query(const wchar_t *src, wchar_t *dst, int cap)
{
    char utf8[512];
    int n = WideCharToMultiByte(CP_UTF8, 0, src, -1, utf8, (int)sizeof utf8 - 1, NULL, NULL);
    if (n <= 0) { dst[0] = 0; return; }
    int out = 0;
    for (int i = 0; i < n && utf8[i] && out + 4 < cap; i++) {
        unsigned char c = (unsigned char)utf8[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '~') {
            dst[out++] = (wchar_t)c;
        } else if (c == ' ') {
            dst[out++] = L'+';
        } else {
            static const wchar_t hex[] = L"0123456789ABCDEF";
            dst[out++] = L'%';
            dst[out++] = hex[c >> 4];
            dst[out++] = hex[c & 15];
        }
    }
    dst[out] = 0;
}

static bool open_row(const Row *r, bool reveal)
{
    if (r->window) {
        if (IsWindow(r->hwnd)) apps_activate(r->hwnd);
        return true;
    }
    if (r->web) {
        wchar_t enc[640], url[700];
        url_encode_query(r->path, enc, ARRAYSIZE(enc));
        swprintf(url, ARRAYSIZE(url), L"https://www.google.com/search?q=%ls", enc);
        return open_uri(url);
    }
    if (r->answer) return clipboard_set_text(S.p ? S.p->hwnd : NULL, r->path);
    if (is_command(r)) {
        wcsncpy(S.command, r->path, ARRAYSIZE(S.command) - 1);
        return true;
    }
    if (reveal && on_disk(r)) return reveal_in_explorer(r->path);
    SHELLEXECUTEINFOW sei;
    memset(&sei, 0, sizeof sei);
    sei.cbSize = sizeof sei;
    sei.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_ASYNCOK;
    sei.lpVerb = r->dir ? L"explore" : NULL;
    sei.lpFile = r->path;
    sei.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&sei)) {
        if (r->app) launchpad_note_launch(r->path);
        trace("spotlight: opened %ls", r->name);
        return true;
    }
    trace("spotlight: could not open item (%lu)", GetLastError());
    return false;
}

static void result_option(Popup *p, const Row *r, int option)
{
    if (r->action || r->window || r->web || !launchpad_result_option(r->path, option)) {
        if (!r->action && !r->window && !r->web) MessageBoxW(p->hwnd, L"Search could not save the result option.", L"Search", MB_OK | MB_ICONERROR);
        return;
    }
    S.sel = 0;
    S.home_icon_rows = 0;
    p->dirty = true;
}

static void request_actions(Popup *p, const Row *r, POINT pt)
{
    if (!r) return;
    S.context_row = *r;
    S.context_at = pt;
    ClientToScreen(p->hwnd, &S.context_at);
    S.context_pending = p->dirty = true;
}

static void row_input(Popup *p, Ui *u, const Row *r, bool inside, bool reveal)
{
    if (!inside) return;
    if (u->context_click) {
        request_actions(p, r, (POINT){(LONG)u->mx, (LONG)u->my});
        u->again = true;
    }
    if (u->pressed && !u->consumed) wcscpy(S.pressed_path, r->path);
    if (u->released && !u->consumed) {
        u->consumed = true;
        if (spotlight_same_target(S.pressed_path, r->path) && open_row(r, reveal)) p->done = true;
    }
}

static void log_home_icon(const Row *r, int index, const Image *image)
{
    unsigned flag = 1u << index;
    if (!image || (S.home_icon_rows & flag) || !GetEnvironmentVariableW(L"DOCK_TRACE", NULL, 0)) return;
    trace("spotlight: home %s %ls native-icon", r->pinned ? "pinned" : "frequent", r->name);
    S.home_icon_rows |= flag;
}

static void draw_home_label(Ui *u, const wchar_t *name, float cx, float cy, float width, int weight)
{
    float s = u->s;
    int px = (int)lroundf(12.f*s);
    const wchar_t *split = NULL;
    if (ui_text_w(name, px, weight) > width) {
        const wchar_t *middle = name+wcslen(name)/2;
        const wchar_t *after = wcschr(middle, L' ');
        const wchar_t *before = middle;
        while (before > name && *before != L' ') before--;
        if (before > name) split = before;
        if (after && after[1] && (!split || after-middle < middle-split)) split = after;
    }
    if (!split) {
        ui_draw_text(u->c, name, cx, cy, px, weight, u->th.text, UI_CENTER, width);
        return;
    }
    wchar_t first[ARRAYSIZE(((Row *)0)->name)];
    size_t length = (size_t)(split-name);
    wmemcpy(first, name, length);
    first[length] = 0;
    ui_draw_text(u->c, first, cx, cy-5.f*s, px, weight, u->th.text, UI_CENTER, width);
    ui_draw_text(u->c, split+1, cx, cy+9.f*s, px, weight, u->th.text, UI_CENTER, width);
}

static void draw_home_grid(Popup *p, Ui *u, float y, bool moved, bool ctrl)
{
    float s = u->s, left = p->ox+12.f*s, top = p->oy+(y+SP_SECTION_DIP)*s;
    float cell = (p->w-24.f)*s/(float)S.home_columns, height = SP_TILE_DIP*s;
    if (!S.nrows) {
        ui_draw_text(u->c, L"No applications available", left, top, (int)lroundf(13.f*s),
                     FW_NORMAL, u->th.text2, UI_LEFT, (p->w-24.f)*s);
        return;
    }
    wchar_t title[64];
    swprintf(title, ARRAYSIZE(title), L"All apps   ·   %d", S.total_apps);
    int pages = (S.total_apps + S.home_cap - 1) / S.home_cap;
    if (pages > 1) {
        wchar_t page[32];
        swprintf(page, ARRAYSIZE(page), L"%d / %d", S.page + 1, pages);
        float right = left + (p->w-24.f)*s;
        int px = (int)lroundf(13.f*s);
        ui_draw_text(u->c, page, right-54.f*s, top-13.f*s, px, FW_MEDIUM, u->th.text2, UI_CENTER, 62.f*s);
        if (ui_link(u, 714, right-98.f*s, top-13.f*s, L"‹", px+5, UI_CENTER)) {
            move_app_page(-1);
            u->again = true;
        }
        if (ui_link(u, 715, right-10.f*s, top-13.f*s, L"›", px+5, UI_CENTER)) {
            move_app_page(1);
            u->again = true;
        }
    }
    ui_draw_text(u->c, title, left, p->oy+(y+9.f)*s,
                 (int)lroundf(12.f*s), FW_SEMIBOLD, u->th.text, UI_LEFT, 0.f);
    for (int i = 0; i < S.nrows; i++)
        if (ui_inside(u, left+(i%S.home_columns)*cell, top+(i/S.home_columns)*height, cell, height) && moved)
            S.sel = i;
    int budget = S.nrows;
    int target = -1, source = -1;
    if (S.dragging) {
        int col = (int)floorf((u->mx-left)/cell), row = (int)floorf((u->my-top)/height);
        col = col < 0 ? 0 : col >= S.home_columns ? S.home_columns-1 : col;
        target = (row < 0 ? 0 : row)*S.home_columns+col;
        if (target >= S.nrows) target = S.nrows-1;
    }
    for (int i = 0; i < S.nrows; i++) {
        const Row *r = &S.rows[i];
        float x = left+(i%S.home_columns)*cell, tile_y = top+(i/S.home_columns)*height;
        float cx = x+cell*.5f, size = fminf(44.f*s, cell-16.f*s);
        bool inside = ui_inside(u, x+2.f*s, tile_y, cell-4.f*s, height-4.f*s);
        if (S.dragging ? i == target : i == S.sel)
            canvas_rrect(u->c, x+2.f*s, tile_y, cell-4.f*s, height-4.f*s, UI_RADIUS_CARD*s,
                         u->th.tile_on, S.dragging ? u->th.accent : u->th.sep, 1.f*s);
        if (spotlight_same_target(S.pressed_path, r->path)) {
            source = i;
            if (u->down && !S.dragging && fabsf(u->mx-S.press_x)+fabsf(u->my-S.press_y) > 8.f*s) {
                S.dragging = true;
                u->again = true;
            }
        }
        const Image *image = launchpad_app_icon(r->path, r->artwork, size, &budget);
        log_home_icon(r, i, image);
        if (S.dragging && spotlight_same_target(S.pressed_path, r->path)) ;
        else if (image) canvas_image(u->c, image, cx-size*.5f, tile_y+31.f*s-size*.5f, size, 1.f, 1.f);
        else ui_draw_glyph(u->c, GL_APPWINDOW, cx, tile_y+31.f*s, (int)lroundf(24.f*s), u->th.accent);
        if (r->pinned && cell >= 56.f*s)
            ui_draw_glyph(u->c, GL_PIN, x+cell-14.f*s, tile_y+12.f*s, (int)lroundf(11.f*s), u->th.text2);
        draw_home_label(u, r->name, cx, tile_y+70.f*s, cell-10.f*s, i == S.sel ? FW_SEMIBOLD : FW_MEDIUM);
        if (!S.dragging) row_input(p, u, r, inside, ctrl);
    }
    if (!S.dragging) return;
    if (source >= 0) {
        float size = fminf(48.f*s, cell-12.f*s);
        const Image *image = launchpad_app_icon(S.rows[source].path, S.rows[source].artwork, size, &budget);
        if (image) canvas_image(u->c, image, u->mx-size*.5f, u->my-size*.5f, size, 1.f, 1.f);
        else ui_draw_glyph(u->c, GL_APPWINDOW, u->mx, u->my, (int)lroundf(24.f*s), u->th.accent);
    }
    if (!u->down) {
        if (source >= 0 && u->released && target != source &&
            launchpad_home_move(S.rows[source].path, S.page*S.home_cap+target)) {
            S.sel = 0;
            S.home_icon_rows = 0;
        }
        S.dragging = false;
        S.pressed_path[0] = 0;
        u->consumed = true;
        u->again = true;
    }
}

static void result_command(Popup *p, const Row *r, int choice, POINT pt)
{
    switch (choice) {
    case SP_OPEN:
    case SP_REVEAL:
        if (open_row(r, choice == SP_REVEAL)) p->done = true;
        break;
    case SP_PIN: result_option(p, r, LP_RESULT_PIN); break;
    case SP_HIDE: result_option(p, r, LP_RESULT_HIDE); break;
    case SP_COPY:
        if (clipboard_set_text(p->hwnd, r->path)) {
            wcscpy(S.copied_path, r->path);
            S.copied_sequence = GetClipboardSequenceNumber();
        }
        else MessageBoxW(p->hwnd, L"Could not copy the path.", L"Search", MB_OK | MB_ICONERROR);
        break;
    case SP_PROPERTIES:
        if (!SHObjectProperties(p->hwnd, SHOP_FILEPATH, r->path, NULL))
            MessageBoxW(p->hwnd, L"Properties are unavailable.", L"Search", MB_OK | MB_ICONINFORMATION);
        break;
    case SP_MORE: request_actions(p, r, pt); break;
    }
    p->dirty = true;
}

static void result_menu(Popup *p)
{
    S.context_pending = false;
    HMENU m = CreatePopupMenu();
    if (!m) return;
    Row *r = &S.context_row;
    Item target = {0};
    if (!r->action && !r->window && !r->web) {
        if (r->app) target.kind = ITEM_APP;
        wcsncpy(target.path, r->path, ARRAYSIZE(target.path) - 1);
        wcsncpy(target.label, r->name, ARRAYSIZE(target.label) - 1);
        if (r->app) item_resolve(&target);
    }
    AppendMenuW(m, MF_STRING, SP_OPEN, r->answer ? L"Copy result\tEnter" : r->window ? L"Switch to window\tEnter" : r->web ? L"Search web\tEnter" : L"Open\tEnter");
    if (spotlight_windows_options(r->action || r->window || r->web, target.path))
        AppendMenuW(m, MF_STRING, SP_WINDOWS, L"Windows options…");
    if (r->app && apps_can_run_as_admin(&target))
        AppendMenuW(m, MF_STRING, SP_ADMIN, L"Run as administrator");
    if (on_disk(r)) {
        AppendMenuW(m, MF_STRING, SP_REVEAL, L"Show in File Explorer\tCtrl+Enter");
        AppendMenuW(m, MF_STRING, SP_COPY, L"Copy path");
        AppendMenuW(m, MF_STRING, SP_PROPERTIES, L"Properties");
    }
    if (!r->action && !r->window && !r->web) {
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, SP_PIN, r->app ? (r->pinned ? L"Unpin from Launcher\tCtrl+P" : L"Pin in Launcher\tCtrl+P")
                                               : (r->pinned ? L"Unpin result\tCtrl+P" : L"Pin result\tCtrl+P"));
        AppendMenuW(m, MF_STRING, SP_HIDE, r->hidden ? L"Restore to Search" : L"Hide from Search");
    }
    POINT pt = S.context_at;
    RECT anchor = {pt.x, pt.y, pt.x + 1, pt.y + 1};
    trace("spotlight: action menu for %ls", r->name);
    int choice = menu_track_child(m, p, anchor);
    DestroyMenu(m);
    if (choice == SP_WINDOWS) {
        if (!apps_windows_menu(&target, p->hwnd, pt))
            MessageBoxW(p->hwnd, L"Windows does not provide a shortcut menu for this item.",
                        L"Search", MB_OK | MB_ICONINFORMATION);
    }
    else if (choice == SP_ADMIN && apps_run_as_admin(&target, p->hwnd)) {
        launchpad_note_launch(r->path);
        p->done = true;
    } else result_command(p, r, choice, pt);
    p->dirty = true;
}

static void file_time_text(FILETIME time, wchar_t text[48])
{
    FILETIME local;
    SYSTEMTIME date;
    if ((!time.dwLowDateTime && !time.dwHighDateTime) || !FileTimeToLocalFileTime(&time, &local) ||
        !FileTimeToSystemTime(&local, &date)) {
        wcscpy(text, L"—");
        return;
    }
    swprintf(text, 48, L"%04u-%02u-%02u   %02u:%02u:%02u", date.wYear, date.wMonth, date.wDay,
             date.wHour, date.wMinute, date.wSecond);
}

static int preview_commands(const Row *r, bool compact, int commands[6], const wchar_t *names[6])
{
    bool disk = on_disk(r);
    bool copied = !wcscmp(S.copied_path, r->path) && GetClipboardSequenceNumber() == S.copied_sequence;
    const wchar_t *copy = r->action ? copied ? L"Link copied" : L"Copy link" : copied ? L"Path copied" : L"Copy path";
    int n = 0;
    #define PUT(command, name) (commands[n] = (command), names[n++] = (name))
    if (r->answer) {
        PUT(SP_COPY, copied ? L"Copied" : L"Copy result");
        return n;
    }
    if (is_command(r)) {
        PUT(SP_OPEN, L"Run");
        return n;
    }
    if (r->window) {
        PUT(SP_OPEN, L"Switch to window");
        return n;
    }
    if (r->web) {
        PUT(SP_OPEN, L"Search web");
        return n;
    }
    PUT(SP_OPEN, L"Open");
    if (r->action) PUT(SP_COPY, copy);
    else if (compact) PUT(SP_MORE, L"Actions");
    else {
        if (disk) PUT(SP_REVEAL, L"Show in folder");
        else PUT(SP_WINDOWS, L"Windows options");
        PUT(SP_COPY, copy);
        if (disk) PUT(SP_PROPERTIES, L"Properties");
        else PUT(SP_HIDE, r->hidden ? L"Restore" : L"Hide");
        PUT(SP_PIN, r->pinned ? L"Unpin" : r->app ? L"Pin" : L"Pin result");
        PUT(SP_MORE, L"More actions");
    }
    #undef PUT
    return n;
}

static void file_preview(Popup *p, Ui *u, const Row *r, float x, float y, float w, float height, int *budget, bool *enter)
{
    float s = u->s;
    int px = (int)lroundf(12.f*s);
    float size = height >= 300.f ? 48.f*s : 32.f*s;
    float cy = y + size*.5f + 8.f*s;
    const Image *image = has_shell_icon(r) ? launchpad_app_icon(r->path, r->artwork, size, budget) : NULL;
    if (image) canvas_image(u->c, image, x, cy-size*.5f, size, 1.f, 1.f);
    else ui_draw_glyph(u->c, row_glyph(r), x+size*.5f, cy, (int)lroundf(size*.82f), u->th.accent);
    float tx = x+size+12.f*s;
    ui_draw_text(u->c, r->name, tx, cy-9.f*s, (int)lroundf(15.f*s), FW_SEMIBOLD, u->th.text, UI_LEFT, x+w-tx);
    const wchar_t *ext = wcsrchr(r->name, L'.');
    wchar_t kind[40] = L"File";
    if (r->app || r->action || r->dir) wcscpy(kind, row_kind(r));
    else if (ext && ext[1] && wcslen(ext) < 30) {
        swprintf(kind, ARRAYSIZE(kind), L"%ls file", ext+1);
        CharUpperBuffW(kind, (DWORD)wcslen(ext+1));
    }
    ui_draw_text(u->c, kind, tx, cy+11.f*s, px, FW_MEDIUM, u->th.text2, UI_LEFT, x+w-tx);
    wchar_t folder[MAX_PATH], bytes[64] = L"—", created[48] = L"—", modified[48] = L"—";
    bool disk = on_disk(r);
    if (disk) {
        wcscpy(folder, r->path);
        PathRemoveFileSpecW(folder);
    } else wcscpy(folder, r->answer ? L"Enter copies the result" : r->web ? L"Google Search" :
                          r->window ? L"Enter brings window to front" : is_command(r) ? L"Dock" :
                          r->action ? L"Windows Settings" : L"Windows applications");
    WIN32_FILE_ATTRIBUTE_DATA data;
    const wchar_t *access = L"Loading…";
    bool known = false;
    if (disk && r->app) {
        known = true;
        if (!GetFileAttributesExW(r->path, GetFileExInfoStandard, &data))
            data.dwFileAttributes = INVALID_FILE_ATTRIBUTES;
    } else if (disk) known = index_details(r->path, &data);
    if (known) {
        if (data.dwFileAttributes == INVALID_FILE_ATTRIBUTES) access = L"Unavailable";
        else {
            DWORD flags = data.dwFileAttributes;
            access = flags & FILE_ATTRIBUTE_READONLY ? L"Read-only" : flags & FILE_ATTRIBUTE_HIDDEN ? L"Hidden" :
                     flags & FILE_ATTRIBUTE_COMPRESSED ? L"Compressed" : flags & FILE_ATTRIBUTE_SYSTEM ? L"System" : L"Normal";
            if (!r->dir) {
                ULARGE_INTEGER length;
                length.HighPart = data.nFileSizeHigh;
                length.LowPart = data.nFileSizeLow;
                StrFormatByteSizeW((LONGLONG)length.QuadPart, bytes, ARRAYSIZE(bytes));
                if (length.QuadPart >= 1024) {
                    size_t n = wcslen(bytes);
                    swprintf(bytes+n, ARRAYSIZE(bytes)-n, L"  (%llu bytes)", (unsigned long long)length.QuadPart);
                }
            }
            file_time_text(data.ftCreationTime, created);
            file_time_text(data.ftLastWriteTime, modified);
        }
    }
    const wchar_t *labels[] = {L"Where", L"Size", L"Modified", L"Created", L"Attributes"};
    const wchar_t *values[] = {folder, bytes, modified, created, access};
    float top = cy + size*.5f + 12.f*s;
    int commands[6];
    const wchar_t *names[6];
    int total = preview_commands(r, height < 240.f, commands, names);
    int rows = (total+1)/2;
    float buttons = y + (height-rows*(UI_ROW+UI_GAP)-UI_GAP)*s;
    int count = !disk ? 1 : height >= 300.f ? 5 : height >= 225.f ? 4 : 1;
    float line = fminf((buttons-top-6.f*s)/count, 36.f*s);
    for (int i = 0; i < count; i++) {
        float center = top + (i+.5f)*line;
        ui_separator(u, x, top+i*line, w);
        ui_draw_text(u->c, labels[i], x, center, px, FW_MEDIUM, u->th.text2, UI_LEFT, 68.f*s);
        ui_draw_text(u->c, values[i], x+w, center, px, FW_MEDIUM, u->th.text, UI_RIGHT, w-74.f*s);
    }
    float bw = (w-8.f*s)*.5f;
    for (int i = 0; i < total; i++) {
        float bx = x+(i%2)*(bw+8.f*s), by = buttons+(i/2)*(UI_ROW+UI_GAP)*s;
        bool focused = i == S.action_focus;
        canvas_rrect(u->c, bx, by, bw, UI_ROW*s, UI_RADIUS_CONTROL*s, focused ? u->th.tile_on : u->th.tile,
                     focused ? u->th.accent : u->th.sep, s);
        if (u->pressed && ui_inside(u, bx, by, bw, UI_ROW*s)) wcscpy(S.pressed_path, r->path);
        bool clicked = ui_row(u, 730+i, bx, by, bw, UI_ROW*s, NULL, names[i], NULL, false, true, false);
        if ((clicked && spotlight_same_target(S.pressed_path, r->path)) || (focused && *enter)) {
            *enter = false;
            result_command(p, r, commands[i], (POINT){(LONG)bx, (LONG)(by+UI_ROW*s)});
            u->again = true;
        }
    }
}

static bool starts_section(int i)
{
    return i == 0 || S.rows[i].app != S.rows[i-1].app || S.rows[i].action != S.rows[i-1].action ||
           S.rows[i].answer != S.rows[i-1].answer || S.rows[i].window != S.rows[i-1].window ||
           S.rows[i].web != S.rows[i-1].web;
}

static void draw(Popup *p, Ui *u)
{
    Canvas *c = u->c;
    float s = u->s, ox = p->ox, oy = p->oy, W = p->w;

    bool enter = u->key == VK_RETURN;
    bool ctrl = u->key_control || (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (ctrl && u->key >= '0' && u->key <= '3') select_scope(u->key - '0');
    if (u->key == VK_TAB) {
        int step = (GetKeyState(VK_SHIFT) & 0x8000) ? 3 : 1;
        select_scope((S.mode + step) % 4);
    }
    for (int i = 0; i < u->nchars; i++) {
        wchar_t ch = u->chars[i];
        size_t n = wcslen(S.query);
        if (ch == 8) { if (n) S.query[n - 1] = 0; }
        else if (ch == 127) {
            while (n && S.query[n - 1] == L' ') S.query[--n] = 0;
            while (n && S.query[n - 1] != L' ') S.query[--n] = 0;
        }
        else if (ch == 13 || ch == 10) enter = true;
        else if (ch == 22) S.query[clipboard_append(NULL, S.query, (int)wcslen(S.query), 127)] = 0;
        else if (ch == 1) S.query[0] = 0;
        else if (ch >= 32 && n < 127) { S.query[n] = ch; S.query[n + 1] = 0; }
    }
    u->nchars = 0;
    bool look = ctrl && u->key == 'Y';
    size_t typed = wcslen(S.query);
    if (u->key == VK_SPACE && S.browsing && typed && S.query[typed - 1] == L' ' &&
        S.nrows && can_preview(&S.rows[S.sel])) {
        S.query[typed - 1] = 0;
        look = true;
    }
    if (!S.query[0] && S.asked[0]) select_scope(SP_MODE_ALL);
    if (wcscmp(S.query, S.asked) || S.asked_mode != S.mode) {
        if (S.asked_mode != S.mode) trace("spotlight: browse mode=%d", S.mode);
        S.asked_mode = S.mode;
        wcscpy(S.asked, S.query);
        S.row_position_logged = false;
        S.pressed_path[0] = 0;
        S.home_icon_rows = 0;
        S.sel = S.page = 0;
        S.action_focus = -1;
        S.browsing = false;
        bool files = S.query[0] && app.cfg.sr_enabled && (S.mode == SP_MODE_ALL || S.mode == SP_MODE_FILES);
        if (S.searching_files) index_query(L"");
        S.searching_files = false;
        S.file_query_after = files ? GetTickCount64() + (index_count(NULL) ? 50 : 0) : 0;
        if (files) p->tick_deadline = S.file_query_after;
    }
    if (S.file_query_after && GetTickCount64() >= S.file_query_after) {
        index_query(S.query);
        S.searching_files = true;
        S.file_query_after = 0;
    }
    p->tick_ms = S.file_query_after ? 50 : 0;
    bool empty = home_view();
    bool grid = empty && !S.show_hidden;
    refresh_rows();
    if (u->key == VK_UP || u->key == VK_DOWN) S.browsing = true;
    bool action_key = (ctrl && u->key == 'K') || u->key == VK_APPS ||
                      (u->key == VK_F10 && (GetKeyState(VK_SHIFT) & 0x8000));
    if (ctrl && u->key == 'P' && S.nrows && !S.rows[S.sel].action && !S.rows[S.sel].window && !S.rows[S.sel].web) result_option(p, &S.rows[S.sel], LP_RESULT_PIN);
    float results_height = S.max_rows*SP_ROW_DIP + 3.f*SP_SECTION_DIP;
    bool show_actions = S.query[0] && S.nrows && W >= 540.f && results_height >= 175.f;
    int dx = (u->key == VK_RIGHT) - (u->key == VK_LEFT);
    int dy = (u->key == VK_DOWN) - (u->key == VK_UP);
    bool in_actions = show_actions && S.action_focus >= 0 &&
                      spotlight_same_target(S.action_path, S.rows[S.sel].path);
    if (!in_actions && S.action_focus >= 0) {
        S.action_focus = -1;
        enter = false;
    }
    if (show_actions && (in_actions || dx > 0)) {
        int commands[6];
        const wchar_t *names[6];
        int total = preview_commands(&S.rows[S.sel], results_height < 240.f, commands, names);
        int focus = spotlight_action_move(S.action_focus, total, dx, dy);
        if (focus != S.action_focus) {
            S.action_focus = focus;
            if (focus >= 0) wcscpy(S.action_path, S.rows[S.sel].path);
            trace("spotlight: file actions focus=%d", focus);
        }
    }
    if (grid) {
        if (dx || dy) {
            int current = S.page*S.home_cap + S.sel;
            move_selection(spotlight_grid_move(current, S.total_apps, S.home_columns, dx, dy) - current);
        }
    } else if (!in_actions) {
        if (u->key == VK_DOWN) move_selection(1);
        if (u->key == VK_UP) move_selection(-1);
    }
    if (browse_apps()) {
        if (u->key == VK_NEXT || (!grid && u->key == VK_RIGHT) || u->wheel < -.5f) move_app_page(1);
        if (u->key == VK_PRIOR || (!grid && u->key == VK_LEFT) || u->wheel > .5f) move_app_page(-1);
    }

    float fy = oy, fh = SP_FIELD_DIP * s;
    Rgba lens = u->th.dark ? (Rgba){0.f, 0.f, 0.f, .19f} : (Rgba){1.f, 1.f, 1.f, .32f};
    Rgba rim = {1.f, 1.f, 1.f, u->th.dark ? .19f : .58f};
    canvas_rrect(c, ox+12.f*s, oy+10.f*s, (W-24.f)*s, fh-20.f*s, (fh-20.f*s)*.5f, lens, rim, s);
    ui_draw_glyph(c, GL_SEARCH, ox + 37.f * s, fy + fh * 0.5f, (int)lroundf(21.f * s), u->th.text2);
    float tx = ox + 60.f * s, avail = (W - 60.f - (S.query[0] ? 54.f : 22.f)) * s;
    if (S.query[0] && ui_round_button(u, 690, ox+(W-36.f)*s, fy+fh*.5f, 12.f*s, GL_CLOSE, false, true)) {
        S.query[0] = 0;
        S.sel = 0;
        u->again = true;
    }
    int px = (int)lroundf(20.f * s);
    float tw = 0.f;
    if (S.query[0]) {
        const wchar_t *t = S.query;
        if (ui_text_w(t, px, FW_NORMAL) > avail) {
            int lo = 0, hi = (int)wcslen(t);
            while (lo < hi) {
                int mid = (lo + hi) / 2;
                if (ui_text_w(t + mid, px, FW_NORMAL) > avail) lo = mid + 1; else hi = mid;
            }
            t += lo;
        }
        tw = ui_draw_text(c, t, tx, fy + fh * 0.5f, px, FW_NORMAL, u->th.text, UI_LEFT, avail);
    } else {
        ui_draw_text(c, L"Search apps, files, and actions", tx + 6.f*s, fy + fh * 0.5f, px, FW_NORMAL, u->th.text2, UI_LEFT, avail - 6.f*s);
    }
    if (tw + 3.f*s <= avail)
        canvas_fill_rect(c, tx + tw + 1.5f * s, fy + fh * 0.5f - 12.f * s, fmaxf(1.f, 1.5f * s), 24.f * s, u->th.accent);

    float y = SP_FIELD_DIP;
    bool filters = !empty && spotlight_filters(S.query[0] != 0, S.mode);
    static const wchar_t *const modes[] = {L"All", L"Apps", L"Files", L"Actions"};
    float chip = (W - 2.f*UI_INSET_ROW + UI_GAP_TIGHT) * 0.25f;
    int mode_px = (int)lroundf(13.f * s);
    bool shortcuts = (chip - 58.f) * s >= ui_text_w(L"Actions", mode_px, FW_NORMAL) +
                                          ui_text_w(L"Ctrl+3", mode_px, FW_NORMAL);
    UiTheme original = u->th;
    u->th.select = u->th.tile_on;
    u->th.on_select = u->th.text;
    for (int i = 0; filters && i < (int)ARRAYSIZE(modes); i++) {
        wchar_t key[16]; swprintf(key, ARRAYSIZE(key), L"Ctrl+%d", i);
        if (ui_row(u, 701+i, ox + (UI_INSET_ROW + chip*i)*s, oy + (y+4.f)*s, (chip-UI_GAP_TIGHT)*s, 28.f*s,
                   NULL, modes[i], shortcuts ? key : NULL, false, true, i == S.mode)) {
            select_scope(i);
            u->again = true;
        }
    }
    u->th = original;
    if (filters) y += SP_FILTER_DIP;
    if (S.nrows || grid) {
        if (!grid) ui_separator(u, ox + 12.f*s, oy + y*s, (W-24.f)*s);
        y += 6.f;
    }

    if (u->pressed) {
        S.pressed_path[0] = 0;
        S.press_x = u->mx;
        S.press_y = u->my;
        S.dragging = false;
    }
    bool moved = fabsf(u->my - S.hover_y) > 0.5f || fabsf(u->mx - S.hover_x) > 0.5f;
    S.hover_x = u->mx;
    S.hover_y = u->my;
    bool preview = S.query[0] && S.nrows && W >= 540.f;
    float list = preview ? floorf(W*.45f) : W;
    float start = y;
    int budget = MAX_RESULTS;
    if (grid) draw_home_grid(p, u, y, moved, ctrl);
    float row_top = y;
    for (int i = 0; !grid && moved && i < S.nrows; i++) {
        if (starts_section(i)) row_top += SP_SECTION_DIP;
        if (ui_inside(u, ox + 8.f*s, oy + row_top*s, (list - 16.f)*s, SP_ROW_DIP*s)) {
            S.sel = i;
            S.action_focus = -1;
        }
        row_top += SP_ROW_DIP;
    }
    for (int i = 0; !grid && i < S.nrows; i++) {
        const Row *r = &S.rows[i];
        if (starts_section(i)) {
            const wchar_t *head = r->answer ? L"Calculator" : r->web ? L"Web" : r->window ? L"Open Windows" : r->action ? L"Actions" : r->app ? (empty ? L"Removed apps" : L"Applications") : L"Files and Folders";
            ui_draw_text(c, head, ox + UI_INSET_TEXT * s, oy + (y + 12.f) * s, (int)lroundf(11.f * s), FW_SEMIBOLD, u->th.text2, UI_LEFT, 0.f);
            y += SP_SECTION_DIP;
        }
        float rx = ox + 8.f * s, ry = oy + y * s, rw = (list - 16.f) * s, rh = SP_ROW_DIP * s;
        if (i == 0 && S.query[0] && !S.row_position_logged &&
            GetEnvironmentVariableW(L"DOCK_TRACE", NULL, 0)) {
            POINT center = {(LONG)(rx + rw*0.25f), (LONG)(ry + rh*0.5f)};
            ClientToScreen(p->hwnd, &center);
            trace("spotlight: first result %ls at %ld %ld", r->name, center.x, center.y);
            S.row_position_logged = true;
        }
        bool inside = ui_inside(u, rx, ry, rw, rh);
        bool sel = i == S.sel;
        if (sel) {
            canvas_rrect(c, rx, ry + 1.f*s, rw, rh - 2.f*s, UI_RADIUS_CARD*s, u->th.tile_on, rim, s);
        }
        Rgba t1 = u->th.text;
        Rgba t2 = sel ? t1 : u->th.text2;
        float isz = 28.f * s, icx = rx + 12.f * s + isz * 0.5f, icy = ry + rh * 0.5f;
        const Image *im = NULL;
        if (r->window) {
            const wchar_t *lbl = NULL;
            const IconMips *shared = dock_window_art(r->hwnd, &lbl);
            if (shared) im = icon_pick(shared, isz);
        } else if (has_shell_icon(r)) {
            im = launchpad_app_icon(r->path, r->artwork, isz, &budget);
        }
        if (im) canvas_image(c, im, icx - isz * 0.5f, icy - isz * 0.5f, isz, 1.f, 1.f);
        else ui_draw_glyph(c, row_glyph(r), icx, icy, (int)lroundf(20.f * s), sel ? t1 : u->th.accent);
        float nx = rx + 12.f * s + isz + 12.f * s;
        bool show_type = list >= 440.f && (!empty || r->hidden);
        float name_limit = spotlight_result_name_width(list, show_type)*s;
        float nw = ui_draw_text(c, r->name, nx, icy, (int)lroundf(14.f*s), sel ? FW_SEMIBOLD : FW_MEDIUM,
                                t1, UI_LEFT, name_limit);
        wchar_t where[MAX_PATH];
        if (r->hidden) wcscpy(where, L"Removed from Search");
        else if (r->pinned) wcscpy(where, L"Pinned");
        else if (on_disk(r) && !r->app) {
            wchar_t parent[64];
            search_parent_label(r->path, parent);
            wcscpy(where, parent[0] ? parent : row_kind(r));
        } else wcscpy(where, row_kind(r));
        float room = rx + rw - 12.f*s - (nx + nw + 18.f*s);
        if (show_type && room > 40.f*s)
            ui_draw_text(c, where, rx + rw - 12.f*s, icy, (int)lroundf(11.f*s), FW_NORMAL, t2, UI_RIGHT, room);
        row_input(p, u, r, inside, ctrl);
        y += SP_ROW_DIP;
    }

    if (preview) {
        const Row *r = &S.rows[S.sel];
        float height = results_height;
        y = fmaxf(y, start+height);
        float x = ox+list*s, cy = oy+(start+(y-start)*.5f)*s;
        float width = (W-list-32.f)*s, cx = x+(W-list)*.5f*s;
        canvas_fill_rect(c, x, oy+start*s, 1.f, (y-start)*s, u->th.sep);
        if (height >= 175.f) {
            file_preview(p, u, r, x+16.f*s, oy+start*s, width, height, &budget, &enter);
        } else {
            float size = fminf(96.f, height*.35f)*s;
            float center = cy-46.f*s;
            if (height >= 155.f) {
                const Image *icon = has_shell_icon(r) ? launchpad_app_icon(r->path, r->artwork, size, &budget) : NULL;
                if (icon) canvas_image(c, icon, cx-size*.5f, center-size*.5f, size, 1.f, 1.f);
                else ui_draw_glyph(c, row_glyph(r), cx, center, (int)size, u->th.accent);
                cy += size*.5f;
            }
            ui_draw_text(c, r->name, cx, cy-22.f*s, (int)lroundf(16.f*s), FW_SEMIBOLD, u->th.text, UI_CENTER, width);
            const wchar_t *kind = row_kind(r);
            ui_draw_text(c, kind, cx, cy+2.f*s, (int)lroundf(13.f*s), FW_MEDIUM, u->th.text2, UI_CENTER, width);
            wchar_t location[ARRAYSIZE(r->path)];
            wcscpy(location, r->path);
            if (!_wcsnicmp(location, L"shell:AppsFolder\\", 17)) wcscpy(location, L"Windows applications");
            int detail_px = (int)lroundf(12.f*s);
            if (height > 180.f && ui_text_w(location, detail_px, FW_NORMAL) > width) {
                wchar_t *split = wcsrchr(location, L'\\');
                if (split && split[1]) {
                    *split = 0;
                    ui_draw_text(c, split+1, cx, cy+45.f*s, detail_px, FW_MEDIUM, u->th.text, UI_CENTER, width);
                }
            }
            ui_draw_text(c, location, cx, cy+26.f*s, detail_px, FW_NORMAL, u->th.text2, UI_CENTER, width);
        }
    }
    if (!S.nrows && filters) {
        const wchar_t *message = !S.files_current ? L"Searching…" :
                                  S.mode == SP_MODE_FILES && !app.cfg.sr_enabled ? L"File search is off" :
                                  browse_apps() ? L"No applications available" :
                                  !S.query[0] ? L"Type a file name" : L"No results";
        ui_draw_text(c, message, ox + W*0.5f*s, oy + (y+20.f)*s,
                     (int)lroundf(13.f*s), FW_MEDIUM, u->th.text2, UI_CENTER, (W-32.f)*s);
        y += 40.f;
    }
    if (empty && S.show_hidden && !S.nrows) {
        ui_draw_text(c, L"No removed apps", ox + W*0.5f*s, oy + (y+16.f)*s,
                     (int)lroundf(13.f*s), FW_MEDIUM, u->th.text2, UI_CENTER, (W-28.f)*s);
        y += 32.f;
    }
    if (S.nrows) y += 6.f;
    if (filters && S.asked[0]) y = SP_FIELD_DIP + SP_FILTER_DIP + results_height + 12.f;
    if (grid) y = spotlight_home_height(S.home_cap/S.home_columns) - SP_FOOTER_DIP;
    ui_separator(u, ox + 12.f*s, oy + y*s, (W-24.f)*s);
    if (empty) {
        int footer_px = (int)lroundf(11.f*s);
        if (ui_link(u, 711, ox+UI_INSET_ROW*s, oy+(y+20.f)*s, L"App list", footer_px, UI_LEFT)) {
            select_scope(SP_MODE_APPS);
            u->again = true;
        }
        if (ui_link(u, 710, ox+72.f*s, oy+(y+20.f)*s,
                    S.show_hidden ? L"Hide removed" : L"Show removed", footer_px, UI_LEFT)) {
            S.page = 0;
            S.show_hidden = !S.show_hidden;
            S.sel = 0;
            S.home_icon_rows = 0;
            u->again = true;
        }
    } else if (S.mode == SP_MODE_APPS) {
        if (ui_row(u, 712, ox + UI_INSET_ROW*s, oy + (y+6.f)*s, 98.f*s, UI_ROW*s,
                   NULL, L"App grid", NULL, false, true, false))
            S.grid_requested = p->done = true;
        if (browse_apps() && S.total_apps > app_page_size() && W >= 450.f) {
            wchar_t count[40];
            swprintf(count, ARRAYSIZE(count), L"%d of %d", S.page * app_page_size() + S.sel + 1, S.total_apps);
            ui_draw_text(c, count, ox + 150.f*s, oy + (y+20.f)*s, (int)lroundf(11.f*s),
                         FW_NORMAL, u->th.text2, UI_LEFT, 0.f);
        }
    } else if (!S.nrows) {
        ui_draw_text(c, L"Esc Close", ox + UI_INSET_TEXT*s, oy + (y+20.f)*s, (int)lroundf(11.f*s),
                     FW_NORMAL, u->th.text2, UI_LEFT, (W-2.f*UI_INSET_TEXT)*s);
    }
    if (ctrl && u->key == 'G' && (empty || S.mode == SP_MODE_APPS))
        S.grid_requested = p->done = true;
    if (menubar_power_button(p, u, ox+(W-UI_INSET_CARD-84.f)*s, oy+(y+5.f)*s, &S.power_at))
        S.power_pending = u->again = true;
    if (S.nrows) {
        const wchar_t *actions = L"Actions  Ctrl+K";
        int footer_px = (int)lroundf(11.f*s);
        float action_right = ox + (W-104.f)*s;
        float action_left = action_right - ui_text_w(actions, footer_px, FW_MEDIUM) - 2.f*UI_GAP*s;
        if (W >= (empty ? 504.f : 382.f))
            ui_draw_text(c, S.action_focus >= 0 ? L"Enter to run" : S.rows[S.sel].answer ? L"Enter to copy" :
                             S.browsing && can_preview(&S.rows[S.sel]) ? L"Space to preview" :
                             L"Enter to open", action_left - 10.f*s, oy + (y+20.f)*s, footer_px,
                         FW_NORMAL, u->th.text2, UI_RIGHT, 105.f*s);
        bool tapped = ui_link(u, 713, action_right, oy + (y+20.f)*s, actions, footer_px, UI_RIGHT);
        if (!S.context_pending && (action_key || tapped)) {
            request_actions(p, &S.rows[S.sel], (POINT){(LONG)action_left, (LONG)(oy+y*s)});
            u->again = true;
        }
    }
    y += SP_FOOTER_DIP;
    p->h = y;
    if (look && S.nrows && can_preview(&S.rows[S.sel])) {
        wcscpy(S.look_path, S.rows[S.sel].path);
        wcscpy(S.look_name, S.rows[S.sel].name);
        S.look_pending = u->again = true;
    }

    if (u->released) S.pressed_path[0] = 0;
    if (enter && S.nrows && !p->done && !S.context_pending) {
        if (open_row(&S.rows[S.sel], ctrl)) p->done = true;
    }
    u->key = 0;
    u->wheel = 0.f;
}


bool spotlight_open(void) { return S.open; }

static void show_launcher(void)
{
    if (S.open) {
        if (S.p) S.p->done = true;
        popup_invalidate();
        return;
    }
    S.open = true;
    S.copied_path[0] = 0;
    S.show_hidden = S.context_pending = S.grid_requested = S.searching_files = S.power_pending = S.dragging = false;
    S.browsing = S.look_pending = false;
    S.command[0] = 0;
    S.file_query_after = 0;
    S.home_icon_rows = 0;
    free(S.win_cache);
    S.win_cache = calloc(64, sizeof *S.win_cache);
    S.win_count = S.win_cache ? apps_switch_windows(S.win_cache, 64, NULL, settings_hwnd()) : 0;
    static ULONGLONG last_refresh;
    ULONGLONG now = GetTickCount64();
    if (!last_refresh || now - last_refresh >= 15000 || launchpad_folders_changed()) {
        launchpad_refresh();
        last_refresh = now;
    }
    memset(S.query, 0, sizeof S.query);
    memset(S.asked, 0, sizeof S.asked);
    S.pressed_path[0] = 0;
    S.nrows = S.napps = S.sel = S.page = S.total_apps = 0;
    S.action_focus = -1;
    S.mode = S.asked_mode = SP_MODE_ALL;
    S.hover_x = S.hover_y = -1e9f;
    POINT pt;
    GetCursorPos(&pt);
    HMONITOR hm = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(hm, &mi);
    float s = (float)win_dpi(NULL) / 96.f;
    float width = spotlight_width((float)(mi.rcWork.right - mi.rcWork.left) / s, app.cfg.lp_width);
    int bw = (int)lroundf(width * s);
    int cx = (mi.rcMonitor.left + mi.rcMonitor.right) / 2;
    int top = mi.rcMonitor.top + (mi.rcMonitor.bottom - mi.rcMonitor.top) * 22 / 100;
    float height = (float)(mi.rcWork.bottom - top) / s;
    S.max_rows = spotlight_row_cap(height - SP_SECTION_DIP);
    if (S.max_rows > MAX_FILES) S.max_rows = MAX_FILES;
    S.home_columns = spotlight_home_columns(width);
    S.home_cap = S.home_columns * spotlight_home_rows(fminf(height - 6.f, app.cfg.lp_height), S.home_columns, MAX_RESULTS);
    Popup p;
    memset(&p, 0, sizeof p);
    p.draw = draw;
    p.first_glass = p.separate_context_click = true;
    p.ordered_keys = true;
    p.place = POP_BELOW;
    p.anchor.left = cx - bw / 2;
    p.anchor.right = p.anchor.left + 1;
    p.anchor.bottom = top - (int)lroundf(5.f * s);
    p.anchor.top = p.anchor.bottom - 1;
    p.w = width;
    p.h = spotlight_home_height(S.home_cap/S.home_columns);
    p.radius = UI_RADIUS_PANEL;

    S.p = &p;
    if (popup_open(&p)) {
        SetWindowTextW(p.hwnd, L"Dock Launcher");
        trace("launcher: opened mode=%d", S.mode);
        while (popup_step(&p)) {
            if (S.context_pending) result_menu(&p);
            if (S.look_pending) {
                S.look_pending = false;
                quicklook_run(&p.anchor, S.look_path, S.look_name, step_preview);
                p.dirty = true;
            }
            if (S.power_pending) {
                S.power_pending = false;
                menubar_power_menu(&p, S.power_at);
                p.dirty = true;
            }
        }
        popup_close(&p);
    }
    if (S.searching_files) index_query(L"");
    free(S.win_cache);
    S.win_cache = NULL;
    S.win_count = 0;
    S.p = NULL;
    S.open = false;
    if (S.command[0]) run_command(S.command);
    if (S.grid_requested) launchpad_grid();
    else app_schedule_idle_release();
    app_wake();
}

void spotlight_toggle(void) { show_launcher(); }

void spotlight_apps(void)
{
    if (app.cfg.launchpad_floating) show_launcher();
    else if (S.open) {
        S.grid_requested = true;
        show_launcher();
    } else launchpad_grid();
}
