#include "layouts.h"
#include "window_layout.h"
#include "core/platform.h"
#include "shell/shell.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum { SECTION_CAP = 32 * 1024 };

static const wchar_t *layouts_path(void)
{
    static wchar_t path[PATH_CAP];
    if (!path[0]) app_data_path(L"layouts.ini", path);
    return path;
}

static void section_name(int slot, wchar_t out[16]) { swprintf(out, 16, L"Layout%d", slot + 1); }

static int visible_windows(SavedWindow out[SAVED_WINDOWS], HWND handles[SAVED_WINDOWS], HWND settings)
{
    SwitchWindow *found = calloc(SAVED_WINDOWS, sizeof *found);
    if (!found) return 0;
    int n = apps_switch_windows(found, SAVED_WINDOWS, NULL, settings);
    for (int i = 0; i < n; i++) {
        HWND window = found[i].hwnd;
        WINDOWPLACEMENT placement = { .length = sizeof placement };
        SavedWindow *saved = &out[i];
        GetWindowPlacement(window, &placement);
        saved->state = IsIconic(window) ? SAVED_MINIMIZED : IsZoomed(window) ? SAVED_MAXIMIZED : SAVED_NORMAL;
        saved->bounds = saved->state == SAVED_MINIMIZED ? placement.rcNormalPosition : apps_visible_bounds(window);
        saved->title = saved_title(found[i].title);
        wcscpy(saved->exe, found[i].exe);
        handles[i] = window;
    }
    free(found);
    return n;
}

static ULONGLONG saved_when(int slot)
{
    wchar_t section[16], text[32];
    section_name(slot, section);
    GetPrivateProfileStringW(section, L"saved", L"0", text, ARRAYSIZE(text), layouts_path());
    return _wcstoui64(text, NULL, 10);
}

bool layouts_save(HWND settings)
{
    SavedWindow *windows = calloc(SAVED_WINDOWS, sizeof *windows);
    wchar_t *text = calloc(SECTION_CAP, sizeof *text), section[16];
    HWND handles[SAVED_WINDOWS];
    int n = windows && text ? visible_windows(windows, handles, settings) : 0, slot = 0;
    if (n) {
        ULONGLONG oldest = saved_when(0);
        for (int i = 1; i < LAYOUTS_MAX; i++) {
            ULONGLONG when = saved_when(i);
            if (when < oldest) {
                oldest = when;
                slot = i;
            }
        }
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        size_t used = (size_t)swprintf(text, SECTION_CAP, L"saved=%llu", ((ULONGLONG)now.dwHighDateTime << 32) | now.dwLowDateTime) + 1;
        used += (size_t)swprintf(text + used, SECTION_CAP - used, L"windows=%d", n) + 1;
        for (int i = 0; i < n && used + SAVED_LINE + 8 < SECTION_CAP; i++) {
            wchar_t line[SAVED_LINE];
            saved_window_write(&windows[i], line);
            used += (size_t)swprintf(text + used, SECTION_CAP - used, L"w%d=%ls", i, line) + 1;
        }
        section_name(slot, section);
        n = WritePrivateProfileSectionW(section, text, layouts_path()) ? n : 0;
    }
    trace("layouts: saved %d windows in slot %d", n, slot);
    free(windows);
    free(text);
    return n > 0;
}

int layouts_list(wchar_t label[LAYOUTS_MAX][LAYOUT_LABEL], int slot[LAYOUTS_MAX])
{
    ULONGLONG when[LAYOUTS_MAX];
    int n = 0;
    for (int i = 0; i < LAYOUTS_MAX; i++) {
        ULONGLONG saved = saved_when(i);
        if (!saved) continue;
        int at = n++;
        for (; at > 0 && when[at - 1] < saved; at--) {
            when[at] = when[at - 1];
            slot[at] = slot[at - 1];
        }
        when[at] = saved;
        slot[at] = i;
    }
    for (int i = 0; i < n; i++) {
        wchar_t section[16], date[32] = L"", clock[32] = L"";
        FILETIME utc = { (DWORD)when[i], (DWORD)(when[i] >> 32) };
        SYSTEMTIME universal, local;
        section_name(slot[i], section);
        int count = (int)GetPrivateProfileIntW(section, L"windows", 0, layouts_path());
        FileTimeToSystemTime(&utc, &universal);
        SystemTimeToTzSpecificLocalTime(NULL, &universal, &local);
        GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, &local, L"d MMM", date, ARRAYSIZE(date), NULL);
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, TIME_NOSECONDS, &local, NULL, clock, ARRAYSIZE(clock));
        swprintf(label[i], LAYOUT_LABEL, count == 1 ? L"%ls, %ls\t%d window" : L"%ls, %ls\t%d windows", date, clock, count);
    }
    return n;
}

static void restore_window(HWND window, const SavedWindow *saved)
{
    if (saved->state == SAVED_MINIMIZED) {
        if (!IsIconic(window)) apps_minimize(window);
        return;
    }
    RECT bounds = saved->bounds;
    MONITORINFO info = { .cbSize = sizeof info };
    HMONITOR target = MonitorFromRect(&bounds, MONITOR_DEFAULTTONEAREST);
    if (!GetMonitorInfoW(target, &info)) return;
    if (!MonitorFromRect(&bounds, MONITOR_DEFAULTTONULL))
        bounds = window_layout_rect(LAYOUT_CENTER, info.rcWork, bounds);
    if (saved->state == SAVED_NORMAL) {
        apps_place(window, bounds);
        return;
    }
    if (IsZoomed(window) && MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST) == target) return;
    apps_place(window, window_layout_rect(LAYOUT_CENTER, info.rcWork, apps_visible_bounds(window)));
    ShowWindowAsync(window, SW_MAXIMIZE);
}

void layouts_restore(int slot, HWND settings)
{
    SavedWindow *saved = calloc(SAVED_WINDOWS, sizeof *saved), *open = calloc(SAVED_WINDOWS, sizeof *open);
    wchar_t *text = calloc(SECTION_CAP, sizeof *text), section[16];
    HWND handles[SAVED_WINDOWS];
    int pair[SAVED_WINDOWS], n = 0, moved = 0;
    if (saved && open && text) {
        section_name(slot, section);
        GetPrivateProfileSectionW(section, text, SECTION_CAP, layouts_path());
        for (const wchar_t *line = text; *line && n < SAVED_WINDOWS; line += wcslen(line) + 1) {
            const wchar_t *value = wcschr(line, L'=');
            if (line[0] == L'w' && line[1] >= L'0' && line[1] <= L'9' && value) n += saved_window_read(value + 1, &saved[n]);
        }
        int now = visible_windows(open, handles, settings);
        saved_windows_pair(saved, n, open, now, pair);
        for (int i = n - 1; i >= 0; i--) {
            if (pair[i] < 0) continue;
            restore_window(handles[pair[i]], &saved[i]);
            moved++;
        }
    }
    trace("layouts: restored %d of %d windows", moved, n);
    free(saved);
    free(open);
    free(text);
}

void layouts_forget(void) { DeleteFileW(layouts_path()); }

static struct {
    HWND win;
    RECT bounds;
    bool zoomed;
    bool valid;
} tile_undo;

void layouts_tile_active(int layout)
{
    HWND fg = GetForegroundWindow();
    if (!fg || !IsWindow(fg) || window_is_desktop(fg) || window_is_taskbar(fg)) return;
    HMONITOR mon = MonitorFromWindow(fg, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info = { .cbSize = sizeof info };
    if (!GetMonitorInfoW(mon, &info)) return;
    RECT cur = apps_visible_bounds(fg);
    if (!tile_undo.valid || tile_undo.win != fg) {
        tile_undo.win = fg;
        tile_undo.bounds = cur;
        tile_undo.zoomed = IsZoomed(fg) != 0;
        tile_undo.valid = true;
    }
    if (layout == LAYOUT_FILL) {
        ShowWindowAsync(fg, SW_MAXIMIZE);
        return;
    }
    if (IsZoomed(fg)) ShowWindow(fg, SW_RESTORE);
    RECT target = window_layout_rect(layout, info.rcWork, cur);
    apps_place(fg, target);
}

void layouts_restore_active(void)
{
    HWND fg = GetForegroundWindow();
    if (!tile_undo.valid || !IsWindow(tile_undo.win) || (fg && fg != tile_undo.win)) return;
    HWND win = tile_undo.win;
    RECT prev = tile_undo.bounds;
    bool zoomed = tile_undo.zoomed;
    tile_undo.valid = false;
    if (zoomed) ShowWindowAsync(win, SW_MAXIMIZE);
    else {
        if (IsZoomed(win)) ShowWindow(win, SW_RESTORE);
        apps_place(win, prev);
    }
}
