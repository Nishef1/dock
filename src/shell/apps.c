/*
 * apps.c - which pinned apps are running, which other apps are running,
 * and activating / cycling / minimising their windows.
 *
 * Windows are matched to dock items the same way the taskbar groups them:
 * by the packaged AppUserModelID when there is one (Store / UWP / Terminal),
 * by an explicit per-window AUMID, and otherwise by executable path.
 */
#include "shell.h"
#include <shellapi.h>
#include <shobjidl.h>
#include <propsys.h>
#include <dwmapi.h>
#include <string.h>
#include <wchar.h>

static const GUID kIID_IPropStore = {0x886D8EEB,0x8CF2,0x4446,{0x8D,0x02,0xCD,0xBA,0x1D,0xBD,0xCF,0x99}};
static const PROPERTYKEY kPKEY_AUMID = {{0x9F4C2855,0x9F79,0x4B39,{0xA8,0xD0,0xE1,0xD4,0x2D,0xE1,0xD5,0xF3}}, 5};

typedef LONG (WINAPI *GetAumidFn)(HANDLE, UINT32 *, PWSTR);

typedef struct ProcInfo {
    DWORD   pid;
    wchar_t exe[MAX_PATH];        /* lower case */
    wchar_t aumid[256];           /* packaged apps only */
} ProcInfo;

typedef struct ScanCtx {
    Item    *items;
    int     *count;
    int      cap;
    bool     show_running;
    bool     added;
    const HWND *self;
    int      nself;
    ProcInfo procs[96];
    int      nprocs;
} ScanCtx;

static GetAumidFn get_aumid_fn(void)
{
    static GetAumidFn fn;
    static bool tried;
    if (!tried) {
        tried = true;
        HMODULE k = GetModuleHandleW(L"kernel32.dll");
        if (k) fn = (GetAumidFn)(void *)GetProcAddress(k, "GetApplicationUserModelId");
    }
    return fn;
}

static const ProcInfo *proc_info(ScanCtx *c, DWORD pid)
{
    for (int i = 0; i < c->nprocs; i++)
        if (c->procs[i].pid == pid) return &c->procs[i];
    if (c->nprocs >= (int)(sizeof c->procs / sizeof c->procs[0])) return NULL;

    ProcInfo *p = &c->procs[c->nprocs];
    memset(p, 0, sizeof *p);
    p->pid = pid;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (h) {
        DWORD n = MAX_PATH;
        if (QueryFullProcessImageNameW(h, 0, p->exe, &n)) CharLowerW(p->exe);
        GetAumidFn fn = get_aumid_fn();
        if (fn) {
            UINT32 len = 256;
            if (fn(h, &len, p->aumid) != ERROR_SUCCESS) p->aumid[0] = 0;
        }
        CloseHandle(h);
    }
    c->nprocs++;
    return p;
}

static void window_aumid(HWND h, wchar_t *out, int cap)
{
    out[0] = 0;
    IPropertyStore *ps = NULL;
    if (FAILED(SHGetPropertyStoreForWindow(h, &kIID_IPropStore, (void **)&ps)) || !ps) return;
    PROPVARIANT v;
    memset(&v, 0, sizeof v);
    if (SUCCEEDED(IPropertyStore_GetValue(ps, &kPKEY_AUMID, &v)) && v.vt == VT_LPWSTR && v.pwszVal) {
        wcsncpy(out, v.pwszVal, (size_t)cap - 1);
        out[cap - 1] = 0;
    }
    PropVariantClear(&v);
    IPropertyStore_Release(ps);
}

/* the same rules the taskbar uses to decide whether a window gets a button */
static bool is_app_window(HWND h)
{
    if (!IsWindowVisible(h)) return false;
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return false;
    HWND owner = GetWindow(h, GW_OWNER);
    if (owner && !(ex & WS_EX_APPWINDOW)) return false;
    if ((ex & WS_EX_NOACTIVATE) && !(ex & WS_EX_APPWINDOW)) return false;
    int cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked)
        return false;
    if (GetWindowTextLengthW(h) == 0) return false;
    wchar_t cls[64];
    if (GetClassNameW(h, cls, 64)) {
        if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") ||
            !wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd"))
            return false;
    }
    return true;
}

static bool ends_with(const wchar_t *s, const wchar_t *suffix)
{
    size_t a = wcslen(s), b = wcslen(suffix);
    return a >= b && wcscmp(s + a - b, suffix) == 0;
}

static BOOL CALLBACK enum_cb(HWND h, LPARAM lp)
{
    ScanCtx *c = (ScanCtx *)lp;
    for (int i = 0; i < c->nself; i++)
        if (h == c->self[i]) return TRUE;
    DWORD owner_pid = 0;                       /* LiteDock's own windows, e.g. its settings */
    GetWindowThreadProcessId(h, &owner_pid);
    if (owner_pid == GetCurrentProcessId()) return TRUE;
    if (!is_app_window(h)) return TRUE;

    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    const ProcInfo *pi = proc_info(c, pid);
    if (!pi || !pi->exe[0]) return TRUE;

    const wchar_t *exe = pi->exe;
    const wchar_t *pkg = pi->aumid;
    wchar_t waumid[256];
    window_aumid(h, waumid, 256);

    /* UWP apps live inside ApplicationFrameHost; find the real app */
    if (ends_with(exe, L"\\applicationframehost.exe")) {
        HWND core = FindWindowExW(h, NULL, L"Windows.UI.Core.CoreWindow", NULL);
        DWORD cpid = 0;
        if (core) GetWindowThreadProcessId(core, &cpid);
        const ProcInfo *ci = cpid ? proc_info(c, cpid) : NULL;
        if (ci && ci->exe[0]) {
            exe = ci->exe;
            pkg = ci->aumid;
        } else if (waumid[0]) {
            exe = L"";
            pkg = waumid;
        } else {
            return TRUE;
        }
    }

    Item *items = c->items;
    int found = -1;
    for (int i = 0; i < *c->count && found < 0; i++) {
        Item *it = &items[i];
        if (it->kind != ITEM_APP) continue;
        if (it->match_aumid[0] &&
            ((pkg[0] && !_wcsicmp(it->match_aumid, pkg)) ||
             (waumid[0] && !_wcsicmp(it->match_aumid, waumid))))
            found = i;
        else if (it->match_exe[0] && exe[0] && !wcscmp(it->match_exe, exe))
            found = i;
    }

    if (found < 0) {
        if (!c->show_running || *c->count >= c->cap) return TRUE;
        Item *it = &items[*c->count];
        memset(it, 0, sizeof *it);
        it->kind = ITEM_APP;
        it->pinned = false;
        it->alive = true;
        it->bounce_t = -1.f;
        it->presence = 0.f;
        it->presence_target = 1.f;
        it->entry = -1;
        if (pkg[0])
            swprintf(it->path, PATH_CAP, L"shell:AppsFolder\\%ls", pkg);
        else
            wcsncpy(it->path, exe, PATH_CAP - 1);
        item_resolve(it);
        if (pkg[0] && exe[0]) wcsncpy(it->match_exe, exe, MAX_PATH - 1);
        found = (*c->count)++;
        c->added = true;
    }

    Item *it = &items[found];
    if (it->nwin < ITEM_MAX_WINDOWS) it->wins[it->nwin++] = h;
    return TRUE;
}

ScanResult apps_scan(Item *items, int *count, int cap, bool show_running, bool keep_recent,
                     const HWND *self, int nself)
{
    static ScanCtx ctx;   /* big; keep it off the stack */
    static bool before[256];
    ScanResult res = { false, false };
    int n0 = *count;
    for (int i = 0; i < n0 && i < 256; i++) {
        before[i] = items[i].nwin > 0;
        items[i].nwin = 0;
    }

    memset(&ctx, 0, sizeof ctx);
    ctx.items = items;
    ctx.count = count;
    ctx.cap = cap;
    ctx.show_running = show_running;
    ctx.self = self;
    ctx.nself = nself;
    EnumWindows(enum_cb, (LPARAM)&ctx);

    ULONGLONG now = GetTickCount64();
    res.added = ctx.added;
    res.changed = ctx.added;
    for (int i = 0; i < *count; i++) {
        Item *it = &items[i];
        bool now_running = it->nwin > 0;
        if (now_running) it->last_used = now;
        if (i < n0 && i < 256 && now_running != before[i]) res.changed = true;
        if (it->attention && !now_running) it->attention = false;
        if (it->pinned || it->kind != ITEM_APP) continue;
        if (now_running) {
            if (!it->alive || it->recent) {
                it->alive = true;
                it->recent = false;
                it->presence_target = 1.f;
                res.changed = true;
            }
            if (!show_running) {
                it->alive = false;
                it->presence_target = 0.f;
                res.changed = true;
            }
        } else if (it->alive && !it->recent) {
            if (keep_recent && show_running) {
                it->recent = true;            /* stays in the recent-apps area */
            } else {
                it->alive = false;
                it->presence_target = 0.f;
            }
            res.changed = true;
        } else if (it->recent && !keep_recent) {
            it->recent = false;
            it->alive = false;
            it->presence_target = 0.f;
            res.changed = true;
        }
    }
    return res;
}

/* ---------- activation ---------- */

void apps_activate(HWND h)
{
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    if (SetForegroundWindow(h)) return;
    HWND fg = GetForegroundWindow();
    DWORD me = GetCurrentThreadId();
    DWORD ft = fg ? GetWindowThreadProcessId(fg, NULL) : 0;
    if (ft && ft != me) AttachThreadInput(me, ft, TRUE);
    BringWindowToTop(h);
    SetForegroundWindow(h);
    if (ft && ft != me) AttachThreadInput(me, ft, FALSE);
}

bool apps_owns_window(const Item *it, HWND h)
{
    if (!h) return false;
    HWND root = GetAncestor(h, GA_ROOTOWNER);
    for (int i = 0; i < it->nwin; i++)
        if (it->wins[i] == h || it->wins[i] == root) return true;
    return false;
}

/*
 * One click does what you expect from a dock:
 *  - app in the background  -> bring its most recent window forward
 *  - app already in front    -> show its next window, or minimise if it has one
 */
void apps_click(Item *it)
{
    if (it->nwin <= 0) return;
    HWND fg = GetForegroundWindow();
    if (apps_owns_window(it, fg)) {
        if (it->nwin > 1)
            apps_activate(it->wins[it->nwin - 1]);
        else
            ShowWindowAsync(it->wins[0], SW_MINIMIZE);
    } else {
        apps_activate(it->wins[0]);
    }
}

void apps_close(Item *it)
{
    for (int i = 0; i < it->nwin; i++)
        PostMessageW(it->wins[i], WM_CLOSE, 0, 0);
}

bool launch_item(const Item *it)
{
    wchar_t dir[PATH_CAP];
    dir[0] = 0;
    bool shellish = _wcsnicmp(it->path, L"shell:", 6) == 0 || it->path[0] == L':';
    if (!shellish) {
        wcsncpy(dir, it->path, PATH_CAP - 1);
        dir[PATH_CAP - 1] = 0;
        DWORD attr = GetFileAttributesW(dir);
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            wchar_t *s = wcsrchr(dir, L'\\');
            if (s) *s = 0; else dir[0] = 0;
        }
    }
    SHELLEXECUTEINFOW sei;
    memset(&sei, 0, sizeof sei);
    sei.cbSize = sizeof sei;
    sei.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_ASYNCOK;
    sei.lpFile = it->path;
    sei.lpParameters = it->args[0] ? it->args : NULL;
    sei.lpDirectory = dir[0] ? dir : NULL;
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
}
