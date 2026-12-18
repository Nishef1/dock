/*
 * display.c - brightness, Night Shift and dark mode.
 *
 * Brightness: on laptops the built-in panel follows the power plan's
 * "display brightness" setting (powrprof), which is what the Windows slider
 * changes too. External monitors are driven over DDC/CI (dxva2), where the
 * monitor supports it. Both libraries are loaded at run time, and the slow
 * DDC/CI calls run on a worker thread.
 *
 * Night Shift warms the screen with a gamma ramp (SetDeviceGammaRamp), the
 * technique f.lux and Redshift use. LiteDock puts the ramp back when it quits.
 *
 * Dark mode flips the two "use light theme" values Windows keeps for apps
 * and for the system, then tells open windows that the colors changed.
 */
#include "system.h"
#include <math.h>
#include <string.h>

/* ---------- brightness: power plan (laptop panel) ---------- */

static const GUID kSubVideo  = {0x7516b95f,0xf776,0x4464,{0x8c,0x53,0x06,0x16,0x7f,0x40,0xcc,0x99}};
static const GUID kBrightness= {0xaded5e82,0xb909,0x4619,{0x99,0x49,0xf5,0xd7,0x1d,0xac,0x0b,0xcb}};

typedef DWORD (WINAPI *GetSchemeFn)(HKEY, GUID **);
typedef DWORD (WINAPI *ReadIdxFn)(HKEY, const GUID *, const GUID *, const GUID *, LPDWORD);
typedef DWORD (WINAPI *WriteIdxFn)(HKEY, const GUID *, const GUID *, const GUID *, DWORD);
typedef DWORD (WINAPI *SetSchemeFn)(HKEY, const GUID *);

/* ---------- brightness: DDC/CI (external monitors) ---------- */

typedef struct { HANDLE h; WCHAR desc[128]; } PhysMon;
typedef BOOL (WINAPI *NumPhysFn)(HMONITOR, LPDWORD);
typedef BOOL (WINAPI *GetPhysFn)(HMONITOR, DWORD, PhysMon *);
typedef BOOL (WINAPI *DestroyPhysFn)(DWORD, PhysMon *);
typedef BOOL (WINAPI *GetBrFn)(HANDLE, LPDWORD, LPDWORD, LPDWORD);
typedef BOOL (WINAPI *SetBrFn)(HANDLE, DWORD);

enum { BR_UNKNOWN, BR_PROBING, BR_PANEL, BR_DDC, BR_NONE };

static struct {
    LONG  mode;
    float level;               /* 0..1, last known */
    float want;                /* pending DDC write, -1 none */
    LONG  writer;
    GetSchemeFn get_scheme; ReadIdxFn read_ac, read_dc; WriteIdxFn write_ac, write_dc; SetSchemeFn set_scheme;
    NumPhysFn nphys; GetPhysFn getphys; DestroyPhysFn destroy; GetBrFn getbr; SetBrFn setbr;
} br;

static bool on_battery_power(void)
{
    SYSTEM_POWER_STATUS s;
    return GetSystemPowerStatus(&s) && s.ACLineStatus == 0;
}

static bool panel_read(float *v)
{
    GUID *scheme = NULL;
    if (!br.get_scheme || br.get_scheme(NULL, &scheme) != ERROR_SUCCESS || !scheme) return false;
    DWORD val = 0;
    ReadIdxFn rd = on_battery_power() ? br.read_dc : br.read_ac;
    DWORD r = rd(NULL, scheme, &kSubVideo, &kBrightness, &val);
    LocalFree(scheme);
    if (r != ERROR_SUCCESS) return false;
    *v = (float)val / 100.f;
    return true;
}

static void panel_write(float v)
{
    GUID *scheme = NULL;
    if (!br.get_scheme || br.get_scheme(NULL, &scheme) != ERROR_SUCCESS || !scheme) return;
    DWORD val = (DWORD)lrintf(clampf(v, 0.f, 1.f) * 100.f);
    br.write_ac(NULL, scheme, &kSubVideo, &kBrightness, val);
    br.write_dc(NULL, scheme, &kSubVideo, &kBrightness, val);
    br.set_scheme(NULL, scheme);                 /* applies the change */
    LocalFree(scheme);
}

/* run fn on every DDC/CI monitor; returns how many answered */
static int ddc_each(bool write, float v, float *read)
{
    if (!br.nphys) return 0;
    POINT o = {0, 0};
    HMONITOR mon = MonitorFromPoint(o, MONITOR_DEFAULTTOPRIMARY);
    DWORD n = 0;
    if (!br.nphys(mon, &n) || n == 0 || n > 8) return 0;
    PhysMon pm[8];
    if (!br.getphys(mon, n, pm)) return 0;
    int ok = 0;
    for (DWORD i = 0; i < n; i++) {
        DWORD lo = 0, cur = 0, hi = 0;
        if (!br.getbr(pm[i].h, &lo, &cur, &hi) || hi <= lo) continue;
        if (write) br.setbr(pm[i].h, lo + (DWORD)lrintf(clampf(v, 0.f, 1.f) * (float)(hi - lo)));
        else if (read && !ok) *read = (float)(cur - lo) / (float)(hi - lo);
        ok++;
    }
    br.destroy(n, pm);
    return ok;
}

static DWORD WINAPI probe_thread(void *arg)
{
    (void)arg;
    HMODULE p = LoadLibraryW(L"powrprof.dll");
    if (p) {
        br.get_scheme = (GetSchemeFn)(void *)GetProcAddress(p, "PowerGetActiveScheme");
        br.read_ac    = (ReadIdxFn)(void *)GetProcAddress(p, "PowerReadACValueIndex");
        br.read_dc    = (ReadIdxFn)(void *)GetProcAddress(p, "PowerReadDCValueIndex");
        br.write_ac   = (WriteIdxFn)(void *)GetProcAddress(p, "PowerWriteACValueIndex");
        br.write_dc   = (WriteIdxFn)(void *)GetProcAddress(p, "PowerWriteDCValueIndex");
        br.set_scheme = (SetSchemeFn)(void *)GetProcAddress(p, "PowerSetActiveScheme");
        if (!(br.read_ac && br.read_dc && br.write_ac && br.write_dc && br.set_scheme)) br.get_scheme = NULL;
    }
    HMODULE d = LoadLibraryW(L"dxva2.dll");
    if (d) {
        br.nphys   = (NumPhysFn)(void *)GetProcAddress(d, "GetNumberOfPhysicalMonitorsFromHMONITOR");
        br.getphys = (GetPhysFn)(void *)GetProcAddress(d, "GetPhysicalMonitorsFromHMONITOR");
        br.destroy = (DestroyPhysFn)(void *)GetProcAddress(d, "DestroyPhysicalMonitors");
        br.getbr   = (GetBrFn)(void *)GetProcAddress(d, "GetMonitorBrightness");
        br.setbr   = (SetBrFn)(void *)GetProcAddress(d, "SetMonitorBrightness");
        if (!(br.getphys && br.destroy && br.getbr && br.setbr)) br.nphys = NULL;
    }

    /* a lid means a built-in panel, which follows the power plan */
    SYSTEM_POWER_CAPABILITIES caps;
    bool lid = false;
    typedef BOOLEAN (WINAPI *CapsFn)(SYSTEM_POWER_CAPABILITIES *);
    CapsFn get_caps = p ? (CapsFn)(void *)GetProcAddress(p, "GetPwrCapabilities") : NULL;
    if (get_caps && get_caps(&caps)) lid = caps.LidPresent != 0;

    float v = 0.5f;
    LONG mode = BR_NONE;
    if (lid && panel_read(&v)) mode = BR_PANEL;
    else if (ddc_each(false, 0, &v) > 0) mode = BR_DDC;
    br.level = v;
    InterlockedExchange(&br.mode, mode);
    system_changed();
    return 0;
}

bool display_brightness(float *v)
{
    if (InterlockedCompareExchange(&br.mode, BR_PROBING, BR_UNKNOWN) == BR_UNKNOWN) {
        HANDLE t = CreateThread(NULL, 0, probe_thread, NULL, 0, NULL);
        if (t) CloseHandle(t);
        else InterlockedExchange(&br.mode, BR_NONE);
    }
    if (br.mode == BR_PANEL) panel_read(&br.level);
    if (v) *v = br.level;
    return br.mode == BR_PANEL || br.mode == BR_DDC;
}

static DWORD WINAPI ddc_writer(void *arg)
{
    (void)arg;
    for (;;) {
        float w = br.want;
        if (w < 0) break;
        br.want = -1.f;
        ddc_each(true, w, NULL);               /* slow: ~50 ms per monitor */
    }
    InterlockedExchange(&br.writer, 0);
    return 0;
}

void display_set_brightness(float v)
{
    v = clampf(v, 0.f, 1.f);
    br.level = v;
    if (br.mode == BR_PANEL) panel_write(v);
    else if (br.mode == BR_DDC) {
        br.want = v;                           /* only the latest value is written */
        if (InterlockedCompareExchange(&br.writer, 1, 0) == 0) {
            HANDLE t = CreateThread(NULL, 0, ddc_writer, NULL, 0, NULL);
            if (t) CloseHandle(t);
            else InterlockedExchange(&br.writer, 0);
        }
    }
}

/* ---------- Night Shift ---------- */

static float shift;

static void apply_gamma(float s)
{
    /* blackbody-ish: 6500 K at 0, about 3400 K at 1. Windows refuses ramps
       that stray too far from identity, so the blue floor stays at 0.58. */
    float gr = 1.f, gg = 1.f - 0.20f * s, gb = 1.f - 0.42f * s;
    WORD ramp[3][256];
    for (int i = 0; i < 256; i++) {
        float x = (float)i / 255.f * 65535.f;
        ramp[0][i] = (WORD)lrintf(x * gr);
        ramp[1][i] = (WORD)lrintf(x * gg);
        ramp[2][i] = (WORD)lrintf(x * gb);
    }
    DISPLAY_DEVICEW dd;
    for (DWORD i = 0;; i++) {
        memset(&dd, 0, sizeof dd);
        dd.cb = sizeof dd;
        if (!EnumDisplayDevicesW(NULL, i, &dd, 0)) break;
        if (!(dd.StateFlags & DISPLAY_DEVICE_ATTACHED_TO_DESKTOP)) continue;
        HDC dc = CreateDCW(NULL, dd.DeviceName, NULL, NULL);
        if (!dc) continue;
        SetDeviceGammaRamp(dc, ramp);
        DeleteDC(dc);
    }
}

float night_shift(void) { return shift; }

void night_shift_set(float s)
{
    s = clampf(s, 0.f, 1.f);
    if (s == shift) return;
    shift = s;
    apply_gamma(s);
}

/* ---------- dark mode ---------- */

bool dark_mode(void) { return system_is_dark(); }

static DWORD WINAPI broadcast_theme(void *arg)
{
    (void)arg;
    DWORD_PTR res;
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, (LPARAM)L"ImmersiveColorSet",
                        SMTO_ABORTIFHUNG, 300, &res);
    system_changed();
    return 0;
}

void dark_mode_set(bool dark)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                      0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    DWORD light = dark ? 0 : 1;
    RegSetValueExW(k, L"AppsUseLightTheme", 0, REG_DWORD, (const BYTE *)&light, sizeof light);
    RegSetValueExW(k, L"SystemUsesLightTheme", 0, REG_DWORD, (const BYTE *)&light, sizeof light);
    RegCloseKey(k);
    HANDLE t = CreateThread(NULL, 0, broadcast_theme, NULL, 0, NULL);  /* slow apps must not stall us */
    if (t) CloseHandle(t);
}

void system_shutdown(void)
{
    if (shift > 0.f) apply_gamma(0.f);
}
