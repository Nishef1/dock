#include "system.h"
#include "core/platform.h"
#include <math.h>
#include <string.h>


static const GUID kSubVideo  = {0x7516b95f,0xf776,0x4464,{0x8c,0x53,0x06,0x16,0x7f,0x40,0xcc,0x99}};
static const GUID kBrightness= {0xaded5e82,0xb909,0x4619,{0x99,0x49,0xf5,0xd7,0x1d,0xac,0x0b,0xcb}};

typedef DWORD (WINAPI *GetSchemeFn)(HKEY, GUID **);
typedef DWORD (WINAPI *ReadIdxFn)(HKEY, const GUID *, const GUID *, const GUID *, LPDWORD);
typedef DWORD (WINAPI *WriteIdxFn)(HKEY, const GUID *, const GUID *, const GUID *, DWORD);
typedef DWORD (WINAPI *SetSchemeFn)(HKEY, const GUID *);


typedef struct { HANDLE h; WCHAR desc[128]; } PhysMon;
typedef BOOL (WINAPI *NumPhysFn)(HMONITOR, LPDWORD);
typedef BOOL (WINAPI *GetPhysFn)(HMONITOR, DWORD, PhysMon *);
typedef BOOL (WINAPI *DestroyPhysFn)(DWORD, PhysMon *);
typedef BOOL (WINAPI *GetBrFn)(HANDLE, LPDWORD, LPDWORD, LPDWORD);
typedef BOOL (WINAPI *SetBrFn)(HANDLE, DWORD);

enum { BR_UNKNOWN, BR_PROBING, BR_PANEL, BR_DDC, BR_NONE };

static struct {
    LONG  mode;
    float level;
    volatile float want;
    LONG  writer;
    GetSchemeFn get_scheme; ReadIdxFn read_ac, read_dc; WriteIdxFn write_ac, write_dc; SetSchemeFn set_scheme;
    NumPhysFn nphys; GetPhysFn getphys; DestroyPhysFn destroy; GetBrFn getbr; SetBrFn setbr;
} br = { .want = -1.f };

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
    br.set_scheme(NULL, scheme);
    LocalFree(scheme);
}

static HMONITOR primary_monitor(void) { return MonitorFromPoint((POINT){0, 0}, MONITOR_DEFAULTTOPRIMARY); }

static int ddc_each(HMONITOR mon, bool write, float v, float *read)
{
    if (!br.nphys) return 0;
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

    SYSTEM_POWER_CAPABILITIES caps;
    bool lid = false;
    typedef BOOLEAN (WINAPI *CapsFn)(SYSTEM_POWER_CAPABILITIES *);
    CapsFn get_caps = p ? (CapsFn)(void *)GetProcAddress(p, "GetPwrCapabilities") : NULL;
    if (get_caps && get_caps(&caps)) lid = caps.LidPresent != 0;

    float v = 0.5f;
    LONG mode = BR_NONE;
    if (lid && panel_read(&v)) mode = BR_PANEL;
    else if (ddc_each(primary_monitor(), false, 0, &v) > 0) mode = BR_DDC;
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

static struct {
    SRWLOCK      lock;
    DisplayLevel shown[DISPLAY_LEVELS];
    HMONITOR     monitor[DISPLAY_LEVELS];
    float        want[DISPLAY_LEVELS];
    int          count;
    LONG         reading;
} others;

static BOOL CALLBACK list_other(HMONITOR monitor, HDC dc, LPRECT rect, LPARAM data)
{
    (void)dc; (void)rect;
    HMONITOR *found = (HMONITOR *)data;
    if (br.mode == BR_DDC && monitor == primary_monitor()) return TRUE;
    for (int i = 0; i < DISPLAY_LEVELS; i++)
        if (!found[i]) { found[i] = monitor; return i + 1 < DISPLAY_LEVELS; }
    return FALSE;
}

static void monitor_name(HMONITOR monitor, wchar_t out[DISPLAY_NAME])
{
    enum { PATHS = 16, MODES = 48 };
    MONITORINFOEXW info = { .cbSize = sizeof info };
    DISPLAYCONFIG_PATH_INFO paths[PATHS];
    DISPLAYCONFIG_MODE_INFO modes[MODES];
    UINT32 path_count = PATHS, mode_count = MODES;
    wcscpy(out, L"Display");
    if (!GetMonitorInfoW(monitor, (MONITORINFO *)&info) ||
        QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths, &mode_count, modes, NULL) != ERROR_SUCCESS) return;
    for (UINT32 i = 0; i < path_count; i++) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source = { .header = { DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME, sizeof source,
                                                    paths[i].sourceInfo.adapterId, paths[i].sourceInfo.id } };
        DISPLAYCONFIG_TARGET_DEVICE_NAME target = { .header = { DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME, sizeof target,
                                                    paths[i].targetInfo.adapterId, paths[i].targetInfo.id } };
        if (DisplayConfigGetDeviceInfo(&source.header) != ERROR_SUCCESS || wcscmp(source.viewGdiDeviceName, info.szDevice))
            continue;
        if (DisplayConfigGetDeviceInfo(&target.header) == ERROR_SUCCESS && target.monitorFriendlyDeviceName[0])
            wcsncpy(out, target.monitorFriendlyDeviceName, DISPLAY_NAME - 1);
        return;
    }
}

static DWORD WINAPI read_others(void *arg)
{
    (void)arg;
    for (int i = 0; i < 60 && br.mode < BR_PANEL; i++) Sleep(50);
    HMONITOR found[DISPLAY_LEVELS] = {0};
    EnumDisplayMonitors(NULL, NULL, list_other, (LPARAM)found);
    DisplayLevel levels[DISPLAY_LEVELS] = {0};
    int count = 0;
    for (int i = 0; i < DISPLAY_LEVELS && found[i]; i++) {
        if (ddc_each(found[i], false, 0.f, &levels[count].level) <= 0) continue;
        monitor_name(found[i], levels[count].name);
        found[count++] = found[i];
    }
    AcquireSRWLockExclusive(&others.lock);
    others.count = count;
    for (int i = 0; i < count; i++) {
        others.shown[i] = levels[i];
        others.monitor[i] = found[i];
        others.want[i] = -1.f;
    }
    ReleaseSRWLockExclusive(&others.lock);
    trace("display: %d more monitors with brightness", count);
    InterlockedExchange(&others.reading, 0);
    system_changed();
    return 0;
}

void display_levels_refresh(void)
{
    if (GetSystemMetrics(SM_CMONITORS) < 2) {
        AcquireSRWLockExclusive(&others.lock);
        others.count = 0;
        ReleaseSRWLockExclusive(&others.lock);
        return;
    }
    if (InterlockedCompareExchange(&others.reading, 1, 0) != 0) return;
    display_brightness(NULL);
    HANDLE t = CreateThread(NULL, 0, read_others, NULL, 0, NULL);
    if (t) CloseHandle(t);
    else InterlockedExchange(&others.reading, 0);
}

int display_levels(DisplayLevel out[DISPLAY_LEVELS])
{
    AcquireSRWLockShared(&others.lock);
    int count = others.count;
    memcpy(out, others.shown, sizeof others.shown);
    ReleaseSRWLockShared(&others.lock);
    return count;
}

static bool write_other(void)
{
    HMONITOR monitor = NULL;
    float want = -1.f;
    AcquireSRWLockExclusive(&others.lock);
    for (int i = 0; i < others.count && !monitor; i++) {
        if (others.want[i] < 0.f) continue;
        monitor = others.monitor[i];
        want = others.want[i];
        others.want[i] = -1.f;
    }
    ReleaseSRWLockExclusive(&others.lock);
    if (monitor) ddc_each(monitor, true, want, NULL);
    return monitor != NULL;
}

static DWORD WINAPI ddc_writer(void *arg)
{
    (void)arg;
    for (;;) {
        float w = br.want;
        br.want = -1.f;
        if (w >= 0.f) ddc_each(primary_monitor(), true, w, NULL);
        if (!write_other() && w < 0.f) break;
    }
    InterlockedExchange(&br.writer, 0);
    return 0;
}

static void start_writer(void)
{
    if (InterlockedCompareExchange(&br.writer, 1, 0) != 0) return;
    HANDLE t = CreateThread(NULL, 0, ddc_writer, NULL, 0, NULL);
    if (t) CloseHandle(t);
    else InterlockedExchange(&br.writer, 0);
}

void display_brightness_watch(HWND window)
{
    static HPOWERNOTIFY notice;
    if (notice) UnregisterPowerSettingNotification(notice);
    notice = window ? RegisterPowerSettingNotification(window, &kBrightness, DEVICE_NOTIFY_WINDOW_HANDLE) : NULL;
}

int display_brightness_event(WPARAM event, LPARAM data)
{
    static int seen = -1;
    const POWERBROADCAST_SETTING *setting = (const POWERBROADCAST_SETTING *)data;
    if (event != PBT_POWERSETTINGCHANGE || !setting || setting->DataLength < sizeof(DWORD) ||
        memcmp(&setting->PowerSetting, &kBrightness, sizeof kBrightness)) return -1;
    DWORD value = 0;
    memcpy(&value, setting->Data, sizeof value);
    int before = seen;
    seen = (int)value;
    return before >= 0 && before != seen ? seen : -1;
}

void display_set_brightness(float v)
{
    v = clampf(v, 0.f, 1.f);
    br.level = v;
    if (br.mode == BR_PANEL) panel_write(v);
    else if (br.mode == BR_DDC) {
        br.want = v;
        start_writer();
    }
}

void display_set_level(int index, float v)
{
    AcquireSRWLockExclusive(&others.lock);
    if (index >= 0 && index < others.count) others.shown[index].level = others.want[index] = clampf(v, 0.f, 1.f);
    ReleaseSRWLockExclusive(&others.lock);
    start_writer();
}


static float shift;

static void apply_gamma(float s)
{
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
    HANDLE t = CreateThread(NULL, 0, broadcast_theme, NULL, 0, NULL);
    if (t) CloseHandle(t);
}

void system_shutdown(void)
{
    if (shift > 0.f) apply_gamma(0.f);
}
