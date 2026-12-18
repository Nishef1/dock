/*
 * index.c - LiteDock's own file index (see index.h).
 *
 * Layout: one Node (12 bytes) per file or folder with the index of its
 * parent, and the names in one UTF-8 pool, NUL-terminated so the fuzzy
 * matcher reads them in place. A hash of (parent, name) finds a child in
 * O(1), which is what lets the change watcher keep up with busy folders.
 *
 * Threads: the scan and the watchers write under the exclusive lock, the
 * query thread reads under the shared lock. Nothing runs when nobody types
 * and no file changes.
 */
#include "index.h"
#include "app/app.h"
#include "system/system.h"
#include "core/platform.h"
#include <match.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#define F_DIR   1
#define F_DEAD  2
#define MAX_ROOTS 26
#define MAGIC   0x5849444Cu          /* "LDIX" */
#define VERSION 2u

typedef struct Node {
    int32_t  parent;                 /* -1 for a root */
    uint32_t name;                   /* offset into the pool */
    uint16_t len;
    uint16_t flags;
} Node;

typedef struct Index {
    Node    *n;
    int      count, cap;
    char    *pool;
    size_t   used, pcap;
    int32_t *hash;                   /* open addressing, -1 = empty */
    int      hcap;                   /* power of two */
    int      roots[MAX_ROOTS];
    int      nroots;
    uint64_t scanned;                /* FILETIME of the last full scan */
} Index;

static struct {
    SRWLOCK  lock;
    Index    ix;
    volatile LONG scanning, stop, booting, dirty;
    uint32_t sig;                    /* what the index was built for */
    bool     started;
    /* watchers */
    HANDLE   watch[MAX_ROOTS], watch_thread[MAX_ROOTS];
    int      nwatch;
    /* query */
    CRITICAL_SECTION qlock;
    HANDLE   qevent, qthread;
    wchar_t  want[128];              /* the query to run */
    wchar_t  done[128];              /* the query of the results */
    SearchHit hits[HIT_MAX];
    int      nhits;
    /* the settings the current index follows (copied for the threads) */
    wchar_t  exclude[1024];
    bool     hidden;
    int      scope;
} X;

/* ---------- the structure ---------- */

static void ix_free(Index *ix)
{
    free(ix->n);
    free(ix->pool);
    free(ix->hash);
    memset(ix, 0, sizeof *ix);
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

static bool hash_rebuild(Index *ix, int want)
{
    int cap = 1024;
    while (cap < want * 2) cap <<= 1;
    int32_t *t = malloc((size_t)cap * sizeof *t);
    if (!t) return false;
    memset(t, 0xFF, (size_t)cap * sizeof *t);
    free(ix->hash);
    ix->hash = t;
    ix->hcap = cap;
    for (int i = 0; i < ix->count; i++) hash_put(ix, i);
    return true;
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

/* append a node; the hash is kept up to date when it exists */
static int add_node(Index *ix, int parent, const char *name, int len, int flags)
{
    if (len <= 0 || len > 1000) return -1;
    if (ix->count == ix->cap) {
        int cap = ix->cap ? ix->cap * 2 : 65536;
        Node *g = realloc(ix->n, (size_t)cap * sizeof *g);
        if (!g) return -1;
        ix->n = g;
        ix->cap = cap;
    }
    if (ix->used + (size_t)len + 1 > ix->pcap) {
        size_t cap = ix->pcap ? ix->pcap * 2 : (size_t)1 << 20;
        while (cap < ix->used + (size_t)len + 1) cap *= 2;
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
        if (ix->count * 2 > ix->hcap) hash_rebuild(ix, ix->count);
        else hash_put(ix, i);
    }
    return i;
}

/* the full path of a node, as UTF-16; false if it sits in a removed folder */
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

/* ---------- settings ---------- */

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
    if (scope == 1) {                                           /* the user's folders */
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

/* ---------- cache file ---------- */

static bool cache_path(wchar_t *out)
{
    wchar_t base[MAX_PATH];
    if (SHGetFolderPathW(NULL, CSIDL_LOCAL_APPDATA, NULL, 0, base) != S_OK) return false;
    swprintf(out, MAX_PATH, L"%ls\\LiteDock", base);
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
        ix->cap = (int)h.count + 1024;
        ix->pcap = (size_t)h.used + 4096;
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
            for (int i = 0; i < ix->count && ok; i++)       /* never trust a file blindly */
                if ((size_t)ix->n[i].name + ix->n[i].len >= ix->used || ix->n[i].parent >= i) ok = false;
            for (int r = 0; r < ix->nroots && ok; r++)
                if (ix->roots[r] < 0 || ix->roots[r] >= ix->count) ok = false;
            ok = ok && hash_rebuild(ix, ix->count);
        }
        if (!ok) ix_free(ix);
    }
    CloseHandle(f);
    return ok;
}

/* ---------- scanning ---------- */

static int to_utf8(const wchar_t *w, char *out, int cap)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, cap, NULL, NULL);
    return n > 0 ? n - 1 : 0;
}

/* walk one folder tree into ix below node `top` */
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
            if (i >= 0 && isdir && !link) {                  /* junctions could loop */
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

/* scan_tree's buffers are shared: one tree walk at a time */
static CRITICAL_SECTION g_walk;
static bool g_walk_ok;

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
    EnterCriticalSection(&g_walk);
    for (int r = 0; r < nr && !X.stop; r++) {
        int len = to_utf8(roots[r], name8, sizeof name8);
        int i = add_node(&nx, -1, name8, len, F_DIR);
        if (i < 0) continue;
        nx.roots[nx.nroots++] = i;
        scan_tree(&nx, i, &X.stop);
    }
    LeaveCriticalSection(&g_walk);
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    nx.scanned = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    if (!X.stop && hash_rebuild(&nx, nx.count)) {
        AcquireSRWLockExclusive(&X.lock);
        Index old = X.ix;
        X.ix = nx;
        ReleaseSRWLockExclusive(&X.lock);
        ix_free(&old);
        trace("index: %d entries, %u KB of names, in %lu ms", nx.count, (unsigned)(nx.used / 1024),
              GetTickCount() - t0);
        AcquireSRWLockShared(&X.lock);
        cache_save(&X.ix, X.sig);
        ReleaseSRWLockShared(&X.lock);
        InterlockedExchange(&X.dirty, 0);
    } else {
        ix_free(&nx);
    }
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    InterlockedExchange(&X.scanning, 0);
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

/* ---------- following changes ---------- */

/* the node for a full path, or -1; with parent_only, the node of its folder
   and the last name in *leaf */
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
    /* most changes happen in folders that are not indexed (caches, temp):
       find that out before touching the disk */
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
        X.ix.n[i].flags |= F_DEAD;                            /* children become unreachable */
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
            break;                                            /* cancelled at shutdown */
        if (X.stop) break;
        if (got == 0) { rescan_soon(); continue; }           /* too many changes at once */
        if (X.scanning) continue;                             /* the scan will see them */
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

/* ---------- queries ---------- */

typedef struct Cand { double score; int node; } Cand;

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
    return x < y ? 1 : x > y ? -1 : 0;
}

static void run_query(const wchar_t *wq)
{
    char q[512];
    int ql = to_utf8(wq, q, sizeof q);
    SearchHit *hits = calloc(HIT_MAX, sizeof *hits);
    if (!hits) return;
    int nh = 0;
    if (ql > 0) {
        Cand heap[HIT_MAX * 2];
        int hn = 0;
        AcquireSRWLockShared(&X.lock);
        const Index *ix = &X.ix;
        for (int i = 0; i < ix->count; i++) {
            const Node *nd = &ix->n[i];
            if ((nd->flags & F_DEAD) || nd->parent < 0) continue;
            const char *nm = ix->pool + nd->name;
            if (ql <= 2 && _strnicmp(nm, q, (size_t)ql)) continue;   /* one or two letters: names that start so */
            if (!has_match(q, nm)) continue;
            double sc = match(q, nm);
            if (sc == SCORE_MIN) continue;
            if (sc == SCORE_MAX) sc = 1000.0;
            /* letters scattered through a long name are noise; keep them only when
               they fall on word starts ("vsc" for Visual Studio Code) */
            bool sub = false;
            for (const char *h = nm; *h && !sub; h++)
                if (!_strnicmp(h, q, (size_t)ql)) sub = true;
            if (sub) sc += 1.5;
            else if (sc < 0.6 * (double)ql) continue;
            if (!_strnicmp(nm, q, (size_t)ql)) sc += 2.0;            /* starts with what was typed */
            if (nd->len == ql) sc += 1.0;                              /* the whole name */
            Cand c = { sc, i };
            heap_push(heap, &hn, HIT_MAX * 2, c);
        }
        qsort(heap, (size_t)hn, sizeof heap[0], by_score);
        for (int k = 0; k < hn && nh < HIT_MAX; k++) {
            SearchHit *h = &hits[nh];
            if (!node_path(ix, heap[k].node, h->path, MAX_PATH)) continue;   /* in a removed folder */
            const Node *nd = &ix->n[heap[k].node];
            MultiByteToWideChar(CP_UTF8, 0, ix->pool + nd->name, -1, h->name, 128);
            h->name[127] = 0;
            h->dir = (nd->flags & F_DIR) != 0;
            h->score = heap[k].score;
            nh++;
        }
        ReleaseSRWLockShared(&X.lock);
    }
    EnterCriticalSection(&X.qlock);
    memcpy(X.hits, hits, (size_t)nh * sizeof *hits);
    X.nhits = nh;
    wcsncpy(X.done, wq, 127);
    X.done[127] = 0;
    LeaveCriticalSection(&X.qlock);
    free(hits);
    system_changed();
}

static DWORD WINAPI query_main(void *arg)
{
    (void)arg;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    while (WaitForSingleObject(X.qevent, INFINITE) == WAIT_OBJECT_0 && !X.stop) {
        wchar_t q[128];
        EnterCriticalSection(&X.qlock);
        wcsncpy(q, X.want, 127);
        q[127] = 0;
        LeaveCriticalSection(&X.qlock);
        run_query(q);
    }
    return 0;
}

void index_query(const wchar_t *query)
{
    if (!X.started) index_apply();
    if (!X.qthread) return;
    EnterCriticalSection(&X.qlock);
    wcsncpy(X.want, query, 127);
    X.want[127] = 0;
    LeaveCriticalSection(&X.qlock);
    SetEvent(X.qevent);
}

int index_results(SearchHit *out, int cap, wchar_t *for_query, int qcap)
{
    if (!X.started) return 0;
    EnterCriticalSection(&X.qlock);
    int n = X.nhits < cap ? X.nhits : cap;
    memcpy(out, X.hits, (size_t)n * sizeof *out);
    if (for_query) {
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

/* ---------- life cycle ---------- */

/* loads the cache, then freshens it once the desktop has settled (or soon,
   without a cache); runs off the UI thread so startup never waits on disk */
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
    /* the watchers keep a loaded index current while LiteDock runs; a full scan
       again is only needed for changes made while it was not running, so a fresh
       cache (under 12 hours old) is trusted as it is */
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
        InterlockedExchange(&X.booting, 0);
        return 0;
    }
    /* let the desktop settle first: two minutes with an old cache, ten seconds without */
    DWORD ms = cached ? 120000 : 10000;
    for (DWORD t = 0; t < ms && !X.stop; t += 250) Sleep(250);
    if (!X.stop && InterlockedCompareExchange(&X.scanning, 1, 0) == 0) scan_main(NULL);
    InterlockedExchange(&X.booting, 0);
    return 0;
}

void index_apply(void)
{
    if (!g_walk_ok) {
        InitializeCriticalSection(&g_walk);
        InitializeSRWLock(&X.lock);
        InitializeCriticalSection(&X.qlock);
        g_walk_ok = true;
    }
    if (!app.cfg.sr_enabled) {
        if (X.started) index_shutdown();
        return;
    }
    uint32_t sig = settings_sig();
    if (X.started && sig == X.sig) return;
    if (X.started) index_shutdown();
    if (X.scanning || X.booting) return;                     /* an old scan is still stopping */
    X.stop = 0;
    X.sig = sig;
    wcsncpy(X.exclude, app.cfg.sr_exclude, 1023);
    X.exclude[1023] = 0;
    X.hidden = app.cfg.sr_hidden != 0;
    X.scope = app.cfg.sr_scope;
    X.started = true;
    X.qevent = CreateEventW(NULL, FALSE, FALSE, NULL);
    X.qthread = CreateThread(NULL, 0, query_main, NULL, 0, NULL);
    start_watchers();
    InterlockedExchange(&X.booting, 1);
    HANDLE t = CreateThread(NULL, 0, boot_main, NULL, 0, NULL);
    if (t) CloseHandle(t);
    else InterlockedExchange(&X.booting, 0);
}

void index_shutdown(void)
{
    if (!X.started) return;
    InterlockedExchange(&X.stop, 1);
    stop_watchers();
    if (X.qthread) {
        SetEvent(X.qevent);
        WaitForSingleObject(X.qthread, 2000);
        CloseHandle(X.qthread);
    }
    if (X.qevent) CloseHandle(X.qevent);
    for (int i = 0; i < 80 && (X.scanning || X.booting); i++) Sleep(25);   /* both notice stop quickly */
    if (X.dirty && !X.scanning && X.ix.count) {               /* keep what the watchers saw */
        AcquireSRWLockShared(&X.lock);
        cache_save(&X.ix, X.sig);
        ReleaseSRWLockShared(&X.lock);
        InterlockedExchange(&X.dirty, 0);
    }
    AcquireSRWLockExclusive(&X.lock);
    ix_free(&X.ix);
    ReleaseSRWLockExclusive(&X.lock);
    X.qthread = X.qevent = NULL;
    X.nhits = 0;
    X.started = false;
}
