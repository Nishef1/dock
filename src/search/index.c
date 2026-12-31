#include "index.h"
#include "match_model.h"
#include "app/app.h"
#include "system/system.h"
#include "core/platform.h"
#include <match.h>
#include <ctype.h>
#include <winioctl.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#define F_DIR   1
#define F_DEAD  2
#define MAX_ROOTS 26
#define MAGIC   0x5849444Cu
#define VERSION 2u
#define NODE_SLACK 1024
#define POOL_SLACK 4096
#define INDEX_IDLE_MS 30000ull

typedef struct Node {
    int32_t  parent;
    uint32_t name;
    uint16_t len;
    uint16_t flags;
} Node;

typedef struct Index {
    Node    *n;
    int      count, cap;
    char    *pool;
    size_t   used, pcap;
    int32_t *hash;
    int      hcap;
    int      roots[MAX_ROOTS];
    int      nroots;
    uint64_t scanned;
} Index;

static struct {
    SRWLOCK  lock;
    Index    ix;
    volatile LONG scanning, stop, booting, dirty, saving, saved_for_release, query_revision, check_on_miss;
    ULONGLONG last_used;
    uint32_t sig;
    bool     started;
    HANDLE   watch[MAX_ROOTS], watch_thread[MAX_ROOTS];
    int      nwatch;
    CRITICAL_SECTION qlock;
    HANDLE   qevent, qthread, awake;
    wchar_t  want[128];
    wchar_t  done[128];
    wchar_t  selected[MAX_PATH];
    WIN32_FILE_ATTRIBUTE_DATA details;
    bool     details_ready, query_pending;
    SearchHit hits[HIT_MAX];
    int      nhits;
    wchar_t  exclude[1024];
    bool     hidden;
    int      scope;
} X;

static bool start_index(void);

static void touch(void)
{
    X.last_used = GetTickCount64();
    InterlockedExchange(&X.saved_for_release, 0);
}

static void refresh_query(void)
{
    EnterCriticalSection(&X.qlock);
    if (!X.stop && X.qevent && X.want[0]) {
        X.query_pending = true;
        SetEvent(X.qevent);
    }
    LeaveCriticalSection(&X.qlock);
}

static void ix_free(Index *ix)
{
    free(ix->n);
    free(ix->pool);
    free(ix->hash);
    memset(ix, 0, sizeof *ix);
}

static void ix_trim(Index *ix)
{
    size_t nodes = (size_t)ix->count + NODE_SLACK, pool = ix->used + POOL_SLACK;
    Node *n = realloc(ix->n, nodes * sizeof *n);
    if (n) {
        ix->n = n;
        ix->cap = (int)nodes;
    }
    char *p = realloc(ix->pool, pool);
    if (p) {
        ix->pool = p;
        ix->pcap = pool;
    }
}

static uint32_t name_hash(int parent, const char *s, int len)
{
    uint32_t h = 2166136261u ^ ((uint32_t)parent * 16777619u);
    for (int i = 0; i < len; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
        h = (h ^ c) * 16777619u;
    }
    return h;
}

static bool name_eq(const char *a, int alen, const char *b, int blen)
{
    return alen == blen && _strnicmp(a, b, (size_t)alen) == 0;
}

static void hash_put(Index *ix, int i)
{
    const Node *nd = &ix->n[i];
    uint32_t mask = (uint32_t)(ix->hcap - 1);
    uint32_t h = name_hash(nd->parent, ix->pool + nd->name, nd->len) & mask;
    while (ix->hash[h] >= 0) h = (h + 1) & mask;
    ix->hash[h] = i;
}

static int hash_limit(int capacity)
{
    return capacity - capacity / 3;
}

static bool hash_rebuild(Index *ix, int want)
{
    int cap = 1024;
    while (want > hash_limit(cap)) cap <<= 1;
    int32_t *t = malloc((size_t)cap * sizeof *t);
    if (!t) return false;
    memset(t, 0xFF, (size_t)cap * sizeof *t);
    free(ix->hash);
    ix->hash = t;
    ix->hcap = cap;
    for (int i = 0; i < ix->count; i++) hash_put(ix, i);
    return true;
}

static void ix_share_names(Index *ix)
{
    uint32_t cap = 1024;
    while ((uint32_t)ix->count > cap - cap / 3) cap <<= 1;
    int32_t *seen = malloc((size_t)cap * sizeof *seen);
    if (!seen) return;
    memset(seen, 0xFF, (size_t)cap * sizeof *seen);
    size_t used = 0;
    for (int i = 0; i < ix->count; i++) {
        Node *nd = &ix->n[i];
        const char *name = ix->pool + nd->name;
        uint32_t h = name_hash(0, name, nd->len) & (cap - 1);
        while (seen[h] >= 0) {
            const Node *other = &ix->n[seen[h]];
            if (other->len == nd->len && !memcmp(ix->pool + other->name, name, nd->len)) break;
            h = (h + 1) & (cap - 1);
        }
        if (seen[h] >= 0) nd->name = ix->n[seen[h]].name;
        else {
            memmove(ix->pool + used, name, (size_t)nd->len + 1);
            nd->name = (uint32_t)used;
            used += (size_t)nd->len + 1;
            seen[h] = i;
        }
    }
    ix->used = used;
    free(seen);
}

static int find_child(const Index *ix, int parent, const char *name, int len)
{
    if (!ix->hcap) return -1;
    uint32_t mask = (uint32_t)(ix->hcap - 1);
    uint32_t h = name_hash(parent, name, len) & mask;
    for (int probe = 0; probe < ix->hcap; probe++) {
        int i = ix->hash[h];
        if (i < 0) return -1;
        const Node *nd = &ix->n[i];
        if (nd->parent == parent && !(nd->flags & F_DEAD) && name_eq(ix->pool + nd->name, nd->len, name, len)) return i;
        h = (h + 1) & mask;
    }
    return -1;
}

static int add_node(Index *ix, int parent, const char *name, int len, int flags)
{
    if (len <= 0 || len > 1000) return -1;
    if (ix->count == ix->cap) {
        int cap = ix->cap ? ix->cap + ix->cap / 2 : 65536;
        Node *g = realloc(ix->n, (size_t)cap * sizeof *g);
        if (!g) return -1;
        ix->n = g;
        ix->cap = cap;
    }
    if (ix->used + (size_t)len + 1 > ix->pcap) {
        size_t cap = ix->pcap ? ix->pcap + ix->pcap / 2 : (size_t)1 << 20;
        while (cap < ix->used + (size_t)len + 1) cap += cap / 2;
        char *g = realloc(ix->pool, cap);
        if (!g) return -1;
        ix->pool = g;
        ix->pcap = cap;
    }
    int i = ix->count++;
    Node *nd = &ix->n[i];
    nd->parent = parent;
    nd->name = (uint32_t)ix->used;
    nd->len = (uint16_t)len;
    nd->flags = (uint16_t)flags;
    memcpy(ix->pool + ix->used, name, (size_t)len);
    ix->pool[ix->used + (size_t)len] = 0;
    ix->used += (size_t)len + 1;
    if (ix->hcap) {
        if (ix->count > hash_limit(ix->hcap)) hash_rebuild(ix, ix->count);
        else hash_put(ix, i);
    }
    return i;
}

static bool node_path(const Index *ix, int i, wchar_t *out, int cap)
{
    int chain[128], n = 0;
    while (i >= 0 && n < 128) {
        if (ix->n[i].flags & F_DEAD) return false;
        chain[n++] = i;
        i = ix->n[i].parent;
    }
    int len = 0;
    out[0] = 0;
    for (int k = n - 1; k >= 0; k--) {
        const Node *nd = &ix->n[chain[k]];
        if (len && len < cap - 1 && out[len - 1] != L'\\') out[len++] = L'\\';
        int m = MultiByteToWideChar(CP_UTF8, 0, ix->pool + nd->name, nd->len, out + len, cap - len - 1);
        if (m <= 0) return false;
        len += m;
        out[len] = 0;
    }
    return len > 0;
}


static bool excluded(const wchar_t *name, const wchar_t *full)
{
    const wchar_t *p = X.exclude;
    while (*p) {
        const wchar_t *e = p;
        while (*e && *e != L'|') e++;
        const wchar_t *a = p;
        size_t n = (size_t)(e - p);
        while (n && *a == L' ') { a++; n--; }
        while (n && a[n - 1] == L' ') n--;
        if (n) {
            bool path = false;
            for (size_t k = 0; k < n; k++)
                if (a[k] == L'\\' || a[k] == L':') path = true;
            if (path) {
                if (!_wcsnicmp(full, a, n) && (full[n] == 0 || full[n] == L'\\')) return true;
            } else if (wcslen(name) == n && !_wcsnicmp(name, a, n)) {
                return true;
            }
        }
        p = *e ? e + 1 : e;
    }
    return false;
}

static bool skip_attr(DWORD attr)
{
    return !X.hidden && (attr & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM));
}

static int list_roots(int scope, wchar_t roots[MAX_ROOTS][MAX_PATH])
{
    int n = 0;
    if (scope == 1) {
        if (SHGetFolderPathW(NULL, CSIDL_PROFILE, NULL, 0, roots[n]) == S_OK) n++;
        return n;
    }
    DWORD mask = GetLogicalDrives();
    for (int d = 0; d < 26 && n < MAX_ROOTS; d++) {
        if (!(mask & (1u << d))) continue;
        wchar_t r[4] = { (wchar_t)(L'A' + d), L':', L'\\', 0 };
        if (GetDriveTypeW(r) != DRIVE_FIXED) continue;
        swprintf(roots[n++], MAX_PATH, L"%c:", L'A' + d);
    }
    return n;
}

static uint32_t settings_sig(void)
{
    uint32_t h = 2166136261u;
    const Config *c = &app.cfg;
    h = (h ^ (uint32_t)c->sr_scope) * 16777619u;
    h = (h ^ (uint32_t)c->sr_hidden) * 16777619u;
    for (const wchar_t *p = c->sr_exclude; *p; p++) h = (h ^ (uint32_t)towlower(*p)) * 16777619u;
    wchar_t roots[MAX_ROOTS][MAX_PATH];
    int n = list_roots(c->sr_scope, roots);
    for (int i = 0; i < n; i++)
        for (const wchar_t *p = roots[i]; *p; p++) h = (h ^ (uint32_t)towlower(*p)) * 16777619u;
    return h;
}


static bool cache_path(wchar_t *out)
{
    wchar_t base[MAX_PATH];
    if (SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, base) != S_OK) return false;
    swprintf(out, MAX_PATH, L"%ls\\Dock", base);
    CreateDirectoryW(out, NULL);
    wcscat(out, L"\\index.bin");
    return true;
}

typedef struct CacheHead {
    uint32_t magic, version, sig, count, nroots, pad;
    uint64_t used, scanned;
    int32_t  roots[MAX_ROOTS];
} CacheHead;

static void cache_save(const Index *ix, uint32_t sig)
{
    wchar_t path[MAX_PATH], tmp[MAX_PATH + 8];
    if (!cache_path(path)) return;
    swprintf(tmp, MAX_PATH + 8, L"%ls.tmp", path);
    HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    CacheHead h;
    memset(&h, 0, sizeof h);
    h.magic = MAGIC;
    h.version = VERSION;
    h.sig = sig;
    h.count = (uint32_t)ix->count;
    h.nroots = (uint32_t)ix->nroots;
    h.used = ix->used;
    h.scanned = ix->scanned;
    memcpy(h.roots, ix->roots, sizeof h.roots);
    DWORD wr;
    bool ok = WriteFile(f, &h, sizeof h, &wr, NULL) &&
              WriteFile(f, ix->n, (DWORD)((size_t)ix->count * sizeof(Node)), &wr, NULL) &&
              WriteFile(f, ix->pool, (DWORD)ix->used, &wr, NULL);
    CloseHandle(f);
    if (ok) MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING);
    else DeleteFileW(tmp);
}

static bool cache_load(Index *ix, uint32_t sig)
{
    wchar_t path[MAX_PATH];
    if (!cache_path(path)) return false;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    if (f == INVALID_HANDLE_VALUE) return false;
    CacheHead h;
    DWORD rd = 0;
    bool ok = ReadFile(f, &h, sizeof h, &rd, NULL) && rd == sizeof h && h.magic == MAGIC && h.version == VERSION &&
              h.sig == sig && h.count < 30000000u && h.used < ((uint64_t)1 << 30) && h.nroots <= MAX_ROOTS;
    if (ok) {
        memset(ix, 0, sizeof *ix);
        ix->cap = (int)h.count + NODE_SLACK;
        ix->pcap = (size_t)h.used + POOL_SLACK;
        ix->n = malloc((size_t)ix->cap * sizeof(Node));
        ix->pool = malloc(ix->pcap);
        DWORD nb = (DWORD)(h.count * sizeof(Node));
        ok = ix->n && ix->pool && ReadFile(f, ix->n, nb, &rd, NULL) && rd == nb &&
             ReadFile(f, ix->pool, (DWORD)h.used, &rd, NULL) && rd == (DWORD)h.used;
        if (ok) {
            ix->count = (int)h.count;
            ix->used = (size_t)h.used;
            ix->nroots = (int)h.nroots;
            ix->scanned = h.scanned;
            memcpy(ix->roots, h.roots, sizeof ix->roots);
            for (int i = 0; i < ix->count && ok; i++)
                if ((size_t)ix->n[i].name + ix->n[i].len >= ix->used || ix->n[i].parent >= i) ok = false;
            for (int r = 0; r < ix->nroots && ok; r++)
                if (ix->roots[r] < 0 || ix->roots[r] >= ix->count) ok = false;
        }
        if (!ok) ix_free(ix);
    }
    CloseHandle(f);
    return ok;
}


static int to_utf8(const wchar_t *w, char *out, int cap)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL);
    return n > 0 ? n - 1 : 0;
}

static void wait_awake(void)
{
    if (!X.stop && X.awake) WaitForSingleObject(X.awake, INFINITE);
}

void index_pause(bool pause)
{
    if (!X.awake || X.stop) return;
    if (pause) ResetEvent(X.awake);
    else SetEvent(X.awake);
}

static void scan_tree(Index *ix, int top, volatile LONG *stop)
{
    int scap = 4096, sp = 0;
    int *stack = malloc((size_t)scap * sizeof *stack);
    if (!stack) return;
    stack[sp++] = top;
    static wchar_t dir[MAX_PATH * 2], full[MAX_PATH * 2];
    static char name8[1024];
    WIN32_FIND_DATAW fd;
    int done = 0;
    while (sp && !*stop) {
        if (ix != &X.ix) wait_awake();
        int d = stack[--sp];
        if (!node_path(ix, d, dir, MAX_PATH * 2 - 4)) continue;
        size_t dl = wcslen(dir);
        swprintf(full, MAX_PATH * 2, L"%ls\\*", dir);
        HANDLE h = FindFirstFileExW(full, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            const wchar_t *nm = fd.cFileName;
            if (nm[0] == L'.' && (!nm[1] || (nm[1] == L'.' && !nm[2]))) continue;
            if (skip_attr(fd.dwFileAttributes)) continue;
            if (dl + wcslen(nm) + 2 >= MAX_PATH * 2) continue;
            swprintf(full, MAX_PATH * 2, L"%ls\\%ls", dir, nm);
            if (excluded(nm, full)) continue;
            bool isdir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            bool link = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
            int len = to_utf8(nm, name8, sizeof name8);
            int i = add_node(ix, d, name8, len, isdir ? F_DIR : 0);
            if (i >= 0 && isdir && !link) {
                if (sp == scap) {
                    int *g = realloc(stack, (size_t)scap * 2 * sizeof *g);
                    if (!g) continue;
                    stack = g;
                    scap *= 2;
                }
                stack[sp++] = i;
            }
        } while (FindNextFileW(h, &fd) && !*stop);
        FindClose(h);
        if ((++done & 1023) == 0) Sleep(0);
    }
    free(stack);
}

static CRITICAL_SECTION g_walk;
static bool g_walk_ok;

typedef struct MftRec {
    uint64_t frn;
    uint64_t pfrn;
    uint32_t name;
    uint16_t len;
    uint16_t flags;
} MftRec;

static uint64_t frn_mask(uint64_t frn) { return frn & 0x0000FFFFFFFFFFFFull; }

static int frn_find(const uint64_t *keys, const int32_t *vals, uint32_t mask, uint64_t key)
{
    uint32_t h = (uint32_t)((key * 11400714819323198485ull) >> 32) & mask;
    for (;;) {
        if (!keys[h]) return -1;
        if (keys[h] == key) return vals[h];
        h = (h + 1) & mask;
    }
}

static bool scan_ntfs_volume(Index *nx, int root_idx, const wchar_t *drive, volatile LONG *stop)
{
    if (!drive || wcslen(drive) != 2 || drive[1] != L':') return false;
    wchar_t root_path[8], fs_name[32] = L"", vol_path[16];
    swprintf(root_path, ARRAYSIZE(root_path), L"%ls\\", drive);
    if (!GetVolumeInformationW(root_path, NULL, 0, NULL, NULL, NULL, fs_name, ARRAYSIZE(fs_name)) ||
        _wcsicmp(fs_name, L"NTFS") != 0) return false;
    swprintf(vol_path, ARRAYSIZE(vol_path), L"\\\\.\\%ls", drive);
    HANDLE vol = CreateFileW(vol_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                             NULL, OPEN_EXISTING, 0, NULL);
    if (vol == INVALID_HANDLE_VALUE) return false;

    const DWORD buf_sz = 1u << 20;
    BYTE *buf = malloc(buf_sz);
    USN_JOURNAL_DATA jd = {0};
    DWORD bytes = 0;
    bool ok = buf != NULL;
    if (ok && !DeviceIoControl(vol, FSCTL_QUERY_USN_JOURNAL, NULL, 0, &jd, sizeof jd, &bytes, NULL))
        jd.NextUsn = 0x7FFFFFFFFFFFFFFFll;

    size_t rcap = 65536, rcount = 0;
    size_t pcap = 1u << 20, pused = 0;
    MftRec *recs = ok ? malloc(rcap * sizeof *recs) : NULL;
    char *mpool = ok ? malloc(pcap) : NULL;
    ok = ok && recs && mpool;

    MFT_ENUM_DATA med = { 0, 0, jd.NextUsn ? jd.NextUsn : 0x7FFFFFFFFFFFFFFFll };
    while (ok && !*stop) {
        wait_awake();
        if (*stop) break;
        if (!DeviceIoControl(vol, FSCTL_ENUM_USN_DATA, &med, sizeof med, buf, buf_sz, &bytes, NULL)) {
            DWORD err = GetLastError();
            if (err == ERROR_HANDLE_EOF) break;
            ok = false;
            break;
        }
        if (bytes < sizeof(DWORDLONG)) break;
        med.StartFileReferenceNumber = *(const DWORDLONG *)buf;
        DWORD off = sizeof(DWORDLONG);
        while (off + sizeof(USN_RECORD) <= bytes && ok && !*stop) {
            const USN_RECORD *ur = (const USN_RECORD *)(buf + off);
            if (!ur->RecordLength || off + ur->RecordLength > bytes) break;
            off += ur->RecordLength;
            if (ur->MajorVersion != 2) continue;
            int wlen = (int)(ur->FileNameLength / sizeof(wchar_t));
            if (wlen <= 0 || wlen > 512) continue;
            const wchar_t *wn = (const wchar_t *)((const BYTE *)ur + ur->FileNameOffset);
            if (wn[0] == L'$') continue;
            if (skip_attr(ur->FileAttributes)) continue;
            if (rcount == rcap) {
                size_t nc = rcap + rcap / 2;
                MftRec *g = realloc(recs, nc * sizeof *g);
                if (!g) { ok = false; break; }
                recs = g;
                rcap = nc;
            }
            char n8[1024];
            int nlen = WideCharToMultiByte(CP_UTF8, 0, wn, wlen, n8, (int)sizeof n8 - 1, NULL, NULL);
            if (nlen <= 0) continue;
            if (pused + (size_t)nlen + 1 > pcap) {
                size_t nc = pcap + pcap / 2;
                while (nc < pused + (size_t)nlen + 1) nc += nc / 2;
                char *g = realloc(mpool, nc);
                if (!g) { ok = false; break; }
                mpool = g;
                pcap = nc;
            }
            MftRec *r = &recs[rcount++];
            r->frn = frn_mask(ur->FileReferenceNumber);
            r->pfrn = frn_mask(ur->ParentFileReferenceNumber);
            r->name = (uint32_t)pused;
            r->len = (uint16_t)nlen;
            r->flags = (ur->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? F_DIR : 0;
            memcpy(mpool + pused, n8, (size_t)nlen);
            mpool[pused + (size_t)nlen] = 0;
            pused += (size_t)nlen + 1;
        }
    }
    CloseHandle(vol);
    free(buf);

    uint64_t *hkeys = NULL;
    int32_t *hvals = NULL;
    uint8_t *state = NULL;
    int32_t *nx_id = NULL;
    if (ok && !*stop && rcount > 0) {
        size_t hcap = 1024;
        while (rcount > hcap - hcap / 3) hcap <<= 1;
        uint32_t mask = (uint32_t)(hcap - 1);
        hkeys = calloc(hcap, sizeof *hkeys);
        hvals = malloc(hcap * sizeof *hvals);
        state = calloc(rcount, 1);
        nx_id = malloc(rcount * sizeof *nx_id);
        ok = hkeys && hvals && state && nx_id;
        if (ok) {
            for (size_t i = 0; i < rcount; i++) {
                nx_id[i] = -1;
                uint64_t k = recs[i].frn ? recs[i].frn : 1;
                uint32_t h = (uint32_t)((k * 11400714819323198485ull) >> 32) & mask;
                while (hkeys[h]) h = (h + 1) & mask;
                hkeys[h] = k;
                hvals[h] = (int32_t)i;
            }
            int32_t *chain = malloc(128 * sizeof *chain);
            wchar_t wnm[520], full[MAX_PATH * 2];
            for (size_t i = 0; i < rcount && !*stop && chain; i++) {
                if (state[i]) continue;
                int depth = 0;
                int cur = (int)i;
                int resolved = -1;
                while (cur >= 0 && depth < 128) {
                    if (state[cur] == 2 || state[cur] == 3) { resolved = state[cur]; break; }
                    if (state[cur] == 1) { resolved = 3; break; }
                    state[cur] = 1;
                    chain[depth++] = cur;
                    uint64_t pfrn = recs[cur].pfrn;
                    if (pfrn == 5) { resolved = 2; break; }
                    cur = frn_find(hkeys, hvals, mask, pfrn ? pfrn : 1);
                    if (cur < 0) { resolved = 3; break; }
                }
                if (resolved < 0) resolved = 3;
                int parent_nx = root_idx;
                for (int k = depth - 1; k >= 0; k--) {
                    int idx = chain[k];
                    if (resolved == 2) {
                        const MftRec *r = &recs[idx];
                        int m = MultiByteToWideChar(CP_UTF8, 0, mpool + r->name, r->len, wnm, 511);
                        if (m > 0) {
                            wnm[m] = 0;
                            full[0] = 0;
                            if (X.exclude[0]) {
                                if (parent_nx == root_idx) swprintf(full, ARRAYSIZE(full), L"%ls\\%ls", drive, wnm);
                                else {
                                    wchar_t pp[MAX_PATH * 2 - 4];
                                    if (node_path(nx, parent_nx, pp, ARRAYSIZE(pp)))
                                        swprintf(full, ARRAYSIZE(full), L"%ls\\%ls", pp, wnm);
                                }
                            }
                            if (excluded(wnm, full)) {
                                resolved = 3;
                                state[idx] = 3;
                                continue;
                            }
                        }
                        if (nx_id[idx] < 0)
                            nx_id[idx] = add_node(nx, parent_nx, mpool + r->name, r->len, r->flags);
                        if (nx_id[idx] < 0) { resolved = 3; state[idx] = 3; continue; }
                        parent_nx = nx_id[idx];
                        state[idx] = 2;
                    } else {
                        state[idx] = 3;
                    }
                }
            }
            free(chain);
        }
    }
    free(hkeys);
    free(hvals);
    free(state);
    free(nx_id);
    free(recs);
    free(mpool);
    return ok && !*stop;
}

static DWORD WINAPI scan_main(void *arg)
{
    (void)arg;
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    DWORD t0 = GetTickCount();
    Index nx;
    memset(&nx, 0, sizeof nx);
    wchar_t roots[MAX_ROOTS][MAX_PATH];
    int nr = list_roots(X.scope, roots);
    char name8[MAX_PATH * 3];
    bool used_mft = false;
    EnterCriticalSection(&g_walk);
    for (int r = 0; r < nr && !X.stop; r++) {
        int len = to_utf8(roots[r], name8, sizeof name8);
        int i = add_node(&nx, -1, name8, len, F_DIR);
        if (i < 0) continue;
        nx.roots[nx.nroots++] = i;
        if (scan_ntfs_volume(&nx, i, roots[r], &X.stop)) used_mft = true;
        else scan_tree(&nx, i, &X.stop);
    }
    LeaveCriticalSection(&g_walk);
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    nx.scanned = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    if (!X.stop && (ix_share_names(&nx), ix_trim(&nx), hash_rebuild(&nx, nx.count))) {
        AcquireSRWLockExclusive(&X.lock);
        Index old = X.ix;
        X.ix = nx;
        ReleaseSRWLockExclusive(&X.lock);
        ix_free(&old);
        trace("index: %s %d entries, %u KB of names, in %lu ms", used_mft ? "mft" : "walk", nx.count,
              (unsigned)(nx.used / 1024), GetTickCount() - t0);
        AcquireSRWLockShared(&X.lock);
        cache_save(&X.ix, X.sig);
        ReleaseSRWLockShared(&X.lock);
        InterlockedExchange(&X.dirty, 0);
    } else {
        ix_free(&nx);
    }
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    InterlockedExchange(&X.scanning, 0);
    refresh_query();
    system_changed();
    return 0;
}

static void rescan_soon(void)
{
    if (InterlockedCompareExchange(&X.scanning, 1, 0) != 0) return;
    HANDLE t = CreateThread(NULL, 0, scan_main, NULL, 0, NULL);
    if (t) CloseHandle(t);
    else InterlockedExchange(&X.scanning, 0);
}


static int resolve(const Index *ix, const wchar_t *path, bool parent_only, const wchar_t **leaf)
{
    int cur = -1;
    for (int r = 0; r < ix->nroots; r++) {
        int ri = ix->roots[r];
        wchar_t rp[MAX_PATH];
        if (!node_path(ix, ri, rp, MAX_PATH)) continue;
        size_t n = wcslen(rp);
        if (!_wcsnicmp(path, rp, n) && (path[n] == L'\\' || path[n] == 0)) { cur = ri; path += n; break; }
    }
    if (cur < 0) return -1;
    char name8[1024];
    while (*path == L'\\') path++;
    while (*path) {
        const wchar_t *e = path;
        while (*e && *e != L'\\') e++;
        if (parent_only && !*e) { if (leaf) *leaf = path; return cur; }
        wchar_t part[MAX_PATH];
        size_t n = (size_t)(e - path);
        if (n >= MAX_PATH) return -1;
        wcsncpy(part, path, n);
        part[n] = 0;
        int len = to_utf8(part, name8, sizeof name8);
        cur = find_child(ix, cur, name8, len);
        if (cur < 0) return -1;
        path = *e ? e + 1 : e;
    }
    return cur;
}

static void on_added(const wchar_t *full)
{
    const wchar_t *leaf = NULL;
    AcquireSRWLockShared(&X.lock);
    int known = resolve(&X.ix, full, true, &leaf);
    ReleaseSRWLockShared(&X.lock);
    if (known < 0) return;
    WIN32_FILE_ATTRIBUTE_DATA ad;
    if (!GetFileAttributesExW(full, GetFileExInfoStandard, &ad) || skip_attr(ad.dwFileAttributes)) return;
    const wchar_t *nm = wcsrchr(full, L'\\');
    if (!nm || excluded(nm + 1, full)) return;
    EnterCriticalSection(&g_walk);
    AcquireSRWLockExclusive(&X.lock);
    Index *ix = &X.ix;
    int parent = resolve(ix, full, true, &leaf);
    if (parent >= 0 && leaf && *leaf) {
        char name8[1024];
        int len = to_utf8(leaf, name8, sizeof name8);
        if (find_child(ix, parent, name8, len) < 0) {
            bool isdir = (ad.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            int i = add_node(ix, parent, name8, len, isdir ? F_DIR : 0);
            if (i >= 0 && isdir && !(ad.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) scan_tree(ix, i, &X.stop);
            InterlockedExchange(&X.dirty, 1);
        }
    }
    ReleaseSRWLockExclusive(&X.lock);
    LeaveCriticalSection(&g_walk);
}

static void on_removed(const wchar_t *full)
{
    AcquireSRWLockShared(&X.lock);
    int known = resolve(&X.ix, full, false, NULL);
    ReleaseSRWLockShared(&X.lock);
    if (known < 0) return;
    AcquireSRWLockExclusive(&X.lock);
    int i = resolve(&X.ix, full, false, NULL);
    if (i >= 0 && X.ix.n[i].parent >= 0) {
        X.ix.n[i].flags |= F_DEAD;
        InterlockedExchange(&X.dirty, 1);
    }
    ReleaseSRWLockExclusive(&X.lock);
}

typedef struct WatchArg { int k; wchar_t base[MAX_PATH]; } WatchArg;

static DWORD WINAPI watch_main(void *arg)
{
    WatchArg *wa = arg;
    HANDLE h = X.watch[wa->k];
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_LOWEST);
    DWORD *buf = malloc(64 * 1024);
    wchar_t *full = malloc(MAX_PATH * 2 * sizeof(wchar_t)), *name = malloc(MAX_PATH * sizeof(wchar_t));
    while (buf && full && name && !X.stop) {
        DWORD got = 0;
        if (!ReadDirectoryChangesW(h, buf, 64 * 1024, TRUE, FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME,
                                   &got, NULL, NULL))
            break;
        wait_awake();
        if (X.stop) break;
        if (got == 0) { rescan_soon(); continue; }
        if (X.scanning) continue;
        const FILE_NOTIFY_INFORMATION *fi = (const FILE_NOTIFY_INFORMATION *)buf;
        for (;;) {
            int n = (int)(fi->FileNameLength / sizeof(wchar_t));
            if (n >= MAX_PATH) n = MAX_PATH - 1;
            wcsncpy(name, fi->FileName, (size_t)n);
            name[n] = 0;
            swprintf(full, MAX_PATH * 2, L"%ls\\%ls", wa->base, name);
            if (fi->Action == FILE_ACTION_ADDED || fi->Action == FILE_ACTION_RENAMED_NEW_NAME) on_added(full);
            else if (fi->Action == FILE_ACTION_REMOVED || fi->Action == FILE_ACTION_RENAMED_OLD_NAME) on_removed(full);
            if (!fi->NextEntryOffset) break;
            fi = (const FILE_NOTIFY_INFORMATION *)((const char *)fi + fi->NextEntryOffset);
        }
    }
    free(buf);
    free(full);
    free(name);
    free(wa);
    return 0;
}

static void start_watchers(void)
{
    wchar_t roots[MAX_ROOTS][MAX_PATH];
    int n = list_roots(X.scope, roots);
    for (int i = 0; i < n && X.nwatch < MAX_ROOTS; i++) {
        wchar_t p[MAX_PATH + 2];
        swprintf(p, MAX_PATH + 2, L"%ls\\", roots[i]);
        HANDLE h = CreateFileW(p, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        if (h == INVALID_HANDLE_VALUE) continue;
        WatchArg *wa = calloc(1, sizeof *wa);
        if (!wa) { CloseHandle(h); continue; }
        int k = X.nwatch++;
        X.watch[k] = h;
        wa->k = k;
        wcsncpy(wa->base, roots[i], MAX_PATH - 1);
        X.watch_thread[k] = CreateThread(NULL, 0, watch_main, wa, 0, NULL);
        if (!X.watch_thread[k]) free(wa);
    }
}

static void stop_watchers(void)
{
    for (int k = 0; k < X.nwatch; k++) {
        CancelIoEx(X.watch[k], NULL);
        if (X.watch_thread[k]) {
            WaitForSingleObject(X.watch_thread[k], 2000);
            CloseHandle(X.watch_thread[k]);
        }
        CloseHandle(X.watch[k]);
    }
    X.nwatch = 0;
}


typedef struct Cand { double score; int node; bool executable_match; } Cand;

static void heap_push(Cand *h, int *n, int cap, Cand c)
{
    if (*n < cap) {
        int i = (*n)++;
        h[i] = c;
        while (i && h[(i - 1) / 2].score > h[i].score) {
            Cand t = h[i]; h[i] = h[(i - 1) / 2]; h[(i - 1) / 2] = t;
            i = (i - 1) / 2;
        }
        return;
    }
    if (c.score <= h[0].score) return;
    h[0] = c;
    int i = 0;
    for (;;) {
        int l = 2 * i + 1, r = l + 1, m = i;
        if (l < *n && h[l].score < h[m].score) m = l;
        if (r < *n && h[r].score < h[m].score) m = r;
        if (m == i) break;
        Cand t = h[i]; h[i] = h[m]; h[m] = t;
        i = m;
    }
}

static int by_score(const void *a, const void *b)
{
    double x = ((const Cand *)a)->score, y = ((const Cand *)b)->score;
    return x < y ? 1 : x > y ? -1 : ((const Cand *)a)->node - ((const Cand *)b)->node;
}

static double node_path_weight(const Index *ix, int parent)
{
    double penalty = 0.0, bonus = 0.0;
    int p = parent;
    for (int depth = 0; p >= 0 && depth < 12; depth++) {
        const Node *nd = &ix->n[p];
        double w = search_folder_weight_utf8(ix->pool + nd->name, nd->len);
        if (w < penalty) penalty = w;
        else if (w > bonus) bonus = w;
        p = nd->parent;
    }
    return penalty < 0.0 ? penalty : bonus;
}

static bool token_matches_ancestors(const Index *ix, int parent, const wchar_t *tok, int tlen)
{
    int p = parent;
    for (int depth = 0; p >= 0 && depth < 8; depth++) {
        const Node *nd = &ix->n[p];
        wchar_t wp[128], fp[128];
        int m = MultiByteToWideChar(CP_UTF8, 0, ix->pool + nd->name, nd->len, wp, 127);
        if (m > 0) {
            wp[m] = 0;
            int lf = search_fold_copy(wp, fp, 128, NULL, NULL);
            if (search_find_folded_w(fp, lf, NULL, tok, tlen, NULL) >= 0) return true;
        }
        p = nd->parent;
    }
    return false;
}

static void run_query(const wchar_t *wq, LONG revision)
{
    char q[512];
    int ql = to_utf8(wq, q, sizeof q);
    wchar_t wtok[SEARCH_MAX_TOKENS][64];
    int wtlen[SEARCH_MAX_TOKENS];
    int nt = search_split_tokens_w(wq, wtok, wtlen);
    bool ascii = search_is_ascii(wq);
    char atok[SEARCH_MAX_TOKENS][64];
    int wlen = (int)wcslen(wq);
    if (ascii) {
        for (int t = 0; t < nt; t++) {
            for (int j = 0; j < wtlen[t]; j++) atok[t][j] = (char)wtok[t][j];
            atok[t][wtlen[t]] = 0;
        }
    }
    SearchHit *hits = calloc(HIT_MAX, sizeof *hits);
    if (!hits) return;
    int nh = 0;
    if (ql > 0 && nt > 0) {
        for (int j = 0; ascii && j < ql; j++)
            q[j] = (char)search_ascii_lower((unsigned char)q[j]);
        Cand heap[HIT_MAX * 2];
        int hn = 0;
        AcquireSRWLockShared(&X.lock);
        const Index *ix = &X.ix;
        if (!ix->count && (X.booting || X.scanning)) {
            ReleaseSRWLockShared(&X.lock);
            free(hits);
            return;
        }
        for (int i = 0; i < ix->count; i++) {
            if (!(i & 4095) && (X.stop || revision != X.query_revision)) break;
            const Node *nd = &ix->n[i];
            if ((nd->flags & F_DEAD) || nd->parent < 0) continue;
            const char *nm = ix->pool + nd->name;
            double sc = -1e9;
            bool executable = false;
            if (ascii && nt == 1) {
                int tlen0 = wtlen[0];
                const char *tok0 = atok[0];
                if (nd->len < tlen0) continue;
                if (wlen == 1 && search_ascii_lower((unsigned char)nm[0]) != (unsigned char)tok0[0]) continue;
                bool bnd = false;
                int pos = search_ascii_find(nm, nd->len, tok0, tlen0, &bnd);
                executable = search_executable_match(nm, nd->len, nd->flags & F_DIR, tok0, tlen0);
                if (pos >= 0) {
                    int stem = search_stem_len_utf8(nm, nd->len, (nd->flags & F_DIR) != 0);
                    if (pos == 0 && nd->len == tlen0) sc = 40.0;
                    else if (pos == 0 && stem == tlen0) sc = 32.0;
                    else if (pos == 0) sc = 14.0;
                    else if (bnd) sc = 8.0;
                    else sc = 6.0;
                    if (executable) {
                        const char *folder = ix->pool + ix->n[nd->parent].name;
                        sc += search_matches_folder(nm, nd->len - 4, folder) ? 5.0 : 3.0;
                    }
                    double len_bonus = 2.5 - 0.04 * (double)nd->len;
                    if (len_bonus > 0.0) sc += len_bonus;
                } else if (tlen0 >= 3 && nd->len <= 160) {
                    int matched = 0;
                    for (int j = 0; j < nd->len && matched < tlen0; j++)
                        if (search_ascii_lower((unsigned char)nm[j]) == (unsigned char)tok0[matched]) matched++;
                    if (matched != tlen0) continue;
                    double fz = match(tok0, nm);
                    if (fz == SCORE_MIN || fz < 0.75 * (double)tlen0) continue;
                    sc = fz > 4.5 ? 4.5 : fz;
                    double len_bonus = 1.0 - 0.02 * (double)nd->len;
                    if (len_bonus > 0.0) sc += len_bonus;
                } else {
                    continue;
                }
            } else {
                if (ascii && nt > 1) {
                    bool any_name = false;
                    for (int t = 0; t < nt; t++)
                        if (search_ascii_find(nm, nd->len, atok[t], wtlen[t], NULL) >= 0) { any_name = true; break; }
                    if (!any_name) continue;
                }
                wchar_t wname[256], fname[256];
                bool ws[256];
                int m = MultiByteToWideChar(CP_UTF8, 0, nm, nd->len, wname, 255);
                if (m <= 0) continue;
                wname[m] = 0;
                int lf = search_fold_copy(wname, fname, 256, ws, NULL);
                int name_hits = 0;
                bool all_ok = true, all_bnd = true;
                int first_pos = -1;
                for (int t = 0; t < nt; t++) {
                    bool bnd = false;
                    int pos = search_find_folded_w(fname, lf, ws, wtok[t], wtlen[t], &bnd);
                    if (pos >= 0) {
                        name_hits++;
                        if (!bnd) all_bnd = false;
                        if (t == 0) first_pos = pos;
                    } else if (nt == 1 || !token_matches_ancestors(ix, nd->parent, wtok[t], wtlen[t])) {
                        all_ok = false;
                        break;
                    } else {
                        all_bnd = false;
                    }
                }
                if (!all_ok || name_hits == 0) continue;
                if (nt == 1 && wtlen[0] == 1 && first_pos != 0) continue;
                if (nt == 1 && first_pos == 0 && lf == wtlen[0]) sc = 40.0;
                else if (nt == 1 && first_pos == 0 && search_stem_len_utf8(nm, nd->len, (nd->flags & F_DIR) != 0) == ql) sc = 32.0;
                else if (nt == 1 && first_pos == 0) sc = 14.0;
                else sc = 6.0 + (double)name_hits * 2.5 + (all_bnd ? 2.0 : 0.0);
                double len_bonus = 2.5 - 0.04 * (double)lf;
                if (len_bonus > 0.0) sc += len_bonus;
            }
            sc += node_path_weight(ix, nd->parent);
            Cand c = { sc, i, executable };
            heap_push(heap, &hn, HIT_MAX * 2, c);
        }
        qsort(heap, (size_t)hn, sizeof heap[0], by_score);
        for (int k = 0; k < hn && nh < HIT_MAX; k++) {
            SearchHit *h = &hits[nh];
            if (!node_path(ix, heap[k].node, h->path, MAX_PATH)) continue;
            const Node *nd = &ix->n[heap[k].node];
            int wgot = MultiByteToWideChar(CP_UTF8, 0, ix->pool + nd->name, nd->len, h->name, 127);
            h->name[wgot > 0 ? wgot : 0] = 0;
            h->dir = (nd->flags & F_DIR) != 0;
            h->score = heap[k].score;
            h->executable_match = heap[k].executable_match;
            nh++;
        }
        ReleaseSRWLockShared(&X.lock);
    }
    EnterCriticalSection(&X.qlock);
    bool current = !X.stop && revision == X.query_revision;
    if (current) {
        memcpy(X.hits, hits, (size_t)nh * sizeof *hits);
        X.nhits = nh;
        wcsncpy(X.done, wq, 127);
        X.done[127] = 0;
    }
    LeaveCriticalSection(&X.qlock);
    free(hits);
    if (current) {
        if (ql >= 3 && !nh && InterlockedExchange(&X.check_on_miss, 0)) rescan_soon();
        system_changed();
    }
}

static DWORD WINAPI query_main(void *arg)
{
    (void)arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    while (WaitForSingleObject(X.qevent, INFINITE) == WAIT_OBJECT_0 && !X.stop) {
        wchar_t q[128], path[MAX_PATH];
        EnterCriticalSection(&X.qlock);
        wcscpy(q, X.query_pending ? X.want : L"");
        X.query_pending = false;
        wcscpy(path, X.details_ready ? L"" : X.selected);
        LONG revision = X.query_revision;
        LeaveCriticalSection(&X.qlock);
        if (q[0]) run_query(q, revision);
        if (path[0] && revision == X.query_revision && !X.stop) {
            WIN32_FILE_ATTRIBUTE_DATA data = {0};
            if (!GetFileAttributesExW(path, GetFileExInfoStandard, &data))
                data.dwFileAttributes = INVALID_FILE_ATTRIBUTES;
            EnterCriticalSection(&X.qlock);
            bool current = revision == X.query_revision && !wcscmp(path, X.selected);
            if (current) {
                X.details = data;
                X.details_ready = true;
            }
            LeaveCriticalSection(&X.qlock);
            if (current) system_changed();
        }
    }
    return 0;
}

void index_query(const wchar_t *query)
{
    if (!X.started && (!query[0] || !start_index())) return;
    if (!X.qthread) return;
    touch();
    EnterCriticalSection(&X.qlock);
    wcsncpy(X.want, query, 127);
    X.want[127] = 0;
    InterlockedIncrement(&X.query_revision);
    X.done[0] = 0;
    X.selected[0] = 0;
    X.details_ready = false;
    X.query_pending = query[0] != 0;
    X.nhits = 0;
    LeaveCriticalSection(&X.qlock);
    if (query[0]) SetEvent(X.qevent);
}

bool index_details(const wchar_t *path, WIN32_FILE_ATTRIBUTE_DATA *data)
{
    if (!X.started || !X.qthread || wcslen(path) >= MAX_PATH) return false;
    touch();
    EnterCriticalSection(&X.qlock);
    if (wcscmp(path, X.selected)) {
        wcscpy(X.selected, path);
        X.details_ready = false;
        SetEvent(X.qevent);
    }
    bool ready = X.details_ready;
    if (ready) *data = X.details;
    LeaveCriticalSection(&X.qlock);
    return ready;
}

int index_results(SearchHit *out, int cap, wchar_t *for_query, int qcap)
{
    if (for_query && qcap > 0) for_query[0] = 0;
    if (!X.started) return 0;
    EnterCriticalSection(&X.qlock);
    int n = X.nhits < cap ? X.nhits : cap;
    memcpy(out, X.hits, (size_t)n * sizeof *out);
    if (for_query && qcap > 0) {
        wcsncpy(for_query, X.done, (size_t)qcap - 1);
        for_query[qcap - 1] = 0;
    }
    LeaveCriticalSection(&X.qlock);
    return n;
}

int index_count(bool *scanning)
{
    if (scanning) *scanning = X.scanning != 0 || (X.booting && X.ix.count == 0);
    if (!X.started) return 0;
    AcquireSRWLockShared(&X.lock);
    int n = X.ix.count;
    ReleaseSRWLockShared(&X.lock);
    return n;
}


static void hash_loaded(void)
{
    EnterCriticalSection(&g_walk);
    AcquireSRWLockShared(&X.lock);
    Index view = X.ix;
    view.hash = NULL;
    bool built = !X.ix.hcap && hash_rebuild(&view, view.count);
    ReleaseSRWLockShared(&X.lock);
    if (built) {
        AcquireSRWLockExclusive(&X.lock);
        if (X.ix.n == view.n && !X.ix.hcap) {
            X.ix.hash = view.hash;
            X.ix.hcap = view.hcap;
        } else free(view.hash);
        ReleaseSRWLockExclusive(&X.lock);
    }
    LeaveCriticalSection(&g_walk);
}

static DWORD WINAPI boot_main(void *arg)
{
    (void)arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    Index loaded;
    bool cached = cache_load(&loaded, X.sig);
    if (cached && X.stop) { ix_free(&loaded); cached = false; }
    if (cached) {
        AcquireSRWLockExclusive(&X.lock);
        Index old = X.ix;
        X.ix = loaded;
        ReleaseSRWLockExclusive(&X.lock);
        ix_free(&old);
        system_changed();
    }
    double age_h = 1e9;
    if (cached) {
        FILETIME ft;
        GetSystemTimeAsFileTime(&ft);
        uint64_t now = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
        age_h = now > loaded.scanned ? (double)(now - loaded.scanned) / 36e9 : 0.0;
    }
    trace("index: cache %s (%d entries, %.1f h old)", cached ? "loaded" : "missing", cached ? loaded.count : 0,
          cached ? age_h : 0.0);
    if (cached && age_h < 12.0) {
        InterlockedExchange(&X.check_on_miss, 1);
        refresh_query();
        hash_loaded();
        InterlockedExchange(&X.booting, 0);
        return 0;
    }
    if (cached) {
        refresh_query();
        hash_loaded();
    }
    DWORD ms = cached ? 120000 : 0;
    for (DWORD t = 0; t < ms && !X.stop; t += 250) Sleep(250);
    bool scan = !X.stop && InterlockedCompareExchange(&X.scanning, 1, 0) == 0;
    InterlockedExchange(&X.booting, 0);
    if (scan) scan_main(NULL);
    return 0;
}

void index_apply(void)
{
    if (X.started && (!app.cfg.sr_enabled || settings_sig() != X.sig)) index_shutdown();
}

static bool start_index(void)
{
    if (!app.cfg.sr_enabled || X.scanning || X.booting) return false;
    if (!g_walk_ok) {
        InitializeCriticalSection(&g_walk);
        InitializeSRWLock(&X.lock);
        InitializeCriticalSection(&X.qlock);
        X.awake = CreateEventW(NULL, TRUE, TRUE, NULL);
        g_walk_ok = true;
    }
    X.stop = 0;
    index_pause(app.fullscreen);
    X.saved_for_release = 0;
    X.last_used = GetTickCount64();
    X.check_on_miss = 0;
    X.sig = settings_sig();
    wcsncpy(X.exclude, app.cfg.sr_exclude, 1023);
    X.exclude[1023] = 0;
    X.hidden = app.cfg.sr_hidden != 0;
    X.scope = app.cfg.sr_scope;
    X.qevent = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (!X.qevent) return false;
    X.qthread = CreateThread(NULL, 0, query_main, NULL, 0, NULL);
    if (!X.qthread) {
        CloseHandle(X.qevent);
        X.qevent = NULL;
        return false;
    }
    X.started = true;
    start_watchers();
    InterlockedExchange(&X.booting, 1);
    HANDLE t = CreateThread(NULL, 0, boot_main, NULL, 0, NULL);
    if (t) CloseHandle(t);
    else {
        InterlockedExchange(&X.booting, 0);
        rescan_soon();
    }
    return true;
}

static DWORD WINAPI save_main(void *arg)
{
    (void)arg;
    AcquireSRWLockShared(&X.lock);
    cache_save(&X.ix, X.sig);
    ReleaseSRWLockShared(&X.lock);
    InterlockedExchange(&X.saved_for_release, 1);
    InterlockedExchange(&X.saving, 0);
    return 0;
}

bool index_release_idle(void)
{
    if (!X.started) return true;
    if (X.scanning || X.booting || X.saving || GetTickCount64() - X.last_used < INDEX_IDLE_MS) return false;
    if (X.dirty && !X.saved_for_release) {
        InterlockedExchange(&X.saving, 1);
        HANDLE t = CreateThread(NULL, 0, save_main, NULL, 0, NULL);
        if (t) CloseHandle(t);
        else InterlockedExchange(&X.saving, 0);
        return false;
    }
    InterlockedExchange(&X.dirty, 0);
    index_shutdown();
    return true;
}

void index_shutdown(void)
{
    if (!X.started) return;
    InterlockedExchange(&X.stop, 1);
    if (X.awake) SetEvent(X.awake);
    stop_watchers();
    if (X.qthread) {
        SetEvent(X.qevent);
        WaitForSingleObject(X.qthread, 2000);
        CloseHandle(X.qthread);
    }
    EnterCriticalSection(&X.qlock);
    if (X.qevent) CloseHandle(X.qevent);
    X.qevent = NULL;
    X.want[0] = X.done[0] = 0;
    LeaveCriticalSection(&X.qlock);
    for (int i = 0; i < 80 && (X.scanning || X.booting); i++) Sleep(25);
    if (X.dirty && !X.scanning && X.ix.count) {
        AcquireSRWLockShared(&X.lock);
        cache_save(&X.ix, X.sig);
        ReleaseSRWLockShared(&X.lock);
        InterlockedExchange(&X.dirty, 0);
    }
    AcquireSRWLockExclusive(&X.lock);
    ix_free(&X.ix);
    ReleaseSRWLockExclusive(&X.lock);
    X.qthread = NULL;
    X.nhits = 0;
    X.started = false;
}
