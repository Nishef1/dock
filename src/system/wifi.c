/*
 * wifi.c - nearby Wi-Fi networks, joining and leaving them, through the
 * Native Wi-Fi API (wlanapi.dll, loaded at run time because Windows Server
 * and some PCs ship without it).
 *
 * Joining a known network uses its saved profile. Joining a new one writes
 * a profile first, the same way the Windows network flyout does; Windows
 * encrypts the password when it stores the profile, and our copy is wiped
 * right after.
 */
#include "system.h"
#include <wlanapi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum { NET_CONNECTED = 1, NET_HAS_PROFILE = 2 };
enum { AUTH_OPEN = 1, AUTH_WPA_PSK = 4, AUTH_RSNA = 6, AUTH_RSNA_PSK = 7, AUTH_WPA3 = 8, AUTH_SAE = 9, AUTH_OWE = 10 };

typedef DWORD (WINAPI *OpenFn)(DWORD, PVOID, PDWORD, PHANDLE);
typedef DWORD (WINAPI *CloseFn)(HANDLE, PVOID);
typedef DWORD (WINAPI *EnumFn)(HANDLE, PVOID, PWLAN_INTERFACE_INFO_LIST *);
typedef DWORD (WINAPI *ScanFn)(HANDLE, const GUID *, const void *, const void *, PVOID);
typedef DWORD (WINAPI *ListFn)(HANDLE, const GUID *, DWORD, PVOID, PWLAN_AVAILABLE_NETWORK_LIST *);
typedef DWORD (WINAPI *QueryFn)(HANDLE, const GUID *, WLAN_INTF_OPCODE, PVOID, PDWORD, PVOID *, PWLAN_OPCODE_VALUE_TYPE);
typedef DWORD (WINAPI *ConnectFn)(HANDLE, const GUID *, const WLAN_CONNECTION_PARAMETERS *, PVOID);
typedef DWORD (WINAPI *DisconnectFn)(HANDLE, const GUID *, PVOID);
typedef DWORD (WINAPI *SetProfileFn)(HANDLE, const GUID *, DWORD, LPCWSTR, LPCWSTR, BOOL, PVOID, DWORD *);
typedef VOID  (WINAPI *FreeFn)(PVOID);

static struct {
    bool tried, ok;
    OpenFn open; CloseFn close; EnumFn enum_if; ScanFn scan; ListFn list; QueryFn query;
    ConnectFn connect; DisconnectFn disconnect; SetProfileFn set_profile; FreeFn free_mem;
} w;

static CRITICAL_SECTION lock;
static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
static WifiNet nets[48];
static int     nnets;
static LONG    scanning;
static wchar_t status[96];

static BOOL CALLBACK init_once(PINIT_ONCE o, PVOID p, PVOID *c)
{
    (void)o; (void)p; (void)c;
    InitializeCriticalSection(&lock);
    HMODULE m = LoadLibraryW(L"wlanapi.dll");
    w.tried = true;
    if (!m) return TRUE;
#define GET(f, name) w.f = (void *)GetProcAddress(m, name)
    GET(open, "WlanOpenHandle");      GET(close, "WlanCloseHandle");
    GET(enum_if, "WlanEnumInterfaces"); GET(scan, "WlanScan");
    GET(list, "WlanGetAvailableNetworkList"); GET(query, "WlanQueryInterface");
    GET(connect, "WlanConnect");      GET(disconnect, "WlanDisconnect");
    GET(set_profile, "WlanSetProfile"); GET(free_mem, "WlanFreeMemory");
#undef GET
    w.ok = w.open && w.close && w.enum_if && w.scan && w.list && w.query &&
           w.connect && w.disconnect && w.set_profile && w.free_mem;
    return TRUE;
}

static void init(void) { InitOnceExecuteOnce(&once, init_once, NULL, NULL); }

/* open a handle and find the first Wi-Fi adapter */
static HANDLE open_first(GUID *iface)
{
    if (!w.ok) return NULL;
    DWORD ver = 0;
    HANDLE h = NULL;
    if (w.open(2, NULL, &ver, &h) != ERROR_SUCCESS) return NULL;
    PWLAN_INTERFACE_INFO_LIST l = NULL;
    if (w.enum_if(h, NULL, &l) != ERROR_SUCCESS || !l || l->dwNumberOfItems == 0) {
        if (l) w.free_mem(l);
        w.close(h, NULL);
        return NULL;
    }
    *iface = l->InterfaceInfo[0].InterfaceGuid;
    w.free_mem(l);
    return h;
}

static void set_status(const wchar_t *s)
{
    EnterCriticalSection(&lock);
    wcsncpy(status, s ? s : L"", 95);
    status[95] = 0;
    LeaveCriticalSection(&lock);
}

const wchar_t *wifi_status_text(void)
{
    init();
    static wchar_t copy[96];
    EnterCriticalSection(&lock);
    wcscpy(copy, status);
    LeaveCriticalSection(&lock);
    return copy;
}

bool wifi_available(void)
{
    init();
    GUID g;
    HANDLE h = open_first(&g);
    if (!h) return false;
    w.close(h, NULL);
    return true;
}

static void ssid_to_text(const DOT11_SSID *s, wchar_t *out, int cap)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, (const char *)s->ucSSID, (int)s->uSSIDLength, out, cap - 1);
    if (n <= 0) n = MultiByteToWideChar(CP_ACP, 0, (const char *)s->ucSSID, (int)s->uSSIDLength, out, cap - 1);
    out[n > 0 ? n : 0] = 0;
}

bool wifi_current(wchar_t *ssid, int cap, int *signal)
{
    init();
    GUID g;
    HANDLE h = open_first(&g);
    if (!h) return false;
    DWORD size = 0;
    PWLAN_CONNECTION_ATTRIBUTES a = NULL;
    WLAN_OPCODE_VALUE_TYPE t;
    bool ok = false;
    if (w.query(h, &g, wlan_intf_opcode_current_connection, NULL, &size, (PVOID *)&a, &t) == ERROR_SUCCESS && a) {
        if (a->isState == wlan_interface_state_connected) {
            if (ssid) ssid_to_text(&a->wlanAssociationAttributes.dot11Ssid, ssid, cap);
            if (signal) *signal = (int)a->wlanAssociationAttributes.wlanSignalQuality;
            ok = true;
        }
        w.free_mem(a);
    }
    w.close(h, NULL);
    return ok;
}

static int cmp_net(const void *a, const void *b)
{
    const WifiNet *x = a, *y = b;
    if (x->connected != y->connected) return y->connected - x->connected;
    return y->signal - x->signal;
}

static void read_list(HANDLE h, const GUID *g)
{
    PWLAN_AVAILABLE_NETWORK_LIST l = NULL;
    WifiNet found[48];
    int n = 0;
    if (w.list(h, g, 0, NULL, &l) == ERROR_SUCCESS && l) {
        for (DWORD i = 0; i < l->dwNumberOfItems; i++) {
            const WLAN_AVAILABLE_NETWORK *a = &l->Network[i];
            if (a->dot11Ssid.uSSIDLength == 0) continue;         /* hidden */
            if (a->dot11BssType != dot11_BSS_type_infrastructure) continue;
            int at = -1;
            for (int k = 0; k < n; k++)
                if (found[k].raw_len == (int)a->dot11Ssid.uSSIDLength &&
                    !memcmp(found[k].raw, a->dot11Ssid.ucSSID, a->dot11Ssid.uSSIDLength)) { at = k; break; }
            if (at < 0) {
                if (n >= 48) continue;
                at = n++;
                memset(&found[at], 0, sizeof found[at]);
                found[at].raw_len = (int)a->dot11Ssid.uSSIDLength;
                memcpy(found[at].raw, a->dot11Ssid.ucSSID, a->dot11Ssid.uSSIDLength);
                ssid_to_text(&a->dot11Ssid, found[at].ssid, 64);
            }
            WifiNet *f = &found[at];
            if ((int)a->wlanSignalQuality > f->signal) f->signal = (int)a->wlanSignalQuality;
            f->secure = a->bSecurityEnabled != FALSE;
            if (a->dwFlags & NET_CONNECTED) f->connected = true;
            if (a->dwFlags & NET_HAS_PROFILE) f->known = true;
            int auth = (int)a->dot11DefaultAuthAlgorithm;
            strcpy(f->auth, auth == AUTH_SAE || auth == AUTH_WPA3 ? "WPA3SAE"
                          : auth == AUTH_WPA_PSK ? "WPAPSK"
                          : auth == AUTH_OPEN && !f->secure ? "open"
                          : auth == AUTH_OWE ? "OWE" : "WPA2PSK");
        }
        w.free_mem(l);
    }
    qsort(found, (size_t)n, sizeof found[0], cmp_net);
    EnterCriticalSection(&lock);
    memcpy(nets, found, sizeof(WifiNet) * (size_t)n);
    nnets = n;
    LeaveCriticalSection(&lock);
}

static DWORD WINAPI scan_thread(void *arg)
{
    (void)arg;
    GUID g;
    HANDLE h = open_first(&g);
    if (h) {
        read_list(h, &g);                     /* show what Windows already knows */
        system_changed();
        if (w.scan(h, &g, NULL, NULL, NULL) == ERROR_SUCCESS) {
            Sleep(3500);                      /* a scan takes about 2-4 s */
            read_list(h, &g);
        }
        w.close(h, NULL);
    }
    InterlockedExchange(&scanning, 0);
    system_changed();
    return 0;
}

void wifi_scan(void)
{
    init();
    if (!w.ok || InterlockedCompareExchange(&scanning, 1, 0) != 0) return;
    HANDLE t = CreateThread(NULL, 0, scan_thread, NULL, 0, NULL);
    if (t) CloseHandle(t);
    else InterlockedExchange(&scanning, 0);
}

bool wifi_scanning(void) { return scanning != 0; }

int wifi_list(WifiNet *out, int cap)
{
    init();
    EnterCriticalSection(&lock);
    int n = nnets < cap ? nnets : cap;
    memcpy(out, nets, sizeof(WifiNet) * (size_t)n);
    LeaveCriticalSection(&lock);
    return n;
}

/* ---------- joining ---------- */

typedef struct Join {
    WifiNet net;
    wchar_t pass[72];
    bool    has_pass;
} Join;

static void xml_escape(const wchar_t *in, wchar_t *out, size_t cap)
{
    size_t o = 0;
    for (; *in && o + 7 < cap; in++) {
        const wchar_t *rep = NULL;
        switch (*in) {
        case L'&': rep = L"&amp;"; break;
        case L'<': rep = L"&lt;"; break;
        case L'>': rep = L"&gt;"; break;
        case L'"': rep = L"&quot;"; break;
        case L'\'': rep = L"&apos;"; break;
        }
        if (rep) { wcscpy(out + o, rep); o += wcslen(rep); }
        else out[o++] = *in;
    }
    out[o] = 0;
}

static DWORD WINAPI join_thread(void *arg)
{
    Join *j = arg;
    GUID g;
    HANDLE h = open_first(&g);
    if (!h) { set_status(L"No Wi-Fi adapter"); goto out; }
    set_status(L"Connecting\x2026");
    system_changed();

    wchar_t name[200];
    xml_escape(j->net.ssid, name, 200);
    if (!j->net.known || j->has_pass) {
        wchar_t hex[72] = L"";
        for (int i = 0; i < j->net.raw_len; i++) swprintf(hex + i * 2, 3, L"%02X", j->net.raw[i]);
        wchar_t key[200] = L"";
        if (j->has_pass) xml_escape(j->pass, key, 200);
        bool open = !strcmp(j->net.auth, "open");
        wchar_t auth[16];
        MultiByteToWideChar(CP_UTF8, 0, j->net.auth, -1, auth, 16);
        static wchar_t xml[2400];
        int n = swprintf(xml, 2400,
            L"<?xml version=\"1.0\"?><WLANProfile xmlns=\"http://www.microsoft.com/networking/WLAN/profile/v1\">"
            L"<name>%ls</name><SSIDConfig><SSID><hex>%ls</hex><name>%ls</name></SSID></SSIDConfig>"
            L"<connectionType>ESS</connectionType><connectionMode>auto</connectionMode>"
            L"<MSM><security><authEncryption><authentication>%ls</authentication><encryption>%ls</encryption>"
            L"<useOneX>false</useOneX></authEncryption>",
            name, hex, name, auth, open ? L"none" : L"AES");
        if (!open && n > 0)
            n += swprintf(xml + n, 2400 - (size_t)n,
                L"<sharedKey><keyType>passPhrase</keyType><protected>false</protected>"
                L"<keyMaterial>%ls</keyMaterial></sharedKey>", key);
        if (n > 0) swprintf(xml + n, 2400 - (size_t)n, L"</security></MSM></WLANProfile>");
        DWORD reason = 0;
        DWORD r = w.set_profile(h, &g, 0, xml, NULL, TRUE, NULL, &reason);
        SecureZeroMemory(xml, sizeof xml);
        SecureZeroMemory(key, sizeof key);
        if (r != ERROR_SUCCESS) {
            set_status(r == ERROR_BAD_PROFILE || r == ERROR_INVALID_PARAMETER
                       ? L"That password doesn't fit this network" : L"Couldn't save the network");
            w.close(h, NULL);
            goto out;
        }
    }

    DOT11_SSID ssid;
    memset(&ssid, 0, sizeof ssid);
    ssid.uSSIDLength = (ULONG)j->net.raw_len;
    memcpy(ssid.ucSSID, j->net.raw, (size_t)j->net.raw_len);
    WLAN_CONNECTION_PARAMETERS p;
    memset(&p, 0, sizeof p);
    p.wlanConnectionMode = wlan_connection_mode_profile;
    p.strProfile = j->net.ssid;
    p.pDot11Ssid = &ssid;
    p.dot11BssType = dot11_BSS_type_infrastructure;
    if (w.connect(h, &g, &p, NULL) != ERROR_SUCCESS) {
        set_status(L"Couldn't connect");
    } else {
        bool ok = false;
        for (int i = 0; i < 40 && !ok; i++) {          /* up to 12 s */
            Sleep(300);
            wchar_t cur[64];
            if (wifi_current(cur, 64, NULL) && !wcscmp(cur, j->net.ssid)) ok = true;
        }
        set_status(ok ? L"" : L"Couldn't join. Check the password.");
        read_list(h, &g);
    }
    w.close(h, NULL);
out:
    SecureZeroMemory(j, sizeof *j);
    free(j);
    system_changed();
    return 0;
}

void wifi_connect(const WifiNet *n, const wchar_t *password)
{
    init();
    if (!w.ok || !n) return;
    Join *j = calloc(1, sizeof *j);
    if (!j) return;
    j->net = *n;
    if (password && password[0]) {
        wcsncpy(j->pass, password, 71);
        j->has_pass = true;
    }
    HANDLE t = CreateThread(NULL, 0, join_thread, j, 0, NULL);
    if (t) CloseHandle(t);
    else { SecureZeroMemory(j, sizeof *j); free(j); }
}

static DWORD WINAPI leave_thread(void *arg)
{
    (void)arg;
    GUID g;
    HANDLE h = open_first(&g);
    if (h) {
        w.disconnect(h, &g, NULL);
        Sleep(400);
        read_list(h, &g);
        w.close(h, NULL);
    }
    system_changed();
    return 0;
}

void wifi_disconnect(void)
{
    init();
    if (!w.ok) return;
    HANDLE t = CreateThread(NULL, 0, leave_thread, NULL, 0, NULL);
    if (t) CloseHandle(t);
}
