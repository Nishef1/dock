#include "platform.h"
#include "motion.h"
#include <dwmapi.h>
#include <shlobj.h>
#include <shellapi.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <stdio.h>
#include <stdarg.h>

HWND win_overlay(const wchar_t *class_name, DWORD style)
{
    WNDCLASSEXW wc = {.cbSize = sizeof wc, .hInstance = GetModuleHandleW(NULL),
                      .lpfnWndProc = DefWindowProcW, .lpszClassName = class_name};
    RegisterClassExW(&wc);
    return CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_TOPMOST |
                           WS_EX_NOACTIVATE | style, class_name, L"Dock", WS_POPUP, 0, 0, 1, 1,
                           NULL, NULL, wc.hInstance, NULL);
}

static LRESULT CALLBACK backdrop_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcW(h, msg, wp, lp);
}

HWND win_backdrop(const wchar_t *class_name, int x, int y)
{
    WNDCLASSEXW wc = {.cbSize = sizeof wc, .hInstance = GetModuleHandleW(NULL), .lpfnWndProc = backdrop_proc,
                      .hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW),
                      .hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH), .lpszClassName = class_name};
    RegisterClassExW(&wc);
    return CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE, class_name, L"", WS_POPUP,
                           x, y, 1, 1, NULL, NULL, wc.hInstance, NULL);
}

static bool window_has_class(HWND h, const wchar_t *first, const wchar_t *second)
{
    wchar_t name[32] = L"";
    GetClassNameW(h, name, ARRAYSIZE(name));
    return !_wcsicmp(name, first) || !_wcsicmp(name, second);
}

bool window_is_desktop(HWND h)
{
    return !h || h == GetShellWindow() || h == GetDesktopWindow() || window_has_class(h, L"Progman", L"WorkerW");
}

bool window_is_taskbar(HWND h)
{
    return window_has_class(h, L"Shell_TrayWnd", L"Shell_SecondaryTrayWnd");
}

bool text_ends_with(const wchar_t *text, const wchar_t *tail)
{
    size_t a = wcslen(text), b = wcslen(tail);
    return a >= b && !_wcsicmp(text + a - b, tail);
}

bool app_data_path(const wchar_t *relative, wchar_t out[PATH_CAP])
{
    PWSTR local = NULL;
    if (FAILED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, KF_FLAG_DEFAULT, NULL, &local)) || !local) return false;
    int n = swprintf(out, PATH_CAP, L"%ls\\Dock%ls%ls", local, relative ? L"\\" : L"", relative ? relative : L"");
    CoTaskMemFree(local);
    return n > 0 && n < PATH_CAP;
}

char *file_read(const wchar_t *file, int *len_out)
{
    HANDLE h = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart > (1 << 22)) { CloseHandle(h); return NULL; }
    DWORD n = (DWORD)sz.QuadPart, got = 0;
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) { CloseHandle(h); return NULL; }
    BOOL ok = ReadFile(h, buf, n, &got, NULL);
    CloseHandle(h);
    if (!ok) { free(buf); return NULL; }
    buf[got] = 0;
    if (len_out) *len_out = (int)got;
    return buf;
}

bool file_write(const wchar_t *file, const char *data, int len)
{
    HANDLE h = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    BOOL ok = WriteFile(h, data, (DWORD)len, &put, NULL);
    CloseHandle(h);
    return ok && put == (DWORD)len;
}

bool open_uri(const wchar_t *target)
{
    return (INT_PTR)ShellExecuteW(NULL, L"open", target, NULL, NULL, SW_SHOWNORMAL) > 32;
}

bool reveal_in_explorer(const wchar_t *path)
{
    wchar_t args[PATH_CAP + 16];
    if (swprintf(args, ARRAYSIZE(args), L"/select,\"%ls\"", path) < 0) return false;
    return (INT_PTR)ShellExecuteW(NULL, L"open", L"explorer.exe", args, NULL, SW_SHOWNORMAL) > 32;
}

void open_task_manager(void)
{
    wchar_t path[MAX_PATH];
    static const wchar_t exe[] = L"\\taskmgr.exe";
    UINT length = GetSystemDirectoryW(path, ARRAYSIZE(path));
    if (!length || length > ARRAYSIZE(path) - ARRAYSIZE(exe)) return;
    memcpy(path + length, exe, sizeof exe);
    trace("task manager: system launch %s", open_uri(path) ? "accepted" : "failed");
}

HWND win_taskbar(void)
{
    HWND shell = NULL;
    while ((shell = FindWindowExW(NULL, shell, L"Shell_TrayWnd", NULL)) != NULL)
        if (!GetPropW(shell, SHELL_HOST_PROP)) break;
    return shell;
}

UINT win_dpi(HWND h)
{
    typedef UINT (WINAPI *Fn)(HWND);
    static Fn fn;
    static bool tried;
    if (!tried) {
        tried = true;
        fn = (Fn)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "GetDpiForWindow");
    }
    if (fn && h) {
        UINT d = fn(h);
        if (d) return d;
    }
    HDC dc = GetDC(NULL);
    int d = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(NULL, dc);
    return (UINT)(d > 0 ? d : 96);
}

void enable_per_monitor_dpi(void)
{
    typedef BOOL (WINAPI *Fn)(HANDLE);
    Fn fn = (Fn)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext");
    if (fn && fn((HANDLE)(INT_PTR)-4)) return;
    SetProcessDPIAware();
}

bool system_is_dark(void)
{
    DWORD v = 1, sz = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"SystemUsesLightTheme", RRF_RT_REG_DWORD, NULL, &v, &sz) == ERROR_SUCCESS)
        return v == 0;
    return false;
}

bool system_allows_transparency(void)
{
    HIGHCONTRASTW contrast = {.cbSize = sizeof contrast};
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof contrast, &contrast, 0) &&
        (contrast.dwFlags & HCF_HIGHCONTRASTON)) return false;
    DWORD value = 1, size = sizeof value;
    return RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                        L"EnableTransparency", RRF_RT_REG_DWORD, NULL, &value, &size) != ERROR_SUCCESS || value != 0;
}

static int reduced_motion = -1;

void system_motion_changed(void) { reduced_motion = -1; }

bool system_reduces_motion(void)
{
    if (reduced_motion < 0) {
        BOOL animations = TRUE;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
        reduced_motion = !animations;
    }
    return reduced_motion != 0;
}

static HMONITOR selected_display;

typedef struct DisplayQuery {
    const wchar_t *match;
    wchar_t (*names)[CCHDEVICENAME];
    int cap, count;
} DisplayQuery;

static BOOL CALLBACK find_displays(HMONITOR h, HDC dc, LPRECT rc, LPARAM data)
{
    (void)dc;
    (void)rc;
    DisplayQuery *q = (DisplayQuery *)data;
    MONITORINFOEXW info = {0};
    info.cbSize = sizeof info;
    if (!GetMonitorInfoW(h, (MONITORINFO *)&info)) return TRUE;
    if (q->match) {
        if (_wcsicmp(q->match, info.szDevice) == 0) {
            selected_display = h;
            return FALSE;
        }
    } else if (q->count < q->cap) {
        wcscpy(q->names[q->count++], info.szDevice);
        if (q->count == q->cap) return FALSE;
    }
    return TRUE;
}

int display_list(wchar_t (*names)[CCHDEVICENAME], int cap)
{
    DisplayQuery q = { NULL, names, cap, 0 };
    if (cap > 0) EnumDisplayMonitors(NULL, NULL, find_displays, (LPARAM)&q);
    return q.count;
}

void display_select(const wchar_t *name)
{
    selected_display = NULL;
    if (!*name || _wcsicmp(name, L"primary") == 0) return;
    DisplayQuery q = { name, NULL, 0, 0 };
    EnumDisplayMonitors(NULL, NULL, find_displays, (LPARAM)&q);
}

void display_follow(POINT pt) { selected_display = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST); }

bool display_selected_available(void) { return selected_display != NULL; }

static HMONITOR display_info(MONITORINFO *info)
{
    if (selected_display && GetMonitorInfoW(selected_display, info)) return selected_display;
    POINT origin = {0, 0};
    HMONITOR primary = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
    if (GetMonitorInfoW(primary, info)) return primary;
    info->rcMonitor = (RECT){0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &info->rcWork, 0)) info->rcWork = info->rcMonitor;
    return NULL;
}

void display_area(RECT *mon, RECT *work)
{
    MONITORINFO info = {0};
    info.cbSize = sizeof info;
    display_info(&info);
    if (mon) *mon = info.rcMonitor;
    if (work) *work = info.rcWork;
}

bool is_shell_path(const wchar_t *p)
{
    return _wcsnicmp(p, L"shell:", 6) == 0 || (p[0] == L':' && p[1] == L':');
}

bool file_time(const wchar_t *path, FILETIME *ft)
{
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &d)) return false;
    *ft = d.ftLastWriteTime;
    return true;
}

typedef struct AccentPolicy { int state; int flags; DWORD gradient; int anim; } AccentPolicy;
typedef struct WinCompAttrData { int attrib; PVOID data; SIZE_T size; } WinCompAttrData;
typedef BOOL (WINAPI *SetWindowCompositionAttributeFn)(HWND, WinCompAttrData *);

void set_window_backdrop(HWND h, int kind, bool dark)
{
    static SetWindowCompositionAttributeFn fn;
    static bool tried;
    if (!tried) {
        tried = true;
        fn = (SetWindowCompositionAttributeFn)(void *)
            GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute");
    }
    if (!fn || !h) return;
    AccentPolicy ap = { 0, 0, 0, 0 };
    ap.state = kind == 2 ? 4 : (kind == 1 ? 3 : 0);
    ap.gradient = dark ? 0x40201E1Eu : 0x40F4F2F2u;
    WinCompAttrData d = { 19  , &ap, sizeof ap };
    fn(h, &d);
}

void set_window_plain(HWND h)
{
    DWORD pref = 1;
    DwmSetWindowAttribute(h, 33, &pref, sizeof pref);
    COLORREF none = 0xFFFFFFFEu;
    DwmSetWindowAttribute(h, 34, &none, sizeof none);
}

void set_window_dark_title(HWND h, bool dark)
{
    BOOL v = dark;
    DwmSetWindowAttribute(h, 20  , &v, sizeof v);
}

bool clipboard_set_handle(HWND owner, UINT fmt, HGLOBAL memory)
{
    if (!memory) return false;
    if (!OpenClipboard(owner)) { GlobalFree(memory); return false; }
    bool ok = EmptyClipboard() && SetClipboardData(fmt, memory) != NULL;
    CloseClipboard();
    if (!ok) GlobalFree(memory);
    return ok;
}

bool clipboard_set_bytes(HWND owner, UINT fmt, const void *data, size_t size)
{
    if (!data || !size) return false;
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!memory) return false;
    void *dst = GlobalLock(memory);
    if (!dst) { GlobalFree(memory); return false; }
    memcpy(dst, data, size);
    GlobalUnlock(memory);
    return clipboard_set_handle(owner, fmt, memory);
}

bool clipboard_set_text(HWND owner, const wchar_t *text)
{
    return text && clipboard_set_bytes(owner, CF_UNICODETEXT, text, (wcslen(text) + 1) * sizeof(wchar_t));
}

int clipboard_append(HWND owner, wchar_t *text, int count, int cap)
{
    if (!OpenClipboard(owner)) return count;
    HANDLE data = GetClipboardData(CF_UNICODETEXT);
    const wchar_t *from = data ? GlobalLock(data) : NULL;
    if (from) {
        for (; *from && count < cap; from++)
            if (*from >= 32) text[count++] = *from;
        GlobalUnlock(data);
    }
    CloseClipboard();
    return count;
}

UINT send_shortcut_input(INPUT *events, UINT count)
{
    for (UINT i = 0; i < count; i++) {
        events[i].ki.dwExtraInfo = (ULONG_PTR)send_shortcut_input;
        if (events[i].ki.wVk == VK_LWIN || events[i].ki.wVk == VK_RWIN)
            events[i].ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    }
    return SendInput(count, events, sizeof(INPUT));
}

void send_chord(WORD mod1, WORD mod2, WORD key)
{
    INPUT in[6];
    int n = 0;
    memset(in, 0, sizeof in);
    WORD keys[3] = { mod1, mod2, key };
    for (int i = 0; i < 3; i++)
        if (keys[i]) { in[n].type = INPUT_KEYBOARD; in[n].ki.wVk = keys[i]; n++; }
    for (int i = 2; i >= 0; i--)
        if (keys[i]) { in[n].type = INPUT_KEYBOARD; in[n].ki.wVk = keys[i]; in[n].ki.dwFlags = KEYEVENTF_KEYUP; n++; }
    send_shortcut_input(in, (UINT)n);
}

bool animate(float *v, float *vel, float target, float dt, float duration, bool spring)
{
    if (duration < 0.01f) duration = 0.01f;
    if (*v == target && (!vel || *vel == 0.f)) return false;
    if (!vel) {
        float k = 1.f - expf(-dt * 4.f / duration);
        *v += (target - *v) * k;
        if (fabsf(target - *v) < 0.002f) { *v = target; return false; }
        return true;
    }
    bool elastic = spring && !system_reduces_motion();
    return motion_spring_preset(v, vel, target, dt, duration, elastic ? MOTION_ELASTIC : MOTION_UI, 0.002f);
}

bool is_fullscreen_window(HWND fg)
{
    if (window_is_desktop(fg) || IsZoomed(fg)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId()) return false;
    MONITORINFO info = {0};
    info.cbSize = sizeof info;
    HMONITOR h = display_info(&info);
    if (!h || MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) != h) return false;
    RECT mon = info.rcMonitor, r;
    if (!GetWindowRect(fg, &r)) return false;
    return r.left <= mon.left && r.top <= mon.top && r.right >= mon.right && r.bottom >= mon.bottom;
}

static const wchar_t *trace_path(void)
{
    static bool checked;
    static wchar_t path[MAX_PATH];
    if (!checked) {
        checked = true;
        DWORD length = GetEnvironmentVariableW(L"DOCK_TRACE", path, ARRAYSIZE(path));
        if (!length || length >= ARRAYSIZE(path)) path[0] = 0;
    }
    return path[0] ? path : NULL;
}

uint64_t trace_time_us(void)
{
    if (!trace_path()) return 0;
    static LARGE_INTEGER frequency;
    LARGE_INTEGER now;
    if (!frequency.QuadPart && !QueryPerformanceFrequency(&frequency)) return 0;
    if (!QueryPerformanceCounter(&now)) return 0;
    return (uint64_t)((double)now.QuadPart * 1000000.0 / (double)frequency.QuadPart);
}

void trace(const char *fmt, ...)
{
    const wchar_t *path = trace_path();
    if (!path) return;
    FILE *f = _wfopen(path, L"a");
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(f, "%10llu ", (unsigned long long)GetTickCount64());
    vfprintf(f, fmt, ap);
    fputc('\n', f);
    va_end(ap);
    fclose(f);
}

void frame_sync(int limit)
{
    static const int rates[] = { 0, 30, 60, 120 };
    static LARGE_INTEGER frequency;
    static double due;
    LARGE_INTEGER before, after;
    if (!frequency.QuadPart) QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&before);
    int rate = limit >= 0 && limit < (int)ARRAYSIZE(rates) ? rates[limit] : 0;
    if (rate) {
        double now = (double)before.QuadPart / (double)frequency.QuadPart;
        due = motion_frame_due(due, now, 1.0 / (double)rate);
        DWORD wait = due - now > 0.003 ? (DWORD)((due - now - 0.002) * 1000.0) : 0;
        if (wait) Sleep(wait);
        QueryPerformanceCounter(&before);
    }
    if (FAILED(DwmFlush())) Sleep(7);
    QueryPerformanceCounter(&after);
    if ((double)(after.QuadPart - before.QuadPart) / (double)frequency.QuadPart < 0.0005) Sleep(1);
}
