#include "system.h"
#include "storage.h"
#include "cpu_model.h"
#include "app/app.h"
#include <winsock2.h>
#include <ws2ipdef.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <tlhelp32.h>
#include <psapi.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define HISTORY_PUSH(history, value) do { \
    memmove((history), (history) + 1, (STAT_HISTORY - 1) * sizeof *(history)); \
    (history)[STAT_HISTORY - 1] = (value); \
} while (0)

static CRITICAL_SECTION lock;
static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
static Stats cur;
static volatile LONG want, holds, running, use_gpu, use_net, use_nv, cpu_details, gpu_details, disk_details, interval = 1000;
static HANDLE wake_ev;

static void read_dimms(Stats *s)
{
    const DWORD provider = 0x52534d42u;
    UINT bytes = GetSystemFirmwareTable(provider, 0, NULL, 0);
    if (bytes < 8 || bytes > 1024u * 1024u) return;
    uint8_t *raw = malloc(bytes);
    if (!raw) return;
    UINT actual = GetSystemFirmwareTable(provider, 0, raw, bytes);
    if (actual <= bytes) s->dimm_count = memory_devices(raw, actual, s->dimms, STAT_DIMM_MAX);
    free(raw);
}

static void read_process_memory(Stats *s)
{
    s->process_count = 0;
    HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (list == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W row = {0};
    row.dwSize = sizeof row;
    if (Process32FirstW(list, &row)) do {
        if (!row.th32ProcessID) continue;
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, row.th32ProcessID);
        if (!h) continue;
        PROCESS_MEMORY_COUNTERS pm = {0};
        pm.cb = sizeof pm;
        BOOL ok = K32GetProcessMemoryInfo(h, &pm, sizeof pm);
        CloseHandle(h);
        if (!ok || !pm.WorkingSetSize) continue;
        int n = s->process_count, at = 0;
        while (at < n && s->processes[at].bytes >= pm.WorkingSetSize) at++;
        if (at >= STAT_PROCESS_MAX) continue;
        if (n < STAT_PROCESS_MAX) s->process_count = ++n;
        for (int i = n - 1; i > at; i--) s->processes[i] = s->processes[i - 1];
        s->processes[at].bytes = pm.WorkingSetSize;
        s->processes[at].pid = row.th32ProcessID;
        s->processes[at].path[0] = 0;
        wcsncpy(s->processes[at].name, row.szExeFile, ARRAYSIZE(s->processes[at].name) - 1);
        s->processes[at].name[ARRAYSIZE(s->processes[at].name) - 1] = 0;
    } while (Process32NextW(list, &row));
    CloseHandle(list);
    for (int i = 0; i < s->process_count; i++) {
        ProcessMemory *p = &s->processes[i];
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, p->pid);
        if (!process) continue;
        DWORD size = ARRAYSIZE(p->path);
        if (!QueryFullProcessImageNameW(process, 0, p->path, &size)) p->path[0] = 0;
        CloseHandle(process);
    }
}

static BOOL CALLBACK init_lock(PINIT_ONCE o, PVOID p, PVOID *c)
{
    (void)o; (void)p; (void)c;
    InitializeCriticalSection(&lock);
    wake_ev = CreateEventW(NULL, FALSE, FALSE, NULL);
    return TRUE;
}


static unsigned long long ft64(FILETIME f) { return ((unsigned long long)f.dwHighDateTime << 32) | f.dwLowDateTime; }

typedef int (__cdecl *NvInit)(void);
typedef int (__cdecl *NvCount)(unsigned int *);
typedef int (__cdecl *NvHandle)(unsigned int, void **);
typedef int (__cdecl *NvTemperature)(void *, unsigned int, unsigned int *);
typedef struct NvMemory { unsigned long long total, free, used; } NvMemory;
typedef int (__cdecl *NvGetMemory)(void *, NvMemory *);

typedef struct NvReader {
    HMODULE dll;
    void *device;
    NvInit shutdown;
    NvTemperature temperature;
    NvGetMemory memory;
    bool attempted;
} NvReader;

static void nv_open(NvReader *nv)
{
    nv->attempted = true;
    nv->dll = LoadLibraryExW(L"nvml.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!nv->dll) return;
    NvInit init = (NvInit)(void *)GetProcAddress(nv->dll, "nvmlInit_v2");
    NvInit shutdown = (NvInit)(void *)GetProcAddress(nv->dll, "nvmlShutdown");
    NvCount count = (NvCount)(void *)GetProcAddress(nv->dll, "nvmlDeviceGetCount_v2");
    NvHandle handle = (NvHandle)(void *)GetProcAddress(nv->dll, "nvmlDeviceGetHandleByIndex_v2");
    if (!init || !shutdown || !count || !handle || init() != 0) return;
    nv->shutdown = shutdown;
    unsigned int n = 0;
    if (count(&n) != 0 || n != 1 || handle(0, &nv->device) != 0) return;
    nv->temperature = (NvTemperature)(void *)GetProcAddress(nv->dll, "nvmlDeviceGetTemperature");
    nv->memory = (NvGetMemory)(void *)GetProcAddress(nv->dll, "nvmlDeviceGetMemoryInfo");
}

bool stats_has_nv(void)
{
    static LONG cached = -1;
    LONG v = InterlockedCompareExchange(&cached, -1, -1);
    if (v >= 0) return v != 0;
    LONG found = 0;
    DISPLAY_DEVICEW dd = { .cb = sizeof dd };
    for (DWORD i = 0; EnumDisplayDevicesW(NULL, i, &dd, 0); i++) {
        if (dd.StateFlags & DISPLAY_DEVICE_PRIMARY_DEVICE) {
            if (wcsstr(dd.DeviceString, L"NVIDIA")) {
                wchar_t path[MAX_PATH];
                UINT n = GetSystemDirectoryW(path, MAX_PATH);
                if (n && n + ARRAYSIZE(L"\\nvml.dll") < MAX_PATH) {
                    wcscpy(path + n, L"\\nvml.dll");
                    found = GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
                }
            }
            break;
        }
        dd.cb = sizeof dd;
    }
    InterlockedExchange(&cached, found);
    return found != 0;
}

static void nv_read(NvReader *nv, Stats *s)
{
    s->gpu_celsius = -1;
    s->vram_total = s->vram_used = 0;
    if (!wcsstr(s->gpu_name, L"NVIDIA")) return;
    if (!nv->attempted) nv_open(nv);
    if (!nv->device) return;
    unsigned int c;
    NvMemory m;
    if (nv->temperature && nv->temperature(nv->device, 0, &c) == 0 && c < 150) s->gpu_celsius = (int)c;
    if (nv->memory && nv->memory(nv->device, &m) == 0 && m.total && m.used <= m.total) {
        s->vram_total = m.total;
        s->vram_used = m.used;
    }
}

typedef struct CpuSample { DWORD pid; uint64_t born, time; } CpuSample;
#define CPU_SCAN_CAP 4096
typedef struct CpuDetailReader {
    CpuSample *prior, *next;
    size_t count;
    ULONGLONG at;
    PDH_HQUERY query;
    PDH_HCOUNTER threads;
    bool queried;
} CpuDetailReader;

static int compare_cpu_sample(const void *a, const void *b)
{
    DWORD x = ((const CpuSample *)a)->pid, y = ((const CpuSample *)b)->pid;
    return x < y ? -1 : x > y;
}

static void cpu_detail_close(CpuDetailReader *d)
{
    if (d->query) PdhCloseQuery(d->query);
    free(d->prior);
    free(d->next);
    memset(d, 0, sizeof(*d));
}

static void cpu_process_sample(CpuDetailReader *d, Stats *s, ULONGLONG now)
{
    HANDLE list = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (list == INVALID_HANDLE_VALUE) return;
    if (!d->prior) d->prior = malloc(CPU_SCAN_CAP * sizeof(*d->prior));
    if (!d->next) d->next = malloc(CPU_SCAN_CAP * sizeof(*d->next));
    if (!d->prior || !d->next) { CloseHandle(list); return; }
    PROCESSENTRY32W row = {0};
    row.dwSize = sizeof(row);
    size_t n = 0;
    unsigned threads = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    s->cpu_process_count = 0;
    if (Process32FirstW(list, &row)) do {
        if (!row.th32ProcessID) continue;
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, row.th32ProcessID);
        if (!process) continue;
        FILETIME born, exit_time, kernel, user;
        BOOL ok = GetProcessTimes(process, &born, &exit_time, &kernel, &user);
        CloseHandle(process);
        if (!ok) continue;
        CpuSample next = { row.th32ProcessID, ft64(born), ft64(kernel) + ft64(user) };
        d->next[n++] = next;
        if (!d->at || !d->count) continue;
        const CpuSample *prior = bsearch(&next, d->prior, d->count, sizeof(next), compare_cpu_sample);
        if (!prior || prior->born != next.born) continue;
        float pct = cpu_process_pct(prior->time, next.time, now - d->at, threads);
        if (pct <= 0.f) continue;
        int at = 0, count = s->cpu_process_count;
        while (at < count && s->cpu_processes[at].pct >= pct) at++;
        if (at >= STAT_PROCESS_MAX) continue;
        if (count < STAT_PROCESS_MAX) s->cpu_process_count = ++count;
        for (int j = count - 1; j > at; j--) s->cpu_processes[j] = s->cpu_processes[j - 1];
        ProcessCpu *entry = &s->cpu_processes[at];
        *entry = (ProcessCpu){0};
        entry->pct = pct;
        entry->pid = next.pid;
        entry->born = next.born;
        wcsncpy(entry->name, row.szExeFile, ARRAYSIZE(entry->name) - 1);
    } while (n < CPU_SCAN_CAP && Process32NextW(list, &row));
    CloseHandle(list);
    for (int j = 0; j < s->cpu_process_count; j++) {
        ProcessCpu *entry = &s->cpu_processes[j];
        HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry->pid);
        if (!process) continue;
        FILETIME born, exit_time, kernel, user;
        DWORD size = ARRAYSIZE(entry->path);
        if (GetProcessTimes(process, &born, &exit_time, &kernel, &user) && ft64(born) == entry->born)
            if (!QueryFullProcessImageNameW(process, 0, entry->path, &size)) entry->path[0] = 0;
        CloseHandle(process);
    }
    qsort(d->next, n, sizeof(*d->next), compare_cpu_sample);
    CpuSample *tmp = d->prior;
    d->prior = d->next;
    d->next = tmp;
    s->cpu_process_ready = d->at != 0 && n > 0;
    d->at = now;
    d->count = n;
}

static int compare_cpu_thread(const void *a, const void *b)
{
    const CpuThreadSample *x = a, *y = b;
    if (x->group != y->group) return x->group < y->group ? -1 : 1;
    return x->index < y->index ? -1 : x->index > y->index;
}

static void cpu_thread_sample(CpuDetailReader *d, Stats *s)
{
    if (!d->queried) {
        d->queried = true;
        if (PdhOpenQueryW(NULL, 0, &d->query) == ERROR_SUCCESS &&
            PdhAddEnglishCounterW(d->query, L"\\Processor Information(*)\\% Processor Time", 0,
                                  &d->threads) != ERROR_SUCCESS)
            d->threads = NULL;
    }
    if (!d->threads || PdhCollectQueryData(d->query) != ERROR_SUCCESS) return;
    DWORD bytes = 0, count = 0;
    PDH_STATUS status = PdhGetFormattedCounterArrayW(d->threads, PDH_FMT_DOUBLE, &bytes, &count, NULL);
    if (status != (PDH_STATUS)PDH_MORE_DATA || !bytes || bytes > (1u << 20)) return;
    PDH_FMT_COUNTERVALUE_ITEM_W *items = malloc(bytes);
    if (!items) return;
    if (PdhGetFormattedCounterArrayW(d->threads, PDH_FMT_DOUBLE, &bytes, &count, items) == ERROR_SUCCESS) {
        int n = 0;
        for (DWORD i = 0; i < count && n < STAT_CPU_THREADS_MAX; i++) {
            const PDH_FMT_COUNTERVALUE *v = &items[i].FmtValue;
            unsigned group, index;
            wchar_t extra;
            if ((v->CStatus != PDH_CSTATUS_VALID_DATA && v->CStatus != PDH_CSTATUS_NEW_DATA) ||
                !isfinite(v->doubleValue) || !items[i].szName ||
                swscanf(items[i].szName, L"%u,%u%lc", &group, &index, &extra) != 2) continue;
            s->cpu_threads[n++] = (CpuThreadSample){group, index, clampf((float)v->doubleValue, 0.f, 100.f)};
        }
        if (n) {
            qsort(s->cpu_threads, (size_t)n, sizeof(s->cpu_threads[0]), compare_cpu_thread);
            s->cpu_thread_count = n;
        }
    }
    free(items);
}

typedef struct Reader {
    unsigned long long idle, kernel, user;
    PDH_HQUERY q, qg;
    PDH_HCOUNTER gpu, disk;
    bool pdh, pdhg;
    float gpu_last;
    int tick;
    unsigned long long in, out;
    NvReader nv;
    CpuDetailReader cpu_detail;
    StorageReader *storage;
    ULONGLONG net_at;
} Reader;

static void read_names(Stats *s)
{
    DWORD sz = sizeof s->cpu_name;
    if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                     L"ProcessorNameString", RRF_RT_REG_SZ, NULL, s->cpu_name, &sz) != ERROR_SUCCESS)
        s->cpu_name[0] = 0;
    wchar_t *p = s->cpu_name;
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
    cpu_detail_close(&r->cpu_detail);
    storage_close(r->storage);
    if (r->pdh) PdhCloseQuery(r->q);
    if (r->pdhg) PdhCloseQuery(r->qg);
    if (r->nv.shutdown) r->nv.shutdown();
    if (r->nv.dll) FreeLibrary(r->nv.dll);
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
    double busy = (double)(dk + du - di) / (double)(dk + du);
    return (float)(busy * 100.0);
}

typedef struct GpuEngineKey { const wchar_t *suffix; int type; double sum; } GpuEngineKey;
typedef struct GpuProcessKey { DWORD pid; double sum; } GpuProcessKey;

static int gpu_engine_type(const wchar_t *suffix)
{
    static const wchar_t *const names[STAT_GPU_ENGINES] = { L"engtype_3D", L"engtype_Copy", L"engtype_VideoDecode", L"engtype_VideoEncode" };
    for (int i = 0; i < STAT_GPU_ENGINES; i++)
        if (wcsstr(suffix, names[i])) return i;
    return -1;
}

static void gpu_process_info(ProcessCpu *entry)
{
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, entry->pid);
    if (!process) { swprintf(entry->name, ARRAYSIZE(entry->name), L"PID %lu", entry->pid); return; }
    DWORD size = ARRAYSIZE(entry->path);
    if (!QueryFullProcessImageNameW(process, 0, entry->path, &size)) entry->path[0] = 0;
    CloseHandle(process);
    const wchar_t *base = wcsrchr(entry->path, L'\\');
    if (base) wcsncpy(entry->name, base + 1, ARRAYSIZE(entry->name) - 1);
    else swprintf(entry->name, ARRAYSIZE(entry->name), L"PID %lu", entry->pid);
}

static void gpu_details_fill(const PDH_FMT_COUNTERVALUE_ITEM_W *items, DWORD count, const wchar_t *luid, Stats *s)
{
    static const wchar_t *const labels[STAT_GPU_ENGINES] = { L"3D", L"Copy", L"Video decode", L"Video encode" };
    GpuEngineKey engines[64];
    GpuProcessKey processes[256];
    int ne = 0, np = 0;
    for (DWORD i = 0; i < count; i++) {
        const wchar_t *name = items[i].szName;
        if (!name || !wcsstr(name, luid)) continue;
        const PDH_FMT_COUNTERVALUE *v = &items[i].FmtValue;
        if ((v->CStatus != PDH_CSTATUS_VALID_DATA && v->CStatus != PDH_CSTATUS_NEW_DATA) || !isfinite(v->doubleValue)) continue;
        const wchar_t *suffix = wcsstr(name, L"_eng_");
        unsigned pid = 0;
        if (swscanf(name, L"pid_%u", &pid) == 1) {
            int at = -1;
            for (int k = 0; k < np; k++) if (processes[k].pid == pid) at = k;
            if (at < 0 && np < (int)ARRAYSIZE(processes)) { at = np++; processes[at] = (GpuProcessKey){pid, 0.0}; }
            if (at >= 0) processes[at].sum += v->doubleValue;
        }
        if (!suffix) continue;
        int at = -1;
        for (int k = 0; k < ne; k++) if (!wcscmp(engines[k].suffix, suffix)) at = k;
        if (at < 0 && ne < (int)ARRAYSIZE(engines)) { at = ne++; engines[at] = (GpuEngineKey){suffix, gpu_engine_type(suffix), 0.0}; }
        if (at >= 0) engines[at].sum += v->doubleValue;
    }
    for (int t = 0; t < STAT_GPU_ENGINES; t++) {
        double best = 0.0;
        for (int k = 0; k < ne; k++) if (engines[k].type == t && engines[k].sum > best) best = engines[k].sum;
        s->gpu_engines[t] = (GpuEngineSample){labels[t], clampf((float)best, 0.f, 100.f)};
    }
    s->gpu_process_count = 0;
    for (int k = 0; k < np; k++) {
        float pct = clampf((float)processes[k].sum, 0.f, 100.f);
        if (pct < 0.05f) continue;
        int at = 0, n = s->gpu_process_count;
        while (at < n && s->gpu_processes[at].pct >= pct) at++;
        if (at >= STAT_PROCESS_MAX) continue;
        if (n < STAT_PROCESS_MAX) s->gpu_process_count = ++n;
        for (int j = n - 1; j > at; j--) s->gpu_processes[j] = s->gpu_processes[j - 1];
        s->gpu_processes[at] = (ProcessCpu){0};
        s->gpu_processes[at].pid = processes[k].pid;
        s->gpu_processes[at].pct = pct;
    }
    for (int k = 0; k < s->gpu_process_count; k++) gpu_process_info(&s->gpu_processes[k]);
}

static float read_gpu(Reader *r, Stats *details)
{
    if (!r->gpu) return -1.f;
    DWORD bytes = 0, count = 0;
    if (PdhGetFormattedCounterArrayW(r->gpu, PDH_FMT_DOUBLE, &bytes, &count, NULL) != (PDH_STATUS)PDH_MORE_DATA) return -1.f;
    PDH_FMT_COUNTERVALUE_ITEM_W *items = (PDH_FMT_COUNTERVALUE_ITEM_W *)malloc(bytes);
    if (!items) return -1.f;
    float best = -1.f;
    if (PdhGetFormattedCounterArrayW(r->gpu, PDH_FMT_DOUBLE, &bytes, &count, items) == ERROR_SUCCESS) {
        typedef struct { const wchar_t *key; double sum; } Eng;
        Eng eng[16];
        int ne = 0, best_at = -1;
        for (DWORD i = 0; i < count; i++) {
            if (items[i].FmtValue.CStatus != PDH_CSTATUS_VALID_DATA && items[i].FmtValue.CStatus != PDH_CSTATUS_NEW_DATA)
                continue;
            const wchar_t *key = wcsstr(items[i].szName, L"luid_");
            if (!key) key = items[i].szName;
            int at = -1;
            for (int e = 0; e < ne; e++)
                if (!wcscmp(eng[e].key, key)) { at = e; break; }
            if (at < 0) {
                if (ne == (int)ARRAYSIZE(eng)) continue;
                at = ne++;
                eng[at].key = key;
                eng[at].sum = 0.0;
            }
            eng[at].sum += items[i].FmtValue.doubleValue;
        }
        for (int e = 0; e < ne; e++)
            if (eng[e].sum > best) { best = (float)eng[e].sum; best_at = e; }
        if (details && best_at >= 0) {
            wchar_t luid[32] = {0};
            wcsncpy(luid, eng[best_at].key, 26);
            gpu_details_fill(items, count, luid, details);
        }
    }
    free(items);
    return best > 100.f ? 100.f : best;
}

static float read_disk(Reader *r)
{
    if (!r->disk) return -1.f;
    PDH_FMT_COUNTERVALUE v;
    if (PdhGetFormattedCounterValue(r->disk, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, NULL, &v) != ERROR_SUCCESS ||
        (v.CStatus != PDH_CSTATUS_VALID_DATA && v.CStatus != PDH_CSTATUS_NEW_DATA)) return -1.f;
    double busy = 100.0 - v.doubleValue;
    return (float)(busy < 0.0 ? 0.0 : busy > 100.0 ? 100.0 : busy);
}

static void read_net(Reader *r, Stats *s)
{
    s->net_down = s->net_up = 0.0;
    s->net_valid = false;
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
        s->net_down = (double)(in - r->in) / secs;
        s->net_up = (double)(out - r->out) / secs;
    }
    r->in = in;
    r->out = out;
    r->net_at = now;
    s->net_valid = true;
    s->net_bytes_in = in;
    s->net_bytes_out = out;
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
    s.gpu_celsius = -1;
    s.vram_total = s.vram_used = 0;
    if (InterlockedCompareExchange(&use_net, 0, 0)) read_net(&r, &s);
    WaitForSingleObject(wake_ev, 300);
    ULONGLONG process_at = 0;
    bool dimms_read = false;
    while (active()) {
        if (r.pdh) PdhCollectQueryData(r.q);
        float cpu = read_cpu(&r);
        MEMORYSTATUSEX ms = {0};
        ms.dwLength = sizeof ms;
        bool ram_ok = GlobalMemoryStatusEx(&ms) && ms.ullTotalPhys >= ms.ullAvailPhys;
        s.ram_total = ram_ok ? ms.ullTotalPhys : 0;
        s.ram_used = ram_ok ? ms.ullTotalPhys - ms.ullAvailPhys : 0;
        wchar_t root[MAX_PATH] = L"C:\\";
        if (GetWindowsDirectoryW(root, MAX_PATH) >= 3) root[3] = 0;
        ULARGE_INTEGER fa, tot, fr;
        s.disk_total = s.disk_free = 0;
        if (GetDiskFreeSpaceExW(root, &fa, &tot, &fr) && fr.QuadPart <= tot.QuadPart) {
            s.disk_free = fr.QuadPart;
            s.disk_total = tot.QuadPart;
        }
        s.pct[STAT_CPU] = cpu;
        s.pct[STAT_RAM] = s.ram_total ? (float)((double)s.ram_used * 100.0 / (double)s.ram_total) : -1.f;
        bool held = InterlockedCompareExchange(&holds, 0, 0) > 0;
        bool gpu_shown = held || InterlockedCompareExchange(&use_gpu, 0, 0);
        ULONGLONG now = GetTickCount64();
        if (InterlockedCompareExchange(&cpu_details, 0, 0)) {
            if (!r.cpu_detail.at || now - r.cpu_detail.at >= 950) {
                cpu_process_sample(&r.cpu_detail, &s, now);
                cpu_thread_sample(&r.cpu_detail, &s);
            }
        } else if (r.cpu_detail.queried || r.cpu_detail.prior || r.cpu_detail.next) {
            cpu_detail_close(&r.cpu_detail);
            s.cpu_process_ready = false;
            s.cpu_process_count = s.cpu_thread_count = 0;
        }
        if (InterlockedCompareExchange(&disk_details, 0, 0)) {
            if (!r.storage) r.storage = storage_open();
            s.disk_count = storage_sample(r.storage, s.disks, STORAGE_DISK_MAX, r.tick % 10 == 0);
        } else if (r.storage) {
            storage_close(r.storage);
            r.storage = NULL;
            s.disk_count = 0;
        }
        if (!InterlockedCompareExchange(&gpu_details, 0, 0)) s.gpu_process_count = 0;
        if (held && !dimms_read) { read_dimms(&s); dimms_read = true; }
        if (held && (!process_at || now - process_at >= 5000)) {
            read_process_memory(&s);
            process_at = now;
        } else if (!held && process_at) {
            process_at = 0;
            s.process_count = 0;
        }
        if (r.gpu && gpu_shown && (held || (r.tick & 1) == 0)) {
            PdhCollectQueryData(r.qg);
            r.gpu_last = read_gpu(&r, InterlockedCompareExchange(&gpu_details, 0, 0) ? &s : NULL);
        }
        if (InterlockedCompareExchange(&use_nv, 0, 0)) {
            if (r.tick % 4 == 0 || !r.nv.attempted) nv_read(&r.nv, &s);
        } else {
            s.gpu_celsius = -1;
            s.vram_total = s.vram_used = 0;
        }
        r.tick++;
        s.pct[STAT_GPU] = r.gpu ? (gpu_shown ? r.gpu_last : s.pct[STAT_GPU]) : -1.f;
        s.pct[STAT_DISK] = read_disk(&r);
        if (held || InterlockedCompareExchange(&use_net, 0, 0)) read_net(&r, &s);
        else { s.net_down = s.net_up = 0.0; s.net_valid = false; }
        for (int k = 0; k < STAT_COUNT; k++) HISTORY_PUSH(s.hist[k], s.pct[k] < 0.f ? 0.f : s.pct[k]);
        HISTORY_PUSH(s.net_hist_down, s.net_down);
        HISTORY_PUSH(s.net_hist_up, s.net_up);
        if (s.nhist < STAT_HISTORY) s.nhist++;
        s.valid = true;
        EnterCriticalSection(&lock);
        cur = s;
        LeaveCriticalSection(&lock);
        usage_changed();
        DWORD ms_wait = (DWORD)InterlockedCompareExchange(&interval, 0, 0);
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

void stats_want(bool on, bool gpu, bool net, bool nv_telemetry, int interval_ms)
{
    LONG ms = interval_ms >= 500 && interval_ms <= 5000 ? interval_ms : 1000;
    bool changed = InterlockedExchange(&use_gpu, gpu ? 1 : 0) != (gpu ? 1 : 0);
    changed |= InterlockedExchange(&use_net, net ? 1 : 0) != (net ? 1 : 0);
    changed |= InterlockedExchange(&use_nv, nv_telemetry ? 1 : 0) != (nv_telemetry ? 1 : 0);
    changed |= InterlockedExchange(&interval, ms) != ms;
    changed |= InterlockedExchange(&want, on ? 1 : 0) != (on ? 1 : 0);
    update();
    if (changed && wake_ev) SetEvent(wake_ev);
}

bool stats_held(void) { return holds > 0; }

void stats_cpu_details(bool on)
{
    if (InterlockedExchange(&cpu_details, on ? 1 : 0) != (on ? 1 : 0) && wake_ev) SetEvent(wake_ev);
}

void stats_gpu_details(bool on)
{
    if (InterlockedExchange(&gpu_details, on ? 1 : 0) != (on ? 1 : 0) && wake_ev) SetEvent(wake_ev);
}

void stats_disk_details(bool on)
{
    if (InterlockedExchange(&disk_details, on ? 1 : 0) != (on ? 1 : 0) && wake_ev) SetEvent(wake_ev);
}

void stats_hold(bool on)
{
    InterlockedAdd(&holds, on ? 1 : -1);
    if (holds < 0) InterlockedExchange(&holds, 0);
    update();
    if (wake_ev) SetEvent(wake_ev);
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
