/*
 * platform.c - see platform.h and common.h.
 */
#include "platform.h"
#include <dwmapi.h>
#include <shlobj.h>
#include <math.h>
#include <string.h>
#include <wchar.h>
#include <stdio.h>
#include <stdarg.h>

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
    if (fn && fn((HANDLE)(INT_PTR)-4)) return;   /* PER_MONITOR_AWARE_V2 */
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

void primary_monitor(RECT *mon, RECT *work)
{
    POINT origin = { 0, 0 };
    MONITORINFO mi;
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), &mi);
    if (mon) *mon = mi.rcMonitor;
    if (work) *work = mi.rcWork;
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

/* undocumented but stable since Windows 10: blur / acrylic behind a window */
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
    ap.gradient = dark ? 0x40201E1Eu : 0x40F4F2F2u;   /* AABBGGRR tint for acrylic */
    WinCompAttrData d = { 19 /* WCA_ACCENT_POLICY */, &ap, sizeof ap };
    fn(h, &d);
}

void set_window_plain(HWND h)
{
    DWORD pref = 1;                 /* DWMWCP_DONOTROUND */
    DwmSetWindowAttribute(h, 33, &pref, sizeof pref);
    COLORREF none = 0xFFFFFFFEu;    /* DWMWA_COLOR_NONE */
    DwmSetWindowAttribute(h, 34, &none, sizeof none);
}

void set_window_dark_title(HWND h, bool dark)
{
    BOOL v = dark;
    DwmSetWindowAttribute(h, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &v, sizeof v);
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
    SendInput((UINT)n, in, sizeof(INPUT));
}

bool animate(float *v, float *vel, float target, float dt, float duration, bool spring)
{
    if (duration < 0.01f) duration = 0.01f;
    if (!spring) {
        float k = 1.f - expf(-dt * 4.f / duration);
        *v += (target - *v) * k;
        if (vel) *vel = 0.f;
        if (fabsf(target - *v) < 0.002f) { *v = target; return false; }
        return true;
    }
    /* under-damped spring that settles in about `duration` */
    float w = 2.f * PI_F / duration * 0.9f, z = 0.62f;
    float vv = vel ? *vel : 0.f;
    int steps = (int)ceilf(dt / (1.f / 240.f));
    if (steps < 1) steps = 1;
    float h = dt / (float)steps;
    for (int i = 0; i < steps; i++) {
        float a = w * w * (target - *v) - 2.f * z * w * vv;
        vv += a * h;
        *v += vv * h;
    }
    if (vel) *vel = vv;
    if (fabsf(target - *v) < 0.002f && fabsf(vv) < 0.02f) {
        *v = target;
        if (vel) *vel = 0.f;
        return false;
    }
    return true;
}

bool is_fullscreen_window(HWND fg)
{
    if (!fg || fg == GetShellWindow() || fg == GetDesktopWindow() || IsZoomed(fg)) return false;
    DWORD pid = 0;
    GetWindowThreadProcessId(fg, &pid);
    if (pid == GetCurrentProcessId()) return false;
    wchar_t cls[64] = L"";
    GetClassNameW(fg, cls, 64);
    if (!wcscmp(cls, L"WorkerW") || !wcscmp(cls, L"Progman")) return false;
    RECT mon, r;
    primary_monitor(&mon, NULL);
    POINT origin = { 0, 0 };
    if (MonitorFromWindow(fg, MONITOR_DEFAULTTONULL) != MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY))
        return false;
    if (!GetWindowRect(fg, &r)) return false;
    return r.left <= mon.left && r.top <= mon.top && r.right >= mon.right && r.bottom >= mon.bottom;
}

/* Diagnostics: when the environment variable LITEDOCK_TRACE names a file,
   short progress lines are appended to it. Off (and free) otherwise. */
void trace(const char *fmt, ...)
{
    static int state;               /* 0 unknown, 1 off, 2 on */
    static wchar_t path[MAX_PATH];
    if (state == 0) state = GetEnvironmentVariableW(L"LITEDOCK_TRACE", path, MAX_PATH) ? 2 : 1;
    if (state != 2) return;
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
