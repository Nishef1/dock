#include "system.h"
#include "core/platform.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <winhttp.h>
#include <cJSON.h>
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

static bool adapter_has_any(const IP_ADAPTER_ADDRESSES *a, const wchar_t *const *words, size_t count)
{
    const wchar_t *desc = a->Description ? a->Description : L"";
    const wchar_t *name = a->FriendlyName ? a->FriendlyName : L"";
    for (size_t i = 0; i < count; i++)
        if (has_word(desc, words[i]) || has_word(name, words[i])) return true;
    return false;
}

static bool is_vpn_adapter(const IP_ADAPTER_ADDRESSES *a)
{
    static const wchar_t *const words[] = {
        L"WireGuard", L"Windscribe", L"Wintun", L"TAP-", L"TAP ", L"OpenVPN",
        L"ProtonVPN", L"NordLynx", L"ZeroTier", L"Tailscale", L"VPN", L"Tunnel"
    };
    if (a->IfType == IF_TYPE_PROP_VIRTUAL || a->IfType == IF_TYPE_TUNNEL || a->IfType == IF_TYPE_PPP)
        return true;
    return adapter_has_any(a, words, ARRAYSIZE(words));
}

static bool is_virtual(const IP_ADAPTER_ADDRESSES *a)
{
    static const wchar_t *const words[] = {
        L"Virtual", L"Hyper-V", L"VMware", L"VirtualBox", L"TAP-", L"TAP ", L"WAN Miniport", L"Loopback",
        L"Bluetooth", L"WSL", L"vEthernet", L"Tunnel", L"Pseudo", L"Npcap", L"ZeroTier", L"Tailscale",
        L"WireGuard", L"Windscribe", L"Wintun", L"OpenVPN"
    };
    return adapter_has_any(a, words, ARRAYSIZE(words));
}

static bool first_ipv4(const IP_ADAPTER_ADDRESSES *a, wchar_t out[48])
{
    out[0] = 0;
    for (const IP_ADAPTER_UNICAST_ADDRESS *u = a->FirstUnicastAddress; u; u = u->Next) {
        if (u->Address.lpSockaddr->sa_family != AF_INET) continue;
        const SOCKADDR_IN *in = (const SOCKADDR_IN *)u->Address.lpSockaddr;
        const unsigned char *b = (const unsigned char *)&in->sin_addr;
        if (b[0] == 127) continue;
        swprintf(out, 48, L"%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
        return true;
    }
    return false;
}

static void add_adapter(NetState *out, const IP_ADAPTER_ADDRESSES *a, bool vpn, bool active)
{
    wchar_t ip[48];
    if (!first_ipv4(a, ip) || out->adapter_count >= NET_ADAPTER_MAX) return;
    NetAdapter *dst = &out->adapters[out->adapter_count++];
    wcsncpy(dst->name, a->FriendlyName ? a->FriendlyName : L"", 63);
    dst->name[63] = 0;
    wcscpy(dst->ip, ip);
    dst->vpn = vpn;
    dst->active = active;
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

    const IP_ADAPTER_ADDRESSES *routed_vpn = NULL;
    for (const IP_ADAPTER_ADDRESSES *a = list; a && route_if; a = a->Next) {
        if (a->IfIndex != route_if) continue;
        if (is_vpn_adapter(a)) {
            out->vpn = true;
            routed_vpn = a;
            wcsncpy(out->vpn_name, a->FriendlyName ? a->FriendlyName : L"VPN", 63);
            out->vpn_name[63] = 0;
            first_ipv4(a, out->vpn_ip);
        }
        break;
    }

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
        out->link = a->OperStatus == IfOperStatusUp || routed_vpn != NULL;
        out->connected = out->link && (a->FirstGatewayAddress != NULL || routed_vpn != NULL || (route_if && a->IfIndex == route_if));
        const IP_ADAPTER_ADDRESSES *named = (eth && is_virtual(a) && phys_eth_up) ? phys_eth_up : a;
        wcsncpy(out->name, named->FriendlyName ? named->FriendlyName : L"", 63);
        out->name[63] = 0;
        wcsncpy(out->device, named->Description ? named->Description : L"", 127);
        out->device[127] = 0;
        out->speed = named->ReceiveLinkSpeed;
        if (out->kind == NET_ETHERNET) out->has_ethernet = true;
        if (out->kind == NET_WIFI) out->has_wifi = true;
        first_ipv4(a, out->ip);
    } else if (routed_vpn) {
        out->kind = NET_ETHERNET;
        out->link = true;
        out->connected = true;
        wcscpy(out->name, out->vpn_name);
        wcsncpy(out->device, routed_vpn->Description ? routed_vpn->Description : L"", 127);
        out->device[127] = 0;
        wcscpy(out->ip, out->vpn_ip);
        out->speed = routed_vpn->ReceiveLinkSpeed;
        best = 1;
    }

    if (routed_vpn) add_adapter(out, routed_vpn, true, true);
    for (const IP_ADAPTER_ADDRESSES *a = list; a && out->adapter_count < NET_ADAPTER_MAX; a = a->Next) {
        if (a == routed_vpn || a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK) continue;
        bool vpn = is_vpn_adapter(a);
        bool eth = a->IfType == IF_TYPE_ETHERNET_CSMACD, wifi = a->IfType == IF_TYPE_IEEE80211;
        if (!eth && !wifi && !vpn) continue;
        if (!vpn && is_virtual(a)) continue;
        bool active = !routed_vpn && route_if && a->IfIndex == route_if;
        if (active && out->adapter_count > 0) {
            NetAdapter first = {0};
            wchar_t ip[48];
            if (first_ipv4(a, ip)) {
                wcsncpy(first.name, a->FriendlyName ? a->FriendlyName : L"", 63);
                wcscpy(first.ip, ip);
                first.vpn = false;
                first.active = true;
                memmove(&out->adapters[1], &out->adapters[0], (size_t)out->adapter_count * sizeof first);
                out->adapters[0] = first;
                out->adapter_count++;
            }
            continue;
        }
        add_adapter(out, a, vpn, active);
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
static uint64_t route_sig, geo_sig;
static ConnectivityGet connectivity;
static LONG probing;
static bool blocked;

static uint64_t hash_mix(uint64_t h, const wchar_t *s)
{
    for (; s && *s; s++) { h ^= (uint64_t)(unsigned short)*s; h *= 1099511628211ull; }
    return h;
}

static uint64_t net_signature(const NetState *n)
{
    uint64_t h = 14695981039346656037ull;
    h ^= (uint64_t)(n->connected ? 1u : 0u) | ((uint64_t)(n->vpn ? 2u : 0u));
    h *= 1099511628211ull;
    h = hash_mix(h, n->vpn_name);
    h = hash_mix(h, n->vpn_ip);
    h = hash_mix(h, n->name);
    h = hash_mix(h, n->ip);
    return h;
}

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

static bool fetch_public_geo(wchar_t ip[48], wchar_t cc[4], wchar_t cn[32])
{
    ip[0] = cc[0] = cn[0] = 0;
    HINTERNET s = WinHttpOpen(L"Dock/" APP_VERSION, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s) s = WinHttpOpen(L"Dock/" APP_VERSION, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                            WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    HINTERNET c = s ? WinHttpConnect(s, L"ipwho.is", INTERNET_DEFAULT_HTTPS_PORT, 0) : NULL;
    HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", L"/", NULL, WINHTTP_NO_REFERER,
                                         WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE) : NULL;
    if (r) WinHttpSetTimeouts(r, 3000, 4000, 4000, 4000);
    char body[2048];
    DWORD len = 0;
    if (r && WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(r, NULL)) {
        DWORD status = 0, st_sz = sizeof status;
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_sz, WINHTTP_NO_HEADER_INDEX);
        if (status == 200) {
            while (len + 1 < sizeof body) {
                DWORD avail = 0, got = 0;
                if (!WinHttpQueryDataAvailable(r, &avail) || !avail) break;
                if (avail > sizeof body - 1 - len) avail = sizeof body - 1 - len;
                if (!WinHttpReadData(r, body + len, avail, &got) || !got) break;
                len += got;
            }
        }
    }
    if (r) WinHttpCloseHandle(r);
    if (c) WinHttpCloseHandle(c);
    if (s) WinHttpCloseHandle(s);
    if (!len) return false;
    body[len] = 0;
    cJSON *root = cJSON_Parse(body);
    if (!root) return false;
    const cJSON *ok = cJSON_GetObjectItemCaseSensitive(root, "success");
    const cJSON *jip = cJSON_GetObjectItemCaseSensitive(root, "ip");
    const cJSON *jcc = cJSON_GetObjectItemCaseSensitive(root, "country_code");
    const cJSON *jcn = cJSON_GetObjectItemCaseSensitive(root, "country");
    bool good = (!ok || !cJSON_IsBool(ok) || cJSON_IsTrue(ok)) && cJSON_IsString(jip) && jip->valuestring;
    if (good) {
        MultiByteToWideChar(CP_UTF8, 0, jip->valuestring, -1, ip, 48);
        ip[47] = 0;
        if (cJSON_IsString(jcc) && jcc->valuestring) {
            MultiByteToWideChar(CP_UTF8, 0, jcc->valuestring, -1, cc, 4);
            cc[3] = 0;
            for (int i = 0; cc[i]; i++) cc[i] = towupper(cc[i]);
        }
        if (cJSON_IsString(jcn) && jcn->valuestring) {
            MultiByteToWideChar(CP_UTF8, 0, jcn->valuestring, -1, cn, 32);
            cn[31] = 0;
        }
    }
    cJSON_Delete(root);
    return good;
}

static DWORD WINAPI probe_worker(void *unused)
{
    (void)unused;
    bool now = outbound_blocked();
    uint64_t want_geo = 0;
    bool online = false;
    EnterCriticalSection(&lock);
    bool changed = now != blocked;
    blocked = now;
    if (changed) cache_at = 0;
    if (cache.connected && !now && route_sig != geo_sig) {
        want_geo = route_sig;
        online = true;
    }
    LeaveCriticalSection(&lock);

    bool geo_updated = false;
    if (online) {
        wchar_t ip[48], cc[4], cn[32];
        if (fetch_public_geo(ip, cc, cn)) {
            EnterCriticalSection(&lock);
            if (route_sig == want_geo) {
                wcscpy(cache.public_ip, ip);
                wcscpy(cache.country, cc);
                wcscpy(cache.country_name, cn);
                geo_sig = want_geo;
                geo_updated = true;
            }
            LeaveCriticalSection(&lock);
        } else {
            EnterCriticalSection(&lock);
            if (route_sig == want_geo) geo_sig = want_geo;
            LeaveCriticalSection(&lock);
        }
    }

    InterlockedExchange(&probing, 0);
    if (changed || geo_updated) {
        if (changed) trace("network: outbound traffic %s", now ? "blocked" : "allowed");
        system_changed();
    }
    return 0;
}

static void probe_start(void)
{
    if (InterlockedCompareExchange(&probing, 1, 0) != 0) return;
    if (!QueueUserWorkItem(probe_worker, NULL, WT_EXECUTELONGFUNCTION)) InterlockedExchange(&probing, 0);
}

static void invalidate_cache(void)
{
    EnterCriticalSection(&lock);
    cache_at = 0;
    LeaveCriticalSection(&lock);
    system_changed();
}

static void WINAPI connectivity_changed(void *context, ConnectivityHint hint)
{
    (void)context; (void)hint;
    invalidate_cache();
}

static void WINAPI ip_changed(void *context, PMIB_UNICASTIPADDRESS_ROW row, MIB_NOTIFICATION_TYPE type)
{
    (void)context; (void)row; (void)type;
    invalidate_cache();
}

static void WINAPI iface_changed(void *context, PMIB_IPINTERFACE_ROW row, MIB_NOTIFICATION_TYPE type)
{
    (void)context; (void)row; (void)type;
    invalidate_cache();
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
    static HANDLE watch, ip_watch, if_watch;
    if (notify) notify(connectivity_changed, NULL, FALSE, &watch);
    NotifyUnicastIpAddressChange(AF_INET, ip_changed, NULL, FALSE, &ip_watch);
    NotifyIpInterfaceChange(AF_INET, iface_changed, NULL, FALSE, &if_watch);
    return TRUE;
}

void net_read(NetState *out)
{
    InitOnceExecuteOnce(&once, init_lock, NULL, NULL);
    ULONGLONG now = GetTickCount64();
    EnterCriticalSection(&lock);
    if (!cache_at || now - cache_at > 2000) {
        wchar_t prev_ip[48], prev_cc[4], prev_cn[32];
        wcscpy(prev_ip, cache.public_ip);
        wcscpy(prev_cc, cache.country);
        wcscpy(prev_cn, cache.country_name);
        read_now(&cache);
        uint64_t sig = net_signature(&cache);
        if (sig != route_sig) {
            route_sig = sig;
            geo_sig = 0;
        } else {
            wcscpy(cache.public_ip, prev_ip);
            wcscpy(cache.country, prev_cc);
            wcscpy(cache.country_name, prev_cn);
        }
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
