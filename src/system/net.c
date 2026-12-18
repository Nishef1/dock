/*
 * net.c - which network the PC is on: wired (Ethernet), Wi-Fi or none.
 *
 * GetAdaptersAddresses lists the adapters with their type, state, address
 * and gateway. The one Windows routes internet traffic through
 * (GetBestInterfaceEx, a routing-table lookup) is the connection in use;
 * other virtual adapters (Hyper-V, VPN taps, VirtualBox, WSL) are skipped. The
 * answer is cached for two seconds, so the menu bar can ask every frame.
 */
#include "system.h"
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

    /* the adapter Windows would send internet traffic through: a routing-table
       lookup only, nothing is sent */
    DWORD route_if = 0;
    {
        SOCKADDR_IN dst;
        memset(&dst, 0, sizeof dst);
        dst.sin_family = AF_INET;
        dst.sin_addr.s_addr = 0x01010101u;          /* 1.1.1.1 reads the same in either byte order */
        if (GetBestInterfaceEx((struct sockaddr *)&dst, &route_if) != NO_ERROR) route_if = 0;
    }
    const IP_ADAPTER_ADDRESSES *pick = NULL, *phys_eth_up = NULL;
    int best = -1;                        /* rank 4 the routed one, 3 up with gateway, 2 up, 1 present */
    for (int pass = 0; pass < 2 && !pick; pass++) {
        for (IP_ADAPTER_ADDRESSES *a = list; a; a = a->Next) {
            bool eth = a->IfType == IF_TYPE_ETHERNET_CSMACD, wifi = a->IfType == IF_TYPE_IEEE80211;
            if (!eth && !wifi) continue;
            bool virt = is_virtual(a);
            bool routed = route_if && a->IfIndex == route_if;
            /* virtual adapters count only when they carry the internet (a VM's own
               adapter, or a Hyper-V switch bound to the real card), or on pass 2 */
            if (virt && !routed && pass == 0) continue;
            bool up = a->OperStatus == IfOperStatusUp;
            if (!virt) {
                if (eth) out->has_ethernet = true;
                if (wifi) out->has_wifi = true;
                if (eth && up && !phys_eth_up) phys_eth_up = a;
            }
            int rank = routed ? 4 : up ? (a->FirstGatewayAddress ? 3 : 2) : 1;
            int score = rank * 2 + (eth ? 1 : 0);   /* wired wins a tie */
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
        /* a Hyper-V switch carries the traffic of the real card: name the card */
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

static CRITICAL_SECTION lock;
static INIT_ONCE once = INIT_ONCE_STATIC_INIT;
static NetState cache;
static ULONGLONG cache_at;

static BOOL CALLBACK init_lock(PINIT_ONCE o, PVOID p, PVOID *c)
{
    (void)o; (void)p; (void)c;
    InitializeCriticalSection(&lock);
    return TRUE;
}

void net_read(NetState *out)
{
    InitOnceExecuteOnce(&once, init_lock, NULL, NULL);
    ULONGLONG now = GetTickCount64();
    EnterCriticalSection(&lock);
    if (!cache_at || now - cache_at > 2000) {
        read_now(&cache);
        cache_at = now;
    }
    *out = cache;
    LeaveCriticalSection(&lock);
}

void net_speed_text(unsigned long long bps, wchar_t *out, int cap)
{
    if (bps >= 1000000000ULL) swprintf(out, cap, L"%.4g Gbps", (double)bps / 1e9);
    else if (bps >= 1000000ULL) swprintf(out, cap, L"%.4g Mbps", (double)bps / 1e6);
    else if (bps) swprintf(out, cap, L"%llu kbps", bps / 1000ULL);
    else out[0] = 0;
}
