#include "system.h"
#include <stddef.h>
#include <string.h>
#include <wchar.h>

static const GUID kLowPower  = {0x961cc777,0x2547,0x4f9d,{0x81,0x74,0x7d,0x86,0x18,0x1b,0x8a,0x7a}};
static const GUID kBalanced  = {0};
static const GUID kBestPerf  = {0xded574b5,0x45a0,0x4f42,{0x87,0x37,0x46,0x34,0x5c,0x09,0xc2,0x38}};

typedef DWORD (WINAPI *OverlayGetFn)(GUID *);
typedef BOOLEAN (WINAPI *CapabilitiesFn)(PSYSTEM_POWER_CAPABILITIES);
typedef BOOLEAN (WINAPI *HibernateAllowedFn)(void);
typedef BOOLEAN (WINAPI *SuspendFn)(BOOLEAN, BOOLEAN, BOOLEAN);
typedef DWORD (WINAPI *OverlaySetFn)(GUID);
typedef DWORD (WINAPI *EnumFn)(HKEY, const GUID *, const GUID *, int, ULONG, UCHAR *, DWORD *);
typedef DWORD (WINAPI *NameFn)(HKEY, const GUID *, const GUID *, const GUID *, UCHAR *, DWORD *);
typedef DWORD (WINAPI *GetSchemeFn)(HKEY, GUID **);
typedef DWORD (WINAPI *SetSchemeFn)(HKEY, const GUID *);

static struct {
    bool tried;
    CapabilitiesFn capabilities;
    HibernateAllowedFn hibernate_allowed;
    SuspendFn suspend;
    OverlayGetFn get_overlay; OverlaySetFn set_overlay;
    EnumFn enumerate; NameFn name; GetSchemeFn get_scheme; SetSchemeFn set_scheme;
} pw;

static void load(void)
{
    if (pw.tried) return;
    pw.tried = true;
    HMODULE m = LoadLibraryW(L"powrprof.dll");
    if (!m) return;
    pw.capabilities = (CapabilitiesFn)(void *)GetProcAddress(m, "GetPwrCapabilities");
    pw.hibernate_allowed = (HibernateAllowedFn)(void *)GetProcAddress(m, "IsPwrHibernateAllowed");
    pw.suspend = (SuspendFn)(void *)GetProcAddress(m, "SetSuspendState");
    pw.get_overlay = (OverlayGetFn)(void *)GetProcAddress(m, "PowerGetEffectiveOverlayScheme");
    pw.set_overlay = (OverlaySetFn)(void *)GetProcAddress(m, "PowerSetActiveOverlayScheme");
    pw.enumerate   = (EnumFn)(void *)GetProcAddress(m, "PowerEnumerate");
    pw.name        = (NameFn)(void *)GetProcAddress(m, "PowerReadFriendlyName");
    pw.get_scheme  = (GetSchemeFn)(void *)GetProcAddress(m, "PowerGetActiveScheme");
    pw.set_scheme  = (SetSchemeFn)(void *)GetProcAddress(m, "PowerSetActiveScheme");
    if (!pw.set_overlay) pw.get_overlay = NULL;
}

enum { POWER_CAPS_MODERN_STANDBY_OFFSET = 20 };
_Static_assert(offsetof(SYSTEM_POWER_CAPABILITIES, SystemBatteriesPresent) ==
               POWER_CAPS_MODERN_STANDBY_OFFSET + 10, "Unexpected Windows power-capability layout");

unsigned power_suspend_modes(void)
{
    load();
    SYSTEM_POWER_CAPABILITIES caps = {0};
    if (!pw.capabilities || !pw.suspend || !pw.capabilities(&caps)) return 0;
    unsigned modes = 0;
    bool modern_standby = ((const unsigned char *)&caps)[POWER_CAPS_MODERN_STANDBY_OFFSET] != 0;
    if (caps.SystemS1 || caps.SystemS2 || caps.SystemS3 || modern_standby) modes |= POWER_SLEEP;
    if (caps.SystemS4 && caps.HiberFilePresent && pw.hibernate_allowed && pw.hibernate_allowed())
        modes |= POWER_HIBERNATE;
    return modes;
}

bool power_suspend(bool hibernate)
{
    if (!(power_suspend_modes() & (hibernate ? POWER_HIBERNATE : POWER_SLEEP))) return false;
    LUID privilege;
    HANDLE token = NULL;
    if (!LookupPrivilegeValueW(NULL, L"SeShutdownPrivilege", &privilege) ||
        !OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY | TOKEN_ADJUST_PRIVILEGES, &token)) return false;
    TOKEN_PRIVILEGES enable = {1, {{privilege, SE_PRIVILEGE_ENABLED}}}, previous = {0};
    DWORD bytes = sizeof previous;
    SetLastError(ERROR_SUCCESS);
    BOOL adjusted = AdjustTokenPrivileges(token, FALSE, &enable, bytes, &previous, &bytes);
    bool allowed = adjusted && GetLastError() == ERROR_SUCCESS;
    bool ok = allowed && pw.suspend(hibernate ? TRUE : FALSE, FALSE, FALSE);
    if (adjusted && previous.PrivilegeCount) AdjustTokenPrivileges(token, FALSE, &previous, 0, NULL, NULL);
    CloseHandle(token);
    return ok;
}

void battery_read(Battery *b)
{
    memset(b, 0, sizeof *b);
    b->minutes = -1;
    SYSTEM_POWER_CAPABILITIES caps = {0};
    load();
    b->ups = pw.capabilities && pw.capabilities(&caps) && caps.BatteriesAreShortTerm;
    SYSTEM_POWER_STATUS s;
    if (!GetSystemPowerStatus(&s)) return;
    b->present  = !(s.BatteryFlag & 128) && s.BatteryFlag != 255 && s.BatteryLifePercent <= 100;
    b->plugged  = s.ACLineStatus == 1;
    b->charging = (s.BatteryFlag & 8) != 0;
    b->saver    = (s.SystemStatusFlag & 1) != 0;
    b->percent  = s.BatteryLifePercent <= 100 ? s.BatteryLifePercent : 0;
    if (s.BatteryLifeTime != (DWORD)-1) b->minutes = (int)(s.BatteryLifeTime / 60);
}

int power_plans(PowerPlan *out, int cap)
{
    load();
    int n = 0;
    if (pw.get_overlay && cap >= 3) {
        GUID cur = kBalanced;
        pw.get_overlay(&cur);
        static const wchar_t *names[3] = { L"Low Power", L"Balanced", L"Best Performance" };
        const GUID *ids[3] = { &kLowPower, &kBalanced, &kBestPerf };
        for (int i = 0; i < 3; i++) {
            out[n].guid = *ids[i];
            wcscpy(out[n].name, names[i]);
            out[n].active = IsEqualGUID(&cur, ids[i]);
            n++;
        }
        return n;
    }
    if (!pw.enumerate || !pw.name || !pw.get_scheme) return 0;
    GUID *active = NULL;
    pw.get_scheme(NULL, &active);
    for (ULONG i = 0; n < cap; i++) {
        GUID g;
        DWORD size = sizeof g;
        if (pw.enumerate(NULL, NULL, NULL, 16  , i, (UCHAR *)&g, &size) != ERROR_SUCCESS) break;
        wchar_t name[64] = L"";
        DWORD nsize = sizeof name;
        pw.name(NULL, &g, NULL, NULL, (UCHAR *)name, &nsize);
        name[63] = 0;
        out[n].guid = g;
        wcscpy(out[n].name, name[0] ? name : L"Power plan");
        out[n].active = active && IsEqualGUID(&g, active);
        n++;
    }
    if (active) LocalFree(active);
    return n;
}

void power_plan_set(const GUID *g)
{
    load();
    if (pw.get_overlay) pw.set_overlay(*g);
    else if (pw.set_scheme) pw.set_scheme(NULL, g);
}
