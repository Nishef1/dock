#include "system.h"
#include <setupapi.h>
#include <bluetoothleapis.h>
#include <cfgmgr32.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>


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

static bool await(Insp *op)
{
    AsyncInfo *info = NULL;
    if (FAILED(op->v->QueryInterface(op, &kIID_AsyncInfo, (void **)&info)) || !info) return false;
    int status = 0;
    for (int i = 0; i < 500; i++) {
        if (FAILED(info->v->get_Status(info, &status))) { status = 3; break; }
        if (status != 0) break;
        Sleep(20);
    }
    if (status == 0) info->v->Cancel(info);
    info->v->base.Release((Insp *)info);
    return status == 1;
}


static CRITICAL_SECTION lock;
static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
static int  state[4] = {-1, -1, -1, -1};
static LONG busy;
static BtDevice bt[BT_DEVICE_LIMIT];
static int      nbt;

static BOOL CALLBACK init_lock(PINIT_ONCE o, PVOID p, PVOID *c)
{
    (void)o; (void)p; (void)c;
    InitializeCriticalSection(&lock);
    return TRUE;
}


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

static const GUID battery_service = {0x0000180f,0,0x1000,{0x80,0,0,0x80,0x5f,0x9b,0x34,0xfb}};
static const GUID battery_level = {0x00002a19,0,0x1000,{0x80,0,0,0x80,0x5f,0x9b,0x34,0xfb}};
typedef HRESULT (WINAPI *BtChars)(HANDLE, PBTH_LE_GATT_SERVICE, USHORT,
                                     PBTH_LE_GATT_CHARACTERISTIC, USHORT *, ULONG);
typedef HRESULT (WINAPI *BtValue)(HANDLE, PBTH_LE_GATT_CHARACTERISTIC, ULONG,
                                    PBTH_LE_GATT_CHARACTERISTIC_VALUE, USHORT *, ULONG);

static uint64_t instance_bt_address(const wchar_t *id)
{
    for (const wchar_t *p = id; *p; p++) {
        if (_wcsnicmp(p, L"DEV_", 4)) continue;
        uint64_t address = 0;
        int i = 0;
        for (; i < 12; i++) {
            wchar_t digit = p[4+i];
            unsigned n = digit >= L'0' && digit <= L'9' ? (unsigned)(digit-L'0') :
                         digit >= L'a' && digit <= L'f' ? (unsigned)(digit-L'a'+10) :
                         digit >= L'A' && digit <= L'F' ? (unsigned)(digit-L'A'+10) : 16u;
            if (n >= 16) break;
            address = address*16u+n;
        }
        if (i == 12 && (!p[16] || p[16] == L'\\' || p[16] == L'&' || p[16] == L'_')) return address;
    }
    return 0;
}

static int get_battery_characteristic(HANDLE h, BtChars chars, BtValue value)
{
    BTH_LE_GATT_CHARACTERISTIC list[16];
    USHORT count = 0;
    if (FAILED(chars(h, NULL, ARRAYSIZE(list), list, &count, BLUETOOTH_GATT_FLAG_NONE))) return -1;
    for (USHORT i = 0; i < count && i < ARRAYSIZE(list); i++) {
        const BTH_LE_UUID *id = &list[i].CharacteristicUuid;
        bool matched = id->IsShortUuid ? id->Value.ShortUuid == 0x2a19 :
                                         IsEqualGUID(&id->Value.LongUuid, &battery_level);
        if (!matched || !list[i].IsReadable) continue;
        union { BTH_LE_GATT_CHARACTERISTIC_VALUE value; BYTE space[32]; } battery = {0};
        USHORT size = 0;
        if (SUCCEEDED(value(h, &list[i], sizeof battery, &battery.value, &size,
                            BLUETOOTH_GATT_FLAG_FORCE_READ_FROM_CACHE)) &&
            size >= 5 && battery.value.DataSize == 1 && battery.value.Data[0] <= 100)
            return battery.value.Data[0];
    }
    return -1;
}

static int read_bt_batteries(BtDevice *out, int n, int cap)
{
    HMODULE lib = LoadLibraryExW(L"BluetoothApis.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!lib) return n;
    BtChars chars = (BtChars)(void *)GetProcAddress(lib, "BluetoothGATTGetCharacteristics");
    BtValue value = (BtValue)(void *)GetProcAddress(lib, "BluetoothGATTGetCharacteristicValue");
    if (chars && value) {
        HDEVINFO set = SetupDiGetClassDevsW(&battery_service, NULL, NULL, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
        if (set != INVALID_HANDLE_VALUE) {
            for (DWORD i = 0; i < 96; i++) {
                SP_DEVICE_INTERFACE_DATA it = {0};
                it.cbSize = sizeof it;
                if (!SetupDiEnumDeviceInterfaces(set, NULL, &battery_service, i, &it)) break;
                DWORD bytes = 0;
                SetupDiGetDeviceInterfaceDetailW(set, &it, NULL, 0, &bytes, NULL);
                if (bytes < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W) || bytes > 8192) continue;
                SP_DEVICE_INTERFACE_DETAIL_DATA_W *detail = malloc(bytes);
                if (!detail) break;
                detail->cbSize = sizeof *detail;
                SP_DEVINFO_DATA dev = {0};
                dev.cbSize = sizeof dev;
                wchar_t instance[512];
                if (SetupDiGetDeviceInterfaceDetailW(set, &it, detail, bytes, NULL, &dev) &&
                    SetupDiGetDeviceInstanceIdW(set, &dev, instance, ARRAYSIZE(instance), NULL)) {
                    uint64_t address = instance_bt_address(instance);
                    if (address) {
                        int j = 0;
                        while (j < n && out[j].address != address) j++;
                        if (j < n || n < cap) {
                            HANDLE h = CreateFileW(detail->DevicePath, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                                   NULL, OPEN_EXISTING, 0, NULL);
                            int level = h != INVALID_HANDLE_VALUE ? get_battery_characteristic(h, chars, value) : -1;
                            if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
                            if (level >= 0 && j < n && (out[j].battery < 0 || level < out[j].battery))
                                out[j].battery = level;
                            else if (level >= 0 && j == n) {
                                DEVINST parent;
                                BtDevice device = {.address = address, .battery = level};
                                ULONG length = sizeof device.name;
                                if (CM_Get_Parent(&parent, dev.DevInst, 0) == CR_SUCCESS &&
                                    CM_Get_DevNode_Registry_PropertyW(parent, CM_DRP_FRIENDLYNAME, NULL, device.name,
                                                                    &length, 0) == CR_SUCCESS && device.name[0]) {
                                    device.name[ARRAYSIZE(device.name)-1] = 0;
                                    out[n++] = device;
                                }
                            }
                        }
                    }
                }
                free(detail);
            }
            SetupDiDestroyDeviceInfoList(set);
        }
    }
    FreeLibrary(lib);
    return n;
}

static void read_bt_devices(bool batteries)
{
    static HMODULE m;
    static bool tried;
    if (!tried) { tried = true; m = LoadLibraryW(L"bluetoothapis.dll"); }
    BtDevice found[BT_DEVICE_LIMIT];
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
                    if (n < (int)ARRAYSIZE(found) && info.szName[0]) {
                        wcsncpy(found[n].name, info.szName, 127);
                        found[n].name[127] = 0;
                        found[n].connected = info.fConnected != FALSE;
                        found[n].cls = info.ulClassofDevice;
                        found[n].address = info.Address;
                        found[n].battery = -1;
                        n++;
                    }
                    memset(&info, 0, sizeof info);
                    info.dwSize = sizeof info;
                } while (next(h, &info));
                close(h);
            }
        }
    }
    if (batteries) n = read_bt_batteries(found, n, ARRAYSIZE(found));
    EnterCriticalSection(&lock);
    if (!batteries)
        for (int i = 0; i < n; i++)
            for (int j = 0; j < nbt; j++)
                if (bt[j].address == found[i].address) { found[i].battery = bt[j].battery; break; }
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

static LONG battery_busy;
static ULONGLONG battery_requested;

static DWORD WINAPI bt_battery_worker(void *unused)
{
    (void)unused;
    read_bt_devices(true);
    InterlockedExchange(&battery_busy, 0);
    system_changed();
    return 0;
}

void bt_battery_request(void)
{
    ULONGLONG now = GetTickCount64();
    if (battery_requested && now-battery_requested < 30000) return;
    if (InterlockedCompareExchange(&battery_busy, 1, 0) != 0) return;
    InitOnceExecuteOnce(&once, init_lock, NULL, NULL);
    battery_requested = now;
    if (!QueueUserWorkItem(bt_battery_worker, NULL, WT_EXECUTELONGFUNCTION))
        InterlockedExchange(&battery_busy, 0);
}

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


typedef struct Job { int kind; int want; } Job;

static DWORD WINAPI worker(void *arg)
{
    Job job = *(Job *)arg;
    free(arg);
    if (!rt_load()) goto done;
    rt.ro_init(1);

    HSTR cls = NULL;
    static const wchar_t kClass[] = L"Windows.Devices.Radios.Radio";
    if (FAILED(rt.mk(kClass, (UINT32)(sizeof kClass / sizeof kClass[0] - 1), &cls))) goto done;
    RadioStatics *st = NULL;
    HRESULT hr = rt.ro_factory(cls, &kIID_RadioStatics, (void **)&st);
    rt.del(cls);
    if (FAILED(hr) || !st) goto done;

    static LONG asked;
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
    read_bt_devices(false);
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
    if (kind >= 0 && kind < 4 && state[kind] >= 0) state[kind] = on;
    LeaveCriticalSection(&lock);
    start(kind, on ? 1 : 0);
}
