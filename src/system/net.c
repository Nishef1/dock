#include "system.h"
#include "core/platform.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

static bool has_word(const wchar_t *hay, const wchar_t *needle)
{
    size_t n = wcslen(needle);
    for (; *hay; hay++)
        if (!_wcsnicmp(hay, needle, n)) return true;
    return false;
}

static bool is_virtual(const IP_ADAPTER_ADDRESSES *a)
{
    static const wchar_t *const words[] = {
        L"Virtual", L"Hyper-V", L"VMware", L"VirtualBox", L"TAP-", L"TAP ", L"WAN Miniport", L"Loopback",
        L"Bluetooth", L"WSL", L"vEthernet", L"Tunnel", L"Pseudo", L"Npcap", L"ZeroTier", L"Tailscale", L"WireGuard"
    };
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++)
        if (has_word(a->Description ? a->Description : L"", words[i]) ||
            has_word(a->FriendlyName ? a->FriendlyName : L"", words[i]))
            return true;
    return false;
}

static void read_now(NetState *out)
{
    memset(out, 0, sizeof *out);
    ULONG size = 16 * 1024;
    IP_ADAPTER_ADDRESSES *list = NULL;
    ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    for (int tries = 0; tries < 3; tries++) {
        list = (IP_ADAPTER_ADDRESSES *)malloc(size);
        if (!list) return;
        ULONG r = GetAdaptersAddresses(AF_UNSPEC, flags, NULL, list, &size);
        if (r == NO_ERROR) break;
        free(list);
        list = NULL;
        if (r != ERROR_BUFFER_OVERFLOW) return;
    }
    if (!list) return;

    DWORD route_if = 0;
    {
        SOCKADDR_IN dst;
        memset(&dst, 0, sizeof dst);
        dst.sin_family = AF_INET;
        dst.sin_addr.s_addr = 0x01010101u;
        if (GetBestInterfaceEx((struct sockaddr *)&dst, &route_if) != NO_ERROR) route_if = 0;
    }
    for (const IP_ADAPTER_ADDRESSES *a = list; a && route_if; a = a->Next)
        if (a->IfIndex == route_if)
            out->vpn = a->IfType == IF_TYPE_PROP_VIRTUAL || a->IfType == IF_TYPE_TUNNEL ||
                       has_word(a->Description ? a->Description : L"", L"TAP-");
    const IP_ADAPTER_ADDRESSES *pick = NULL, *phys_eth_up = NULL;
    int best = -1;
    for (int pass = 0; pass < 2 && !pick; pass++) {
        for (IP_ADAPTER_ADDRESSES *a = list; a; a = a->Next) {
            bool eth = a->IfType == IF_TYPE_ETHERNET_CSMACD, wifi = a->IfType == IF_TYPE_IEEE80211;
            if (!eth && !wifi) continue;
            bool virt = is_virtual(a);
            bool routed = route_if && a->IfIndex == route_if;
            if (virt && !routed && pass == 0) continue;
            bool up = a->OperStatus == IfOperStatusUp;
            if (!virt) {
                if (eth) out->has_ethernet = true;
                if (wifi) out->has_wifi = true;
                if (eth && up && !phys_eth_up) phys_eth_up = a;
            }
            int rank = routed ? 4 : up ? (a->FirstGatewayAddress ? 3 : 2) : 1;
            int score = rank * 2 + (eth ? 1 : 0);
            if (score <= best) continue;
            best = score;
            pick = a;
        }
    }
    if (pick) {
        const IP_ADAPTER_ADDRESSES *a = pick;
        bool eth = a->IfType == IF_TYPE_ETHERNET_CSMACD;
        out->kind = eth ? NET_ETHERNET : NET_WIFI;
        out->link = a->OperStatus == IfOperStatusUp;
        out->connected = out->link && (a->FirstGatewayAddress != NULL || (route_if && a->IfIndex == route_if));
        const IP_ADAPTER_ADDRESSES *named = (eth && is_virtual(a) && phys_eth_up) ? phys_eth_up : a;
        wcsncpy(out->name, named->FriendlyName ? named->FriendlyName : L"", 63);
        out->name[63] = 0;
        wcsncpy(out->device, named->Description ? named->Description : L"", 127);
        out->device[127] = 0;
        out->speed = named->ReceiveLinkSpeed;
        if (out->kind == NET_ETHERNET) out->has_ethernet = true;
        if (out->kind == NET_WIFI) out->has_wifi = true;
        for (IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u; u = u->Next) {
            if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
            const SOCKADDR_IN *in = (const SOCKADDR_IN *)u->Address.lpSockaddr;
            const unsigned char *b = (const unsigned char *)&in->sin_addr;
            swprintf(out->ip, 48, L"%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
            break;
        }
    }
    if (best < 0) out->kind = NET_NONE;
    free(list);
}

typedef struct ConnectivityHint {
    int     level, cost;
    BOOLEAN approaching_limit, over_limit, roaming;
} ConnectivityHint;

typedef void (WINAPI *ConnectivityCallback)(void *context, ConnectivityHint hint);
typedef DWORD (WINAPI *ConnectivityGet)(ConnectivityHint *hint);
typedef DWORD (WINAPI *ConnectivityNotify)(ConnectivityCallback callback, void *context,
                                           BOOLEAN initial, HANDLE *handle);

enum { HINT_UNKNOWN = 0, HINT_INTERNET = 3 };

static CRITICAL_SECTION lock;
static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
static NetState cache;
static ULONGLONG cache_at;
static ConnectivityGet connectivity;
static LONG probing;
static bool blocked;

static bool outbound_blocked(void)
{
    SOCKET probe = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (probe == INVALID_SOCKET) return false;
    DWORD one_hop = 1;
    u_long nonblocking = 1;
    SOCKADDR_IN target = { .sin_family = AF_INET, .sin_port = htons(443) };
    target.sin_addr.s_addr = htonl(0xC0000201u);
    setsockopt(probe, IPPROTO_IP, IP_TTL, (const char *)&one_hop, sizeof one_hop);
    ioctlsocket(probe, FIONBIO, &nonblocking);
    int error = 0;
    if (connect(probe, (const struct sockaddr *)&target, sizeof target) == SOCKET_ERROR) {
        error = WSAGetLastError();
        if (error == WSAEWOULDBLOCK) {
            fd_set failed;
            FD_ZERO(&failed);
            FD_SET(probe, &failed);
            struct timeval limit = { 0, 250000 };
            int size = sizeof error;
            if (select(0, NULL, NULL, &failed, &limit) != 1 ||
                getsockopt(probe, SOL_SOCKET, SO_ERROR, (char *)&error, &size) != 0) error = 0;
        }
    }
    closesocket(probe);
    return error == WSAEACCES;
}

static DWORD WINAPI probe_worker(void *unused)
{
    (void)unused;
    bool now = outbound_blocked();
    EnterCriticalSection(&lock);
    bool changed = now != blocked;
    blocked = now;
    if (changed) cache_at = 0;
    LeaveCriticalSection(&lock);
    InterlockedExchange(&probing, 0);
    if (changed) {
        trace("network: outbound traffic %s", now ? "blocked" : "allowed");
        system_changed();
    }
    return 0;
}

static void probe_start(void)
{
    if (InterlockedCompareExchange(&probing, 1, 0) != 0) return;
    if (!QueueUserWorkItem(probe_worker, NULL, WT_EXECUTELONGFUNCTION)) InterlockedExchange(&probing, 0);
}

static void WINAPI connectivity_changed(void *context, ConnectivityHint hint)
{
    (void)context; (void)hint;
    EnterCriticalSection(&lock);
    cache_at = 0;
    LeaveCriticalSection(&lock);
    system_changed();
}

static bool internet_access(bool fallback)
{
    ConnectivityHint hint = {0};
    if (!connectivity || connectivity(&hint) != NO_ERROR || hint.level == HINT_UNKNOWN) return fallback;
    return fallback && hint.level == HINT_INTERNET;
}

static BOOL CALLBACK init_lock(PINIT_ONCE o, PVOID p, PVOID *c)
{
    (void)o; (void)p; (void)c;
    InitializeCriticalSection(&lock);
    WSADATA sockets;
    WSAStartup(MAKEWORD(2, 2), &sockets);
    HMODULE ip = GetModuleHandleW(L"iphlpapi.dll");
    connectivity = (ConnectivityGet)(void *)GetProcAddress(ip, "GetNetworkConnectivityHint");
    ConnectivityNotify notify =
        (ConnectivityNotify)(void *)GetProcAddress(ip, "NotifyNetworkConnectivityHintChange");
    static HANDLE watch;
    if (notify) notify(connectivity_changed, NULL, FALSE, &watch);
    return TRUE;
}

void net_read(NetState *out)
{
    InitOnceExecuteOnce(&once, init_lock, NULL, NULL);
    ULONGLONG now = GetTickCount64();
    EnterCriticalSection(&lock);
    if (!cache_at || now - cache_at > 2000) {
        read_now(&cache);
        cache.blocked = cache.connected && blocked;
        cache.online = !cache.blocked && internet_access(cache.connected);
        if (cache.connected) probe_start();
        cache_at = now;
    }
    *out = cache;
    LeaveCriticalSection(&lock);
}

const wchar_t *net_status_text(const NetState *net)
{
    if (net->kind == NET_NONE || !net->link) return net->has_ethernet ? L"Cable unplugged" : L"Not connected";
    if (net->blocked) return L"Firewall block";
    if (!net->online) return L"No internet";
    return net->vpn ? L"Connected \x00B7 VPN" : L"Connected";
}

void net_speed_text(unsigned long long bps, wchar_t *out, int cap)
{
    if (bps >= 1000000000ULL) swprintf(out, cap, L"%.4g Gbps", (double)bps / 1e9);
    else if (bps >= 1000000ULL) swprintf(out, cap, L"%.4g Mbps", (double)bps / 1e6);
    else if (bps) swprintf(out, cap, L"%llu kbps", bps / 1000ULL);
    else out[0] = 0;
}
