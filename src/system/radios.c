/*
 * radios.c - the Wi-Fi and Bluetooth on/off switches, and paired Bluetooth
 * devices.
 *
 * The switches use Windows.Devices.Radios, the same WinRT API the Windows
 * quick settings use. C has no WinRT projection, so the few interfaces we
 * need are declared here by hand from their published IIDs and method
 * order, and combase.dll is loaded at run time. Every call runs on a short
 * worker thread because radio changes take a moment.
 *
 * Paired devices come from bluetoothapis.dll (also loaded at run time).
 */
#include "system.h"
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/* ---------- hand-written WinRT declarations ---------- */

typedef struct HSTR__ *HSTR;

typedef struct Insp Insp;
typedef struct InspVtbl {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(Insp *, REFIID, void **);
    ULONG   (STDMETHODCALLTYPE *AddRef)(Insp *);
    ULONG   (STDMETHODCALLTYPE *Release)(Insp *);
    HRESULT (STDMETHODCALLTYPE *GetIids)(Insp *, ULONG *, IID **);
    HRESULT (STDMETHODCALLTYPE *GetRuntimeClassName)(Insp *, HSTR *);
    HRESULT (STDMETHODCALLTYPE *GetTrustLevel)(Insp *, int *);
} InspVtbl;
struct Insp { const InspVtbl *v; };

typedef struct RadioStatics RadioStatics;
typedef struct RadioStaticsVtbl {
    InspVtbl base;
    HRESULT (STDMETHODCALLTYPE *GetRadiosAsync)(RadioStatics *, Insp **op);
    HRESULT (STDMETHODCALLTYPE *GetDeviceSelector)(RadioStatics *, HSTR *);
    HRESULT (STDMETHODCALLTYPE *FromIdAsync)(RadioStatics *, HSTR, Insp **op);
    HRESULT (STDMETHODCALLTYPE *RequestAccessAsync)(RadioStatics *, Insp **op);
} RadioStaticsVtbl;
struct RadioStatics { const RadioStaticsVtbl *v; };

typedef struct Radio Radio;
typedef struct RadioVtbl {
    InspVtbl base;
    HRESULT (STDMETHODCALLTYPE *SetStateAsync)(Radio *, int state, Insp **op);
    HRESULT (STDMETHODCALLTYPE *add_StateChanged)(Radio *, void *handler, INT64 *token);
    HRESULT (STDMETHODCALLTYPE *remove_StateChanged)(Radio *, INT64 token);
    HRESULT (STDMETHODCALLTYPE *get_State)(Radio *, int *state);
    HRESULT (STDMETHODCALLTYPE *get_Name)(Radio *, HSTR *name);
    HRESULT (STDMETHODCALLTYPE *get_Kind)(Radio *, int *kind);
} RadioVtbl;
struct Radio { const RadioVtbl *v; };

typedef struct AsyncOp AsyncOp;
typedef struct AsyncOpVtbl {
    InspVtbl base;
    HRESULT (STDMETHODCALLTYPE *put_Completed)(AsyncOp *, void *);
    HRESULT (STDMETHODCALLTYPE *get_Completed)(AsyncOp *, void **);
    HRESULT (STDMETHODCALLTYPE *GetResults)(AsyncOp *, void *result);
} AsyncOpVtbl;
struct AsyncOp { const AsyncOpVtbl *v; };

typedef struct AsyncInfo AsyncInfo;
typedef struct AsyncInfoVtbl {
    InspVtbl base;
    HRESULT (STDMETHODCALLTYPE *get_Id)(AsyncInfo *, UINT32 *);
    HRESULT (STDMETHODCALLTYPE *get_Status)(AsyncInfo *, int *);
    HRESULT (STDMETHODCALLTYPE *get_ErrorCode)(AsyncInfo *, HRESULT *);
    HRESULT (STDMETHODCALLTYPE *Cancel)(AsyncInfo *);
    HRESULT (STDMETHODCALLTYPE *Close)(AsyncInfo *);
} AsyncInfoVtbl;
struct AsyncInfo { const AsyncInfoVtbl *v; };

typedef struct VecView VecView;
typedef struct VecViewVtbl {
    InspVtbl base;
    HRESULT (STDMETHODCALLTYPE *GetAt)(VecView *, UINT32, void **);
    HRESULT (STDMETHODCALLTYPE *get_Size)(VecView *, UINT32 *);
} VecViewVtbl;
struct VecView { const VecViewVtbl *v; };

static const IID kIID_RadioStatics = {0x5fb6a12e,0x67cb,0x46ae,{0xaa,0xe9,0x65,0x91,0x9f,0x86,0xef,0xf4}};
static const IID kIID_AsyncInfo    = {0x00000036,0x0000,0x0000,{0xC0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};

typedef HRESULT (WINAPI *RoInitFn)(int);
typedef HRESULT (WINAPI *RoFactoryFn)(HSTR, REFIID, void **);
typedef HRESULT (WINAPI *MkStrFn)(LPCWSTR, UINT32, HSTR *);
typedef HRESULT (WINAPI *DelStrFn)(HSTR);

static struct {
    bool        tried, ok;
    RoInitFn    ro_init;
    RoFactoryFn ro_factory;
    MkStrFn     mk;
    DelStrFn    del;
} rt;

static bool rt_load(void)
{
    if (rt.tried) return rt.ok;
    rt.tried = true;
    HMODULE m = LoadLibraryW(L"combase.dll");
    if (!m) return false;
    rt.ro_init    = (RoInitFn)(void *)GetProcAddress(m, "RoInitialize");
    rt.ro_factory = (RoFactoryFn)(void *)GetProcAddress(m, "RoGetActivationFactory");
    rt.mk         = (MkStrFn)(void *)GetProcAddress(m, "WindowsCreateString");
    rt.del        = (DelStrFn)(void *)GetProcAddress(m, "WindowsDeleteString");
    rt.ok = rt.ro_init && rt.ro_factory && rt.mk && rt.del;
    return rt.ok;
}

/* wait for an async operation; true when it completed */
static bool await(Insp *op)
{
    AsyncInfo *info = NULL;
    if (FAILED(op->v->QueryInterface(op, &kIID_AsyncInfo, (void **)&info)) || !info) return false;
    int status = 0;
    for (int i = 0; i < 500; i++) {                       /* up to 10 s */
        if (FAILED(info->v->get_Status(info, &status))) { status = 3; break; }
        if (status != 0) break;
        Sleep(20);
    }
    if (status == 0) info->v->Cancel(info);
    info->v->base.Release((Insp *)info);
    return status == 1;
}

/* ---------- shared state ---------- */

static CRITICAL_SECTION lock;
static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
static int  state[4] = {-1, -1, -1, -1};                  /* by RadioKind */
static LONG busy;
static BtDevice bt[16];
static int      nbt;

static BOOL CALLBACK init_lock(PINIT_ONCE o, PVOID p, PVOID *c)
{
    (void)o; (void)p; (void)c;
    InitializeCriticalSection(&lock);
    return TRUE;
}

/* ---------- paired Bluetooth devices ---------- */

typedef struct {
    DWORD dwSize;
    BOOL fReturnAuthenticated, fReturnRemembered, fReturnUnknown, fReturnConnected, fIssueInquiry;
    UCHAR cTimeoutMultiplier;
    HANDLE hRadio;
} BtSearch;

typedef struct {
    DWORD dwSize;
    ULONGLONG Address;
    ULONG ulClassofDevice;
    BOOL fConnected, fRemembered, fAuthenticated;
    SYSTEMTIME stLastSeen, stLastUsed;
    WCHAR szName[248];
} BtInfo;

typedef HANDLE (WINAPI *BtFirstFn)(const BtSearch *, BtInfo *);
typedef BOOL   (WINAPI *BtNextFn)(HANDLE, BtInfo *);
typedef BOOL   (WINAPI *BtCloseFn)(HANDLE);

static void read_bt_devices(void)
{
    static HMODULE m;
    static bool tried;
    if (!tried) { tried = true; m = LoadLibraryW(L"bluetoothapis.dll"); }
    BtDevice found[16];
    int n = 0;
    if (m) {
        BtFirstFn first = (BtFirstFn)(void *)GetProcAddress(m, "BluetoothFindFirstDevice");
        BtNextFn  next  = (BtNextFn)(void *)GetProcAddress(m, "BluetoothFindNextDevice");
        BtCloseFn close = (BtCloseFn)(void *)GetProcAddress(m, "BluetoothFindDeviceClose");
        if (first && next && close) {
            BtSearch s = {0};
            s.dwSize = sizeof s;
            s.fReturnAuthenticated = s.fReturnRemembered = s.fReturnConnected = TRUE;
            BtInfo info;
            memset(&info, 0, sizeof info);
            info.dwSize = sizeof info;
            HANDLE h = first(&s, &info);
            if (h) {
                do {
                    if (n < 16 && info.szName[0]) {
                        wcsncpy(found[n].name, info.szName, 127);
                        found[n].name[127] = 0;
                        found[n].connected = info.fConnected != FALSE;
                        found[n].cls = info.ulClassofDevice;
                        n++;
                    }
                    memset(&info, 0, sizeof info);
                    info.dwSize = sizeof info;
                } while (next(h, &info));
                close(h);
            }
        }
    }
    EnterCriticalSection(&lock);
    memcpy(bt, found, sizeof(BtDevice) * (size_t)n);
    nbt = n;
    LeaveCriticalSection(&lock);
}

int bt_devices(BtDevice *out, int cap)
{
    InitOnceExecuteOnce(&once, init_lock, NULL, NULL);
    EnterCriticalSection(&lock);
    int n = nbt < cap ? nbt : cap;
    memcpy(out, bt, sizeof(BtDevice) * (size_t)n);
    LeaveCriticalSection(&lock);
    return n;
}

/* When WinRT lists no Bluetooth radio (older builds, some drivers), ask the
 * classic Bluetooth API whether a radio is present. It only finds a radio
 * that is switched on, so "present" means on here. */
typedef struct { DWORD dwSize; } BtRadioParams;
typedef HANDLE (WINAPI *BtFirstRadioFn)(const BtRadioParams *, HANDLE *);
typedef BOOL   (WINAPI *BtCloseRadioFn)(HANDLE);

static void bt_fallback(void)
{
    InitOnceExecuteOnce(&once, init_lock, NULL, NULL);
    EnterCriticalSection(&lock);
    int known = state[RADIO_BLUETOOTH];
    LeaveCriticalSection(&lock);
    if (known >= 0) return;
    static HMODULE m;
    if (!m) m = LoadLibraryW(L"bluetoothapis.dll");
    if (!m) return;
    BtFirstRadioFn first = (BtFirstRadioFn)(void *)GetProcAddress(m, "BluetoothFindFirstRadio");
    BtCloseRadioFn close = (BtCloseRadioFn)(void *)GetProcAddress(m, "BluetoothFindRadioClose");
    if (!first || !close) return;
    BtRadioParams p = { sizeof p };
    HANDLE radio = NULL;
    HANDLE f = first(&p, &radio);
    if (!f) return;
    if (radio) CloseHandle(radio);
    close(f);
    EnterCriticalSection(&lock);
    state[RADIO_BLUETOOTH] = 1;
    LeaveCriticalSection(&lock);
}

/* ---------- the worker ---------- */

typedef struct Job { int kind; int want; } Job;          /* want -1: only read */

static DWORD WINAPI worker(void *arg)
{
    Job job = *(Job *)arg;
    free(arg);
    if (!rt_load()) goto done;
    rt.ro_init(1);                                        /* multithreaded */

    HSTR cls = NULL;
    static const wchar_t kClass[] = L"Windows.Devices.Radios.Radio";
    if (FAILED(rt.mk(kClass, (UINT32)(sizeof kClass / sizeof kClass[0] - 1), &cls))) goto done;
    RadioStatics *st = NULL;
    HRESULT hr = rt.ro_factory(cls, &kIID_RadioStatics, (void **)&st);
    rt.del(cls);
    if (FAILED(hr) || !st) goto done;

    static LONG asked;                                    /* GetRadiosAsync can list nothing until access is asked once */
    if (job.want >= 0 || InterlockedExchange(&asked, 1) == 0) {
        Insp *acc = NULL;
        if (SUCCEEDED(st->v->RequestAccessAsync(st, &acc)) && acc) {
            await(acc);
            acc->v->Release(acc);
        }
    }

    Insp *op = NULL;
    int found[4] = {-1, -1, -1, -1};
    if (SUCCEEDED(st->v->GetRadiosAsync(st, &op)) && op) {
        if (await(op)) {
            VecView *list = NULL;
            ((AsyncOp *)op)->v->GetResults((AsyncOp *)op, &list);
            if (list) {
                UINT32 n = 0;
                list->v->get_Size(list, &n);
                for (UINT32 i = 0; i < n; i++) {
                    Radio *r = NULL;
                    if (FAILED(list->v->GetAt(list, i, (void **)&r)) || !r) continue;
                    int kind = 0, s = 0;
                    r->v->get_Kind(r, &kind);
                    if (kind == job.kind && job.want >= 0) {
                        Insp *set = NULL;
                        if (SUCCEEDED(r->v->SetStateAsync(r, job.want ? 1 : 2, &set)) && set) {
                            await(set);
                            set->v->Release(set);
                        }
                    }
                    r->v->get_State(r, &s);
                    if (kind >= 0 && kind < 4 && found[kind] != 1)
                        found[kind] = s == 1 ? 1 : 0;
                    r->v->base.Release((Insp *)r);
                }
                list->v->base.Release((Insp *)list);
            }
        }
        op->v->Release(op);
    }
    st->v->base.Release((Insp *)st);

    EnterCriticalSection(&lock);
    for (int k = 0; k < 4; k++) state[k] = found[k];
    LeaveCriticalSection(&lock);

done:
    bt_fallback();
    read_bt_devices();
    InterlockedExchange(&busy, 0);
    system_changed();
    return 0;
}

static void start(int kind, int want)
{
    InitOnceExecuteOnce(&once, init_lock, NULL, NULL);
    if (want < 0 && InterlockedCompareExchange(&busy, 1, 0) != 0) return;
    Job *j = malloc(sizeof *j);
    if (!j) return;
    j->kind = kind;
    j->want = want;
    HANDLE h = CreateThread(NULL, 0, worker, j, 0, NULL);
    if (h) CloseHandle(h);
    else free(j);
}

int radio_state(int kind)
{
    InitOnceExecuteOnce(&once, init_lock, NULL, NULL);
    if (kind < 0 || kind > 3) return -1;
    EnterCriticalSection(&lock);
    int s = state[kind];
    LeaveCriticalSection(&lock);
    return s;
}

void radio_refresh(void) { start(0, -1); }

void radio_set(int kind, bool on)
{
    InitOnceExecuteOnce(&once, init_lock, NULL, NULL);
    EnterCriticalSection(&lock);
    if (kind >= 0 && kind < 4 && state[kind] >= 0) state[kind] = on;   /* show it at once */
    LeaveCriticalSection(&lock);
    start(kind, on ? 1 : 0);
}
