/*
 * power.c - battery and power mode.
 *
 * Windows 10 and 11 have one power plan and a "power mode" slider on top of
 * it (Best power efficiency, Balanced, Best performance). LiteDock offers
 * those three, like Low Power Mode on a Mac. Where the slider's functions
 * are missing it lists the classic power plans instead. powrprof.dll is
 * loaded at run time.
 */
#include "system.h"
#include <string.h>
#include <wchar.h>

static const GUID kLowPower  = {0x961cc777,0x2547,0x4f9d,{0x81,0x74,0x7d,0x86,0x18,0x1b,0x8a,0x7a}};
static const GUID kBalanced  = {0};
static const GUID kBestPerf  = {0xded574b5,0x45a0,0x4f42,{0x87,0x37,0x46,0x34,0x5c,0x09,0xc2,0x38}};

typedef DWORD (WINAPI *OverlayGetFn)(GUID *);
typedef DWORD (WINAPI *OverlaySetFn)(GUID);
typedef DWORD (WINAPI *EnumFn)(HKEY, const GUID *, const GUID *, int, ULONG, UCHAR *, DWORD *);
typedef DWORD (WINAPI *NameFn)(HKEY, const GUID *, const GUID *, const GUID *, UCHAR *, DWORD *);
typedef DWORD (WINAPI *GetSchemeFn)(HKEY, GUID **);
typedef DWORD (WINAPI *SetSchemeFn)(HKEY, const GUID *);

static struct {
    bool tried;
    OverlayGetFn get_overlay; OverlaySetFn set_overlay;
    EnumFn enumerate; NameFn name; GetSchemeFn get_scheme; SetSchemeFn set_scheme;
} pw;

static void load(void)
{
    if (pw.tried) return;
    pw.tried = true;
    HMODULE m = LoadLibraryW(L"powrprof.dll");
    if (!m) return;
    pw.get_overlay = (OverlayGetFn)(void *)GetProcAddress(m, "PowerGetEffectiveOverlayScheme");
    pw.set_overlay = (OverlaySetFn)(void *)GetProcAddress(m, "PowerSetActiveOverlayScheme");
    pw.enumerate   = (EnumFn)(void *)GetProcAddress(m, "PowerEnumerate");
    pw.name        = (NameFn)(void *)GetProcAddress(m, "PowerReadFriendlyName");
    pw.get_scheme  = (GetSchemeFn)(void *)GetProcAddress(m, "PowerGetActiveScheme");
    pw.set_scheme  = (SetSchemeFn)(void *)GetProcAddress(m, "PowerSetActiveScheme");
    if (!pw.set_overlay) pw.get_overlay = NULL;
}

void battery_read(Battery *b)
{
    memset(b, 0, sizeof *b);
    b->minutes = -1;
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
        if (pw.enumerate(NULL, NULL, NULL, 16 /* ACCESS_SCHEME */, i, (UCHAR *)&g, &size) != ERROR_SUCCESS) break;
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
