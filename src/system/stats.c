/*
 * stats.c - the usage monitor: processor, memory, graphics, disk and network.
 *
 * Readings come from what Windows itself keeps: GetSystemTimes (CPU),
 * GlobalMemoryStatusEx (RAM), the performance counters through PDH (GPU
 * engines, as Task Manager shows them, and disk activity) and GetIfTable2
 * (network bytes). They are read on one low-priority thread, only while the
 * menu bar, the tray icon or the usage panel shows them; otherwise no thread
 * runs at all.
 */
#include "system.h"
#include "app/app.h"
#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static CRITICAL_SECTION lock;
static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
static Stats cur;
static volatile LONG want, holds, running;
static HANDLE wake_ev;

static BOOL CALLBACK init_lock(PINIT_ONCE o, PVOID p, PVOID *c)
{
    (void)o; (void)p; (void)c;
    InitializeCriticalSection(&lock);
    wake_ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    return TRUE;
}

/* ---------- readers ---------- */

static unsigned long long ft64(FILETIME f) { return ((unsigned long long)f.dwHighDateTime << 32) | f.dwLowDateTime; }

typedef struct Reader {
    unsigned long long idle, kernel, user;
    PDH_HQUERY q, qg;                 /* the GPU has its own query: it is the costly one */
    PDH_HCOUNTER gpu, disk;
    bool pdh, pdhg;
    float gpu_last;
    int tick;
    unsigned long long in, out;
    ULONGLONG net_at;
} Reader;

static void read_names(Stats *s)
{
    DWORD sz = sizeof s->cpu_name;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                     L"ProcessorNameString", RRF_RT_REG_SZ, NULL, s->cpu_name, &sz) != ERROR_SUCCESS)
        s->cpu_name[0] = 0;
    wchar_t *p = s->cpu_name;                    /* trim the padding some CPUs report */
    while (*p == L' ') p++;
    if (p != s->cpu_name) memmove(s->cpu_name, p, (wcslen(p) + 1) * sizeof(wchar_t));
    DISPLAY_DEVICEW dd;
    memset(&dd, 0, sizeof dd);
    dd.cb = sizeof dd;
    for (DWORD i = 0; EnumDisplayDevicesW(NULL, i, &dd, 0); i++) {
        if (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) {
            wcsncpy(s->gpu_name, dd.DeviceString, 95);
            s->gpu_name[95] = 0;
            break;
        }
        dd.cb = sizeof dd;
    }
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    s->cores = (int)si.dwNumberOfProcessors;
}

static void reader_open(Reader *r)
{
    memset(r, 0, sizeof *r);
    r->gpu_last = -1.f;
    if (PdhOpenQueryW(NULL, 0, &r->qg) == ERROR_SUCCESS) {
        r->pdhg = true;
        if (PdhAddEnglishCounterW(r->qg, L"\\GPU Engine(*)\\Utilization Percentage", 0, &r->gpu) != ERROR_SUCCESS)
            r->gpu = NULL;
        else PdhCollectQueryData(r->qg);
    }
    if (PdhOpenQueryW(NULL, 0, &r->q) == ERROR_SUCCESS) {
        r->pdh = true;
        if (PdhAddEnglishCounterW(r->q, L"\\PhysicalDisk(_Total)\\% Idle Time", 0, &r->disk) != ERROR_SUCCESS)
            r->disk = NULL;
        PdhCollectQueryData(r->q);
    }
}

static void reader_close(Reader *r)
{
    if (r->pdh) PdhCloseQuery(r->q);
    if (r->pdhg) PdhCloseQuery(r->qg);
    memset(r, 0, sizeof *r);
}

static float read_cpu(Reader *r)
{
    FILETIME fi, fk, fu;
    if (!GetSystemTimes(&fi, &fk, &fu)) return -1.f;
    unsigned long long i = ft64(fi), k = ft64(fk), u = ft64(fu);
    unsigned long long di = i - r->idle, dk = k - r->kernel, du = u - r->user;
    bool first = !r->kernel;
    r->idle = i; r->kernel = k; r->user = u;
    if (first || dk + du == 0) return -1.f;
    double busy = (double)(dk + du - di) / (double)(dk + du);   /* kernel time includes idle */
    return (float)(busy * 100.0);
}

/* Task Manager's figure: the busiest engine, each engine summed over processes */
static float read_gpu(Reader *r)
{
    if (!r->gpu) return -1.f;
    DWORD bytes = 0, count = 0;
    if (PdhGetFormattedCounterArrayW(r->gpu, PDH_FMT_DOUBLE, &bytes, &count, NULL) != (PDH_STATUS)PDH_MORE_DATA) return 0.f;
    PDH_FMT_COUNTERVALUE_ITEM_W *items = (PDH_FMT_COUNTERVALUE_ITEM_W *)malloc(bytes);
    if (!items) return -1.f;
    float best = 0.f;
    if (PdhGetFormattedCounterArrayW(r->gpu, PDH_FMT_DOUBLE, &bytes, &count, items) == ERROR_SUCCESS) {
        typedef struct { const wchar_t *key; double sum; } Eng;
        Eng *eng = (Eng *)calloc(count ? count : 1, sizeof *eng);
        int ne = 0;
        for (DWORD i = 0; eng && i < count; i++) {
            if (items[i].FmtValue.CStatus != PDH_CSTATUS_VALID_DATA && items[i].FmtValue.CStatus != PDH_CSTATUS_NEW_DATA)
                continue;
            const wchar_t *key = wcsstr(items[i].szName, L"luid_");
            if (!key) key = items[i].szName;
            int at = -1;
            for (int e = 0; e < ne; e++)
                if (!wcscmp(eng[e].key, key)) { at = e; break; }
            if (at < 0) { at = ne++; eng[at].key = key; eng[at].sum = 0.0; }
            eng[at].sum += items[i].FmtValue.doubleValue;
        }
        for (int e = 0; e < ne; e++)
            if (eng[e].sum > best) best = (float)eng[e].sum;
        free(eng);
    }
    free(items);
    return best > 100.f ? 100.f : best;
}

static float read_disk(Reader *r)
{
    if (!r->disk) return -1.f;
    PDH_FMT_COUNTERVALUE v;
    if (PdhGetFormattedCounterValue(r->disk, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, NULL, &v) != ERROR_SUCCESS) return 0.f;
    double busy = 100.0 - v.doubleValue;
    return (float)(busy < 0.0 ? 0.0 : busy > 100.0 ? 100.0 : busy);
}

static void read_net(Reader *r, double *down, double *up)
{
    *down = *up = 0.0;
    MIB_IF_TABLE2 *t = NULL;
    if (GetIfTable2(&t) != NO_ERROR || !t) return;
    unsigned long long in = 0, out = 0;
    for (ULONG i = 0; i < t->NumEntries; i++) {
        MIB_IF_ROW2 *row = &t->Table[i];
        if (!row->InterfaceAndOperStatusFlags.HardwareInterface || row->InterfaceAndOperStatusFlags.FilterInterface) continue;
        if (row->Type == IF_TYPE_SOFTWARE_LOOPBACK || row->OperStatus != IfOperStatusUp) continue;
        in += row->InOctets;
        out += row->OutOctets;
    }
    FreeMibTable(t);
    ULONGLONG now = GetTickCount64();
    if (r->net_at && now > r->net_at && in >= r->in && out >= r->out) {
        double secs = (double)(now - r->net_at) / 1000.0;
        *down = (double)(in - r->in) / secs;
        *up = (double)(out - r->out) / secs;
    }
    r->in = in;
    r->out = out;
    r->net_at = now;
}

static void push(float *h, float v)
{
    memmove(h, h + 1, (STAT_HISTORY - 1) * sizeof *h);
    h[STAT_HISTORY - 1] = v;
}

static void pushd(double *h, double v)
{
    memmove(h, h + 1, (STAT_HISTORY - 1) * sizeof *h);
    h[STAT_HISTORY - 1] = v;
}

static bool active(void) { return want || holds > 0; }

static DWORD WINAPI thread(void *arg)
{
    (void)arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    Reader r;
    reader_open(&r);
    Stats s;
    EnterCriticalSection(&lock);
    s = cur;
    LeaveCriticalSection(&lock);
    if (!s.cpu_name[0]) read_names(&s);
    read_cpu(&r);
    double d, u;
    read_net(&r, &d, &u);
    WaitForSingleObject(wake_ev, 300);              /* a first reading soon */
    while (active()) {
        if (r.pdh) PdhCollectQueryData(r.q);
        float cpu = read_cpu(&r);
        MEMORYSTATUSEX ms;
        ms.dwLength = sizeof ms;
        GlobalMemoryStatusEx(&ms);
        s.ram_total = ms.ullTotalPhys;
        s.ram_used = ms.ullTotalPhys - ms.ullAvailPhys;
        wchar_t root[MAX_PATH] = L"C:\\";
        if (GetWindowsDirectoryW(root, MAX_PATH) >= 3) root[3] = 0;
        ULARGE_INTEGER fa, tot, fr;
        if (GetDiskFreeSpaceExW(root, &fa, &tot, &fr)) {
            s.disk_free = fr.QuadPart;
            s.disk_total = tot.QuadPart;
        }
        s.pct[STAT_CPU] = cpu < 0.f ? 0.f : cpu;
        s.pct[STAT_RAM] = ms.ullTotalPhys ? (float)((double)s.ram_used * 100.0 / (double)ms.ullTotalPhys) : 0.f;
        /* the GPU counter lists every engine of every process, so it is read
           only when something shows it: each time while the Activity panel is
           open, every other time for the menu bar or tray */
        bool gpu_shown = holds > 0 || (app.cfg.st_gpu && (app.cfg.st_menubar || app.cfg.st_tray));
        if (r.gpu && gpu_shown && (holds > 0 || (r.tick & 1) == 0)) {
            PdhCollectQueryData(r.qg);
            r.gpu_last = read_gpu(&r);
        }
        r.tick++;
        s.pct[STAT_GPU] = r.gpu ? (gpu_shown ? r.gpu_last : s.pct[STAT_GPU]) : -1.f;
        s.pct[STAT_DISK] = read_disk(&r);
        read_net(&r, &s.net_down, &s.net_up);
        for (int k = 0; k < STAT_COUNT; k++) push(s.hist[k], s.pct[k] < 0.f ? 0.f : s.pct[k]);
        pushd(s.net_hist_down, s.net_down);
        pushd(s.net_hist_up, s.net_up);
        if (s.nhist < STAT_HISTORY) s.nhist++;
        s.valid = true;
        EnterCriticalSection(&lock);
        cur = s;
        LeaveCriticalSection(&lock);
        usage_changed();
        DWORD ms_wait = (DWORD)(app.cfg.st_interval < 500.f ? 1000.f : app.cfg.st_interval);
        WaitForSingleObject(wake_ev, ms_wait);
    }
    reader_close(&r);
    InterlockedExchange(&running, 0);
    return 0;
}

static void update(void)
{
    InitOnceExecuteOnce(&once, init_lock, NULL, NULL);
    if (active() && InterlockedCompareExchange(&running, 1, 0) == 0) {
        HANDLE h = CreateThread(NULL, 0, thread, NULL, 0, NULL);
        if (h) CloseHandle(h);
        else InterlockedExchange(&running, 0);
    } else if (!active() && wake_ev) {
        SetEvent(wake_ev);
    }
}

void stats_want(bool on)
{
    if ((want != 0) == on) return;
    InterlockedExchange(&want, on ? 1 : 0);
    update();
}

bool stats_held(void) { return holds > 0; }

void stats_hold(bool on)
{
    InterlockedAdd(&holds, on ? 1 : -1);
    if (holds < 0) InterlockedExchange(&holds, 0);
    update();
}

void stats_get(Stats *out)
{
    InitOnceExecuteOnce(&once, init_lock, NULL, NULL);
    EnterCriticalSection(&lock);
    *out = cur;
    LeaveCriticalSection(&lock);
}

void stats_shutdown(void)
{
    InterlockedExchange(&want, 0);
    InterlockedExchange(&holds, 0);
    if (wake_ev) SetEvent(wake_ev);
}

void stats_rate_text(double b, wchar_t *out, int cap)
{
    if (b >= 1e9) swprintf(out, cap, L"%.1f GB/s", b / 1e9);
    else if (b >= 1e6) swprintf(out, cap, L"%.1f MB/s", b / 1e6);
    else if (b >= 1e3) swprintf(out, cap, L"%.0f KB/s", b / 1e3);
    else swprintf(out, cap, L"%.0f B/s", b);
}

void stats_size_text(unsigned long long b, wchar_t *out, int cap)
{
    double g = (double)b / (1024.0 * 1024.0 * 1024.0);
    if (g >= 1000.0) swprintf(out, cap, L"%.1f TB", g / 1024.0);
    else if (g >= 10.0) swprintf(out, cap, L"%.0f GB", g);
    else swprintf(out, cap, L"%.1f GB", g);
}
