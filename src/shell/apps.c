#include "shell.h"
#include "core/platform.h"
#include <shellapi.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <propsys.h>
#include <dwmapi.h>
#include <string.h>
#include <wchar.h>

static const GUID kIID_IPropStore = {0x886D8EEB,0x8CF2,0x4446,{0x8D,0x02,0xCD,0xBA,0x1D,0xBD,0xCF,0x99}};
static const PROPERTYKEY kPKEY_AUMID = {{0x9F4C2855,0x9F79,0x4B39,{0xA8,0xD0,0xE1,0xD4,0x2D,0xE1,0xD5,0xF3}}, 5};

typedef LONG (WINAPI *GetAumidFn)(HANDLE, UINT32 *, PWSTR);

typedef struct ProcInfo {
    DWORD   pid;
    wchar_t exe[MAX_PATH];
    wchar_t aumid[256];
} ProcInfo;

typedef struct ScanCtx {
    Item    *items;
    int     *count;
    int      cap;
    bool     show_running;
    bool     added;
    const HWND *self;
    int      nself;
    HWND     settings;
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

static bool eligible_app_window(HWND h, int allowed_cloak)
{
    if (!IsWindowVisible(h)) return false;
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return false;
    HWND owner = GetWindow(h, GW_OWNER);
    if (owner && !(ex & WS_EX_APPWINDOW)) return false;
    if ((ex & WS_EX_NOACTIVATE) && !(ex & WS_EX_APPWINDOW)) return false;
    int cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && (cloaked & ~allowed_cloak))
        return false;
    if (!(ex & WS_EX_APPWINDOW) && GetWindowTextLengthW(h) == 0) return false;
    wchar_t cls[64];
    if (GetClassNameW(h, cls, 64)) {
        if (!wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW") ||
            !wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Shell_SecondaryTrayWnd"))
            return false;
    }
    return true;
}

static bool is_app_window(HWND h)
{
    return eligible_app_window(h, 0);
}

static const GUID kWorkspaceManager = {0xaa509086, 0x5ca9, 0x4c25, {0x8f,0x95,0x58,0x9d,0x3c,0x07,0xb4,0x8a}};
static const GUID kWorkspaceInterface = {0xa5cd92ff, 0x29be, 0x454c, {0x8d,0x94,0xd8,0x28,0x79,0xfb,0x3f,0x1b}};
static const wchar_t workspace_key[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\VirtualDesktops";

static IVirtualDesktopManager *workspace_get(void)
{
    IVirtualDesktopManager *manager = NULL;
    CoCreateInstance(&kWorkspaceManager, NULL, CLSCTX_ALL, &kWorkspaceInterface,
                     (void **)&manager);
    return manager;
}

static bool workspace_contains(IVirtualDesktopManager *manager, HWND window)
{
    BOOL current = FALSE;
    return window && IsWindow(window) && manager &&
        SUCCEEDED(IVirtualDesktopManager_IsWindowOnCurrentVirtualDesktop(manager, window, &current)) && current;
}

bool apps_workspace_contains(HWND window)
{
    IVirtualDesktopManager *manager = workspace_get();
    bool current = workspace_contains(manager, window);
    if (manager) IVirtualDesktopManager_Release(manager);
    return current;
}

static int workspace_index(const GUID *ids, int count, const GUID *id)
{
    for (int i = 0; i < count; i++)
        if (memcmp(&ids[i], id, sizeof *id) == 0) return i;
    return -1;
}

static int workspace_state(IVirtualDesktopManager *manager, GUID *ids, int *active)
{
    GUID current = {0}, zero = {0};
    DWORD size = WORKSPACE_MAX_DESKTOPS * sizeof ids[0];
    *active = -1;
    if (RegGetValueW(HKEY_CURRENT_USER, workspace_key, L"VirtualDesktopIDs", RRF_RT_REG_BINARY,
                     NULL, ids, &size) != ERROR_SUCCESS ||
        !size || size > WORKSPACE_MAX_DESKTOPS * sizeof ids[0] || size % sizeof ids[0]) return 0;
    int count = (int)(size / sizeof ids[0]);
    for (int i = 0; i < count; i++) {
        if (memcmp(&ids[i], &zero, sizeof zero) == 0) return 0;
        for (int j = 0; j < i; j++) if (memcmp(&ids[i], &ids[j], sizeof current) == 0) return 0;
    }
    HWND foreground = GetForegroundWindow();
    bool known = manager && is_app_window(foreground) && workspace_contains(manager, foreground) &&
                 SUCCEEDED(IVirtualDesktopManager_GetWindowDesktopId(manager, foreground, &current));
    if (!known) {
        size = sizeof current;
        known = RegGetValueW(HKEY_CURRENT_USER, workspace_key, L"CurrentVirtualDesktop",
                             RRF_RT_REG_BINARY, NULL, &current, &size) == ERROR_SUCCESS &&
                size == sizeof current;
    }
    if (!known) {
        DWORD session;
        wchar_t key[160];
        if (ProcessIdToSessionId(GetCurrentProcessId(), &session) &&
            swprintf(key, ARRAYSIZE(key), L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\SessionInfo\\%lu\\VirtualDesktops", session) > 0) {
            size = sizeof current;
            known = RegGetValueW(HKEY_CURRENT_USER, key, L"CurrentVirtualDesktop",
                                 RRF_RT_REG_BINARY, NULL, &current, &size) == ERROR_SUCCESS &&
                    size == sizeof current;
        }
    }
    if (known) *active = workspace_index(ids, count, &current);
    return *active >= 0 ? count : 0;
}

int apps_workspace_state(int *active)
{
    IVirtualDesktopManager *manager = workspace_get();
    GUID ids[WORKSPACE_MAX_DESKTOPS];
    int count = workspace_state(manager, ids, active);
    if (manager) IVirtualDesktopManager_Release(manager);
    return count;
}

typedef struct WorkspaceWindows {
    IVirtualDesktopManager *manager;
    WorkspaceSnapshot *snapshot;
    GUID ids[WORKSPACE_MAX_DESKTOPS];
    DWORD pids[WORKSPACE_WINDOWS];
    unsigned counts[WORKSPACE_BUTTONS];
    int first, last;
} WorkspaceWindows;

static BOOL CALLBACK workspace_window(HWND window, LPARAM data)
{
    WorkspaceWindows *list = (WorkspaceWindows *)data;
    WorkspaceSnapshot *snapshot = list->snapshot;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (!pid || pid == GetCurrentProcessId() || !eligible_app_window(window, DWM_CLOAKED_SHELL)) return TRUE;
    GUID id;
    if (FAILED(IVirtualDesktopManager_GetWindowDesktopId(list->manager, window, &id))) return TRUE;
    int desktop = workspace_index(list->ids, snapshot->count, &id);
    if (desktop < list->first || desktop >= list->last) return TRUE;
    HWND core = FindWindowExW(window, NULL, L"Windows.UI.Core.CoreWindow", NULL);
    if (core) GetWindowThreadProcessId(core, &pid);
    for (int i = 0; i < snapshot->n; i++)
        if (list->pids[i] == pid && snapshot->windows[i].desktop == desktop) return TRUE;
    unsigned *count = &list->counts[desktop - list->first];
    if (*count >= WORKSPACE_ICONS_PER_DESKTOP) {
        snapshot->overflow |= UINT64_C(1) << desktop;
        return TRUE;
    }
    (*count)++;
    list->pids[snapshot->n] = pid;
    snapshot->windows[snapshot->n++] = (WorkspaceWindow){window, desktop};
    return TRUE;
}

void apps_workspace_snapshot(WorkspaceSnapshot *snapshot)
{
    WorkspaceWindows list = {0};
    list.manager = workspace_get();
    list.snapshot = snapshot;
    *snapshot = (WorkspaceSnapshot){0};
    snapshot->count = workspace_state(list.manager, list.ids, &snapshot->current);
    if (list.manager) {
        if (snapshot->count) {
            list.first = workspace_first(snapshot->count, snapshot->current, WORKSPACE_BUTTONS);
            list.last = snapshot->count < list.first + WORKSPACE_BUTTONS
                ? snapshot->count : list.first + WORKSPACE_BUTTONS;
            EnumWindows(workspace_window, (LPARAM)&list);
        }
        IVirtualDesktopManager_Release(list.manager);
    }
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
    bool own_settings = h == c->settings;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if ((pid == GetCurrentProcessId() && !own_settings) || !is_app_window(h)) return TRUE;

    const ProcInfo *pi = own_settings ? NULL : proc_info(c, pid);
    const wchar_t *exe = pi ? pi->exe : L"";
    const wchar_t *pkg = pi ? pi->aumid : L"";
    wchar_t waumid[256];
    if (own_settings) waumid[0] = 0;
    else window_aumid(h, waumid, 256);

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
            exe = L"";
            pkg = L"";
        }
    }
    if (!pkg[0] && !exe[0] && wcschr(waumid, L'!')) pkg = waumid;

    Item *items = c->items;
    int found = -1, by_exe = -1;
    for (int i = 0; i < *c->count && found < 0; i++) {
        Item *it = &items[i];
        if (it->kind != ITEM_APP) continue;
        if (it->transient_window == h && it->transient_pid == pid) {
            if (!pkg[0] && !exe[0]) found = i;
            else if (by_exe < 0) by_exe = i;
        } else if (it->match_aumid[0] &&
                   ((pkg[0] && !_wcsicmp(it->match_aumid, pkg)) ||
                    (waumid[0] && !_wcsicmp(it->match_aumid, waumid)))) found = i;
        else if (!it->match_aumid[0] && it->match_exe[0] && exe[0] &&
                 !wcscmp(it->match_exe, exe) && by_exe < 0) by_exe = i;
    }
    if (found < 0) found = by_exe;

    if (found < 0) {
        if ((!c->show_running && !own_settings) || *c->count >= c->cap) return TRUE;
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
        else if (exe[0])
            wcsncpy(it->path, exe, PATH_CAP - 1);
        if (it->path[0]) {
            item_resolve(it);
            if (pkg[0] && exe[0]) wcsncpy(it->match_exe, exe, MAX_PATH - 1);
        } else {
            it->transient_window = h;
            it->transient_pid = pid;
            GetWindowTextW(h, it->label, ARRAYSIZE(it->label));
            if (!it->label[0]) wcscpy(it->label, L"Open window");
        }
        found = (*c->count)++;
        c->added = true;
    }

    Item *it = &items[found];
    if (it->nwin < ITEM_MAX_WINDOWS) it->wins[it->nwin++] = h;
    return TRUE;
}

ScanResult apps_scan(Item *items, int *count, int cap, bool show_running,
                     const HWND *self, int nself, HWND settings)
{
    static ScanCtx ctx;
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
    ctx.settings = settings;
    EnumWindows(enum_cb, (LPARAM)&ctx);

    res.added = ctx.added;
    res.changed = ctx.added;
    for (int i = 0; i < *count; i++) {
        Item *it = &items[i];
        bool now_running = it->nwin > 0;
        if (i < n0 && i < 256 && now_running != before[i]) res.changed = true;
        if (it->attention && !now_running) it->attention = false;
        if (it->pinned || it->kind != ITEM_APP) continue;
        bool show = now_running && (show_running || (settings && it->transient_window == settings));
        if (it->alive != show) {
            it->alive = show;
            it->presence_target = show ? 1.f : 0.f;
            res.changed = true;
        }
    }
    return res;
}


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

static bool packaged_target(const Item *it)
{
    return it->match_aumid[0] || _wcsnicmp(it->path, L"shell:AppsFolder\\", 17) == 0;
}

static bool packaged_runas(const Item *it, HWND owner, bool launch)
{
    wchar_t target[PATH_CAP];
    const wchar_t *path = it->path;
    if (it->match_aumid[0]) {
        int n = swprintf(target, ARRAYSIZE(target), L"shell:AppsFolder\\%ls", it->match_aumid);
        if (n < 0 || (size_t)n >= ARRAYSIZE(target)) return false;
        path = target;
    }
    PIDLIST_ABSOLUTE pidl = NULL;
    if (FAILED(SHParseDisplayName(path, NULL, &pidl, 0, NULL)) || !pidl) return false;
    IShellFolder *folder = NULL;
    PCUITEMID_CHILD child = NULL;
    IContextMenu *verbs = NULL;
    if (SUCCEEDED(SHBindToParent(pidl, &IID_IShellFolder, (void **)&folder, &child)) && folder && child)
        IShellFolder_GetUIObjectOf(folder, owner, 1, &child, &IID_IContextMenu, NULL, (void **)&verbs);
    bool supported = false;
    HMENU menu = verbs ? CreatePopupMenu() : NULL;
    if (menu) {
        HRESULT queried = IContextMenu_QueryContextMenu(verbs, menu, 0, 1, 0x7fff, CMF_EXTENDEDVERBS);
        if (SUCCEEDED(queried)) {
            for (UINT i = 0; i < (UINT)HRESULT_CODE(queried); i++) {
                wchar_t verb[64] = {0};
                if (FAILED(IContextMenu_GetCommandString(verbs, i, GCS_VERBW, NULL,
                                                         (LPSTR)verb, ARRAYSIZE(verb))) ||
                    _wcsicmp(verb, L"runas") != 0) continue;
                supported = true;
                if (launch) {
                    CMINVOKECOMMANDINFOEX command = {0};
                    command.cbSize = sizeof command;
                    command.fMask = CMIC_MASK_UNICODE;
                    command.hwnd = owner;
                    command.lpVerb = MAKEINTRESOURCEA(i);
                    command.lpVerbW = MAKEINTRESOURCEW(i);
                    command.lpParametersW = it->args[0] ? it->args : NULL;
                    command.nShow = SW_SHOWNORMAL;
                    supported = SUCCEEDED(IContextMenu_InvokeCommand(verbs, (LPCMINVOKECOMMANDINFO)&command));
                }
                break;
            }
        }
        DestroyMenu(menu);
    }
    if (verbs) IContextMenu_Release(verbs);
    if (folder) IShellFolder_Release(folder);
    CoTaskMemFree(pidl);
    return supported;
}

bool apps_can_run_as_admin(const Item *it)
{
    if (!it || it->kind != ITEM_APP || !it->path[0]) return false;
    if (packaged_target(it)) return packaged_runas(it, NULL, false);
    if (is_shell_path(it->path)) return false;
    const wchar_t *ext = wcsrchr(it->path, L'.');
    if (!ext) return false;
    if (!_wcsicmp(ext, L".exe")) return true;
    if (_wcsicmp(ext, L".lnk")) return false;
    const wchar_t *target_ext = wcsrchr(it->match_exe, L'.');
    return target_ext && !_wcsicmp(target_ext, L".exe");
}

static bool shell_launch(const Item *it, HWND owner, const wchar_t *verb)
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
    sei.fMask = SEE_MASK_ASYNCOK | (verb ? 0 : SEE_MASK_FLAG_NO_UI);
    sei.hwnd = owner;
    sei.lpVerb = verb;
    sei.lpFile = it->path;
    sei.lpParameters = it->args[0] ? it->args : NULL;
    sei.lpDirectory = dir[0] ? dir : NULL;
    sei.nShow = SW_SHOWNORMAL;
    return ShellExecuteExW(&sei) != FALSE;
}

bool launch_item(const Item *it)
{
    return shell_launch(it, NULL, NULL);
}

bool apps_run_as_admin(const Item *it, HWND owner)
{
    if (!it || it->kind != ITEM_APP || !it->path[0]) return false;
    if (packaged_target(it)) return packaged_runas(it, owner, true);
    return apps_can_run_as_admin(it) && shell_launch(it, owner, L"runas");
}
