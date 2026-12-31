#include "shell.h"
#include "core/platform.h"
#include <shellapi.h>
#include <shobjidl.h>
#include <shlobj.h>
#include <propsys.h>
#include <dwmapi.h>
#include <commctrl.h>
#include <string.h>
#include <wchar.h>

static const GUID kIID_IPropStore = {0x886D8EEB,0x8CF2,0x4446,{0x8D,0x02,0xCD,0xBA,0x1D,0xBD,0xCF,0x99}};
static const PROPERTYKEY kPKEY_AUMID = {{0x9F4C2855,0x9F79,0x4B39,{0xA8,0xD0,0xE1,0xD4,0x2D,0xE1,0xD5,0xF3}}, 5};

static const GUID kBhidEnumItems = { 0x94f60519, 0x2850, 0x4924, { 0xaa, 0x5a, 0xd1, 0x5e, 0x84, 0x86, 0x80, 0x39 } };
static const GUID kIidEnumShellItems = { 0x70629033, 0xe363, 0x4a28, { 0xa5, 0x67, 0x0d, 0xb7, 0x80, 0x06, 0xe6, 0xd7 } };
static const GUID kIidShellItem = { 0x43826d1e, 0xe718, 0x42ee, { 0xbc, 0x55, 0xa1, 0xe2, 0x61, 0xc3, 0x7b, 0xfe } };

void apps_visit_start(ShellAppVisitor visit, void *ctx)
{
    IShellItem *folder = NULL;
    if (!visit || FAILED(SHCreateItemFromParsingName(L"shell:AppsFolder", NULL, &kIidShellItem, (void **)&folder)) || !folder)
        return;
    IEnumShellItems *en = NULL;
    if (SUCCEEDED(IShellItem_BindToHandler(folder, NULL, &kBhidEnumItems, &kIidEnumShellItems, (void **)&en)) && en) {
        IShellItem *it = NULL;
        while (IEnumShellItems_Next(en, 1, &it, NULL) == S_OK && it) {
            LPWSTR name = NULL, id = NULL;
            IShellItem_GetDisplayName(it, SIGDN_NORMALDISPLAY, &name);
            IShellItem_GetDisplayName(it, SIGDN_PARENTRELATIVEPARSING, &id);
            bool more = true;
            if (name && id) {
                wchar_t path[PATH_CAP];
                int len = swprintf(path, ARRAYSIZE(path), L"shell:AppsFolder\\%ls", id);
                if (len > 0 && len < (int)ARRAYSIZE(path)) more = visit(name, path, ctx);
            }
            CoTaskMemFree(name);
            CoTaskMemFree(id);
            IShellItem_Release(it);
            it = NULL;
            if (!more) break;
        }
        IEnumShellItems_Release(en);
    }
    IShellItem_Release(folder);
}

typedef LONG (WINAPI *GetAumidFn)(HANDLE, UINT32 *, PWSTR);

typedef struct ProcInfo {
    DWORD   pid;
    wchar_t exe[MAX_PATH];
    wchar_t aumid[256];
} ProcInfo;

typedef struct ProcCache {
    ProcInfo entries[96];
    int      count;
} ProcCache;

typedef struct WindowIdentity {
    const wchar_t *exe, *pkg;
    wchar_t aumid[256];
} WindowIdentity;

static ProcCache g_procs;

typedef struct ScanCtx {
    Item    *items;
    int     *count;
    int      cap;
    bool     show_running;
    bool     added;
    const HWND *self;
    int      nself;
    HWND     settings;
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

static const ProcInfo *proc_info(DWORD pid)
{
    ProcCache *c = &g_procs;
    for (int i = 0; i < c->count; i++)
        if (c->entries[i].pid == pid) return &c->entries[i];
    if (c->count >= (int)ARRAYSIZE(c->entries)) return NULL;

    ProcInfo *p = &c->entries[c->count];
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
    c->count++;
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

static IShellItem *recent_document_item(IObjectArray *array, UINT index)
{
    static const IID item_iid = {0x43826d1e,0xe718,0x42ee,{0xbc,0x55,0xa1,0xe2,0x61,0xc3,0x7b,0xfe}};
    static const IID link_iid = {0x000214f9,0x0000,0x0000,{0xc0,0x00,0x00,0x00,0x00,0x00,0x00,0x46}};
    IShellItem *item = NULL;
    if (SUCCEEDED(IObjectArray_GetAt(array, index, &item_iid, (void **)&item)) && item) return item;

    IShellLinkW *link = NULL;
    if (FAILED(IObjectArray_GetAt(array, index, &link_iid, (void **)&link)) || !link) return NULL;
    wchar_t arguments[2] = L"";
    PIDLIST_ABSOLUTE pidl = NULL;
    if (SUCCEEDED(IShellLinkW_GetArguments(link, arguments, ARRAYSIZE(arguments))) && !arguments[0] &&
        SUCCEEDED(IShellLinkW_GetIDList(link, &pidl)) && pidl)
        SHCreateItemFromIDList(pidl, &item_iid, (void **)&item);
    CoTaskMemFree(pidl);
    IShellLinkW_Release(link);
    return item;
}

static int recent_documents(IApplicationDocumentLists *lists, APPDOCLISTTYPE type,
                            ProjectPath *out, int count, int cap)
{
    static const IID array_iid = {0x92ca9dcd,0x5622,0x4bba,{0xa8,0x05,0x5e,0x9f,0x54,0x1b,0xd8,0xc9}};
    if (count >= cap) return count;
    IObjectArray *array = NULL;
    if (FAILED(IApplicationDocumentLists_GetList(lists, type, (UINT)(cap - count), &array_iid, (void **)&array)) ||
        !array) return count;
    UINT total = 0;
    if (SUCCEEDED(IObjectArray_GetCount(array, &total)))
        for (UINT i = 0; i < total && count < cap; i++) {
            IShellItem *item = recent_document_item(array, i);
            if (!item) continue;
            PWSTR name = NULL;
            SFGAOF attrs = 0;
            if (SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &name)) && name && name[0] &&
                wcslen(name) < MAX_PATH && SUCCEEDED(IShellItem_GetAttributes(item, SFGAO_FOLDER, &attrs))) {
                bool duplicate = false;
                for (int j = 0; j < count && !duplicate; j++) duplicate = !_wcsicmp(out[j].path, name);
                if (!duplicate) {
                    ProjectPath *entry = &out[count++];
                    memset(entry, 0, sizeof *entry);
                    wcscpy(entry->path, name);
                    entry->folder = (attrs & SFGAO_FOLDER) != 0;
                    entry->frequent = type == ADLT_FREQUENT;
                }
            }
            CoTaskMemFree(name);
            IShellItem_Release(item);
        }
    IObjectArray_Release(array);
    return count;
}

int apps_recent(const Item *app_item, ProjectPath *out, int cap)
{
    static const CLSID class_id = {0x86bec222,0x30f2,0x47e0,{0x9f,0x25,0x60,0xd1,0x1c,0xd7,0x5c,0x28}};
    static const IID interface_id = {0x3c594f9f,0x9f30,0x47a1,{0x97,0x9a,0xc9,0xe8,0x3d,0x3d,0x0a,0x06}};
    if (!app_item || !out || cap <= 0) return 0;
    wchar_t aumid[256] = L"";
    if (app_item->nwin && IsWindow(app_item->wins[0]))
        window_aumid(app_item->wins[0], aumid, ARRAYSIZE(aumid));
    if (!aumid[0]) {
        wcsncpy(aumid, app_item->match_aumid, ARRAYSIZE(aumid) - 1);
        aumid[ARRAYSIZE(aumid) - 1] = 0;
    }
    if (!aumid[0]) return 0;

    IApplicationDocumentLists *lists = NULL;
    if (FAILED(CoCreateInstance(&class_id, NULL, CLSCTX_INPROC_SERVER, &interface_id, (void **)&lists)) || !lists)
        return 0;
    int count = 0;
    if (SUCCEEDED(IApplicationDocumentLists_SetAppID(lists, aumid))) {
        count = recent_documents(lists, ADLT_FREQUENT, out, 0, cap < 5 ? cap : 5);
        count = recent_documents(lists, ADLT_RECENT, out, count, cap);
    }
    IApplicationDocumentLists_Release(lists);
    return count;
}

void window_process_path(HWND h, wchar_t *out, DWORD cap)
{
    out[0] = 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return;
    if (!QueryFullProcessImageNameW(process, 0, out, &cap)) out[0] = 0;
    CloseHandle(process);
}

static bool app_window_visible(HWND h, bool any_desktop)
{
    if (!IsWindowVisible(h)) return false;
    LONG ex = GetWindowLongW(h, GWL_EXSTYLE);
    if (ex & WS_EX_TOOLWINDOW) return false;
    HWND owner = GetWindow(h, GW_OWNER);
    if (owner && !(ex & WS_EX_APPWINDOW)) return false;
    if ((ex & WS_EX_NOACTIVATE) && !(ex & WS_EX_APPWINDOW)) return false;
    int cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked &&
        !(any_desktop && cloaked == DWM_CLOAKED_SHELL))
        return false;
    if (!(ex & WS_EX_APPWINDOW) && GetWindowTextLengthW(h) == 0) return false;
    return !window_is_desktop(h) && !window_is_taskbar(h);
}

static bool is_app_window(HWND h)
{
    return app_window_visible(h, false);
}

static const GUID kWorkspaceManager = {0xaa509086, 0x5ca9, 0x4c25, {0x8f,0x95,0x58,0x9d,0x3c,0x07,0xb4,0x8a}};
static const GUID kWorkspaceInterface = {0xa5cd92ff, 0x29be, 0x454c, {0x8d,0x04,0xd8,0x28,0x79,0xfb,0x3f,0x1b}};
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

static int workspace_state(IVirtualDesktopManager *manager, int *active, GUID *ids_out)
{
    GUID ids[64], current = {0}, zero = {0};
    DWORD size = sizeof ids;
    *active = -1;
    if (RegGetValueW(HKEY_CURRENT_USER, workspace_key, L"VirtualDesktopIDs", RRF_RT_REG_BINARY,
                     NULL, ids, &size) != ERROR_SUCCESS ||
        !size || size > sizeof ids || size % sizeof ids[0]) return 0;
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
    if (!known) return 0;
    for (int i = 0; i < count; i++) if (memcmp(&ids[i], &current, sizeof current) == 0) {
        *active = i;
        if (ids_out) memcpy(ids_out, ids, (size_t)count * sizeof ids[0]);
        return count;
    }
    return 0;
}

typedef struct WorkspaceScan {
    IVirtualDesktopManager *manager;
    const GUID *ids;
    WorkspaceApps *out;
    DWORD own_pid;
} WorkspaceScan;

static BOOL CALLBACK workspace_window(HWND window, LPARAM data)
{
    WorkspaceScan *scan = (WorkspaceScan *)data;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    GUID desktop;
    if (pid == scan->own_pid || !app_window_visible(window, true) ||
        FAILED(IVirtualDesktopManager_GetWindowDesktopId(scan->manager, window, &desktop))) return TRUE;
    for (int d = 0; d < scan->out->count; d++) {
        if (memcmp(&scan->ids[d], &desktop, sizeof desktop)) continue;
        wchar_t exe[MAX_PATH];
        window_process_path(window, exe, MAX_PATH);
        if (!exe[0] || scan->out->apps[d] >= WORKSPACE_APPS) break;
        bool seen = false;
        for (int i = 0; i < scan->out->apps[d]; i++) seen |= !_wcsicmp(scan->out->exe[d][i], exe);
        if (!seen) wcscpy(scan->out->exe[d][scan->out->apps[d]++], exe);
        break;
    }
    return TRUE;
}

bool apps_workspace_snapshot(WorkspaceApps *out)
{
    memset(out, 0, sizeof *out);
    out->current = -1;
    IVirtualDesktopManager *manager = workspace_get();
    GUID ids[64];
    int active = -1;
    int count = workspace_state(manager, &active, ids);
    if (count > 0 && count <= WORKSPACE_MAX) {
        out->count = count;
        out->current = active;
        WorkspaceScan scan = {manager, ids, out, GetCurrentProcessId()};
        if (manager) EnumWindows(workspace_window, (LPARAM)&scan);
    } else if (count > WORKSPACE_MAX) {
        out->count = count;
        out->current = active;
    }
    if (manager) IVirtualDesktopManager_Release(manager);
    return true;
}

typedef struct AppMenuWindows {
    IVirtualDesktopManager *manager;
    HWND *windows;
    HWND target;
    DWORD pid;
    int count, cap;
} AppMenuWindows;

static BOOL CALLBACK app_menu_window(HWND window, LPARAM data)
{
    AppMenuWindows *list = (AppMenuWindows *)data;
    if (window == list->target) return TRUE;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    if (pid == list->pid && is_app_window(window) &&
        (!list->manager || workspace_contains(list->manager, window)))
        list->windows[list->count++] = window;
    return list->count < list->cap;
}

int apps_menu_windows(HWND target, HWND *windows, int cap)
{
    AppMenuWindows list = {0};
    if (!windows || cap < 1 || !IsWindow(target)) return 0;
    GetWindowThreadProcessId(target, &list.pid);
    if (!list.pid) return 0;
    list.target = target;
    list.windows = windows;
    list.cap = cap;
    list.windows[list.count++] = target;
    if (list.count < list.cap) {
        list.manager = workspace_get();
        EnumWindows(app_menu_window, (LPARAM)&list);
        if (list.manager) IVirtualDesktopManager_Release(list.manager);
    }
    return list.count;
}

static void window_identity(HWND h, DWORD pid, bool own, WindowIdentity *out)
{
    const ProcInfo *pi = own ? NULL : proc_info(pid);
    out->exe = pi ? pi->exe : L"";
    out->pkg = pi ? pi->aumid : L"";
    if (own) out->aumid[0] = 0;
    else window_aumid(h, out->aumid, ARRAYSIZE(out->aumid));

    if (text_ends_with(out->exe, L"\\applicationframehost.exe")) {
        HWND core = FindWindowExW(h, NULL, L"Windows.UI.Core.CoreWindow", NULL);
        DWORD cpid = 0;
        if (core) GetWindowThreadProcessId(core, &cpid);
        const ProcInfo *ci = cpid ? proc_info(cpid) : NULL;
        if (ci && ci->exe[0]) {
            out->exe = ci->exe;
            out->pkg = ci->aumid;
        } else {
            out->exe = L"";
            out->pkg = out->aumid;
        }
    }
    if (!out->pkg[0] && !out->exe[0] && wcschr(out->aumid, L'!')) out->pkg = out->aumid;
}

typedef struct SwitchScan {
    SwitchWindow *out;
    int      count, cap;
    HMONITOR only;
    HWND     settings;
} SwitchScan;

static HMONITOR window_monitor(HWND h)
{
    WINDOWPLACEMENT placement = { .length = sizeof placement };
    if (IsIconic(h) && GetWindowPlacement(h, &placement))
        return MonitorFromRect(&placement.rcNormalPosition, MONITOR_DEFAULTTONEAREST);
    return MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST);
}

static BOOL CALLBACK switch_window(HWND h, LPARAM data)
{
    SwitchScan *scan = (SwitchScan *)data;
    bool own_settings = h == scan->settings;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if ((pid == GetCurrentProcessId() && !own_settings) || !is_app_window(h)) return TRUE;
    if (scan->only && window_monitor(h) != scan->only) return TRUE;

    WindowIdentity identity;
    window_identity(h, pid, own_settings, &identity);
    SwitchWindow *entry = &scan->out[scan->count++];
    memset(entry, 0, sizeof *entry);
    entry->hwnd = h;
    GetWindowTextW(h, entry->title, ARRAYSIZE(entry->title));
    wcsncpy(entry->exe, identity.exe, ARRAYSIZE(entry->exe) - 1);
    wcsncpy(entry->aumid, identity.pkg, ARRAYSIZE(entry->aumid) - 1);
    return scan->count < scan->cap;
}

int apps_switch_windows(SwitchWindow *out, int cap, HMONITOR only, HWND settings)
{
    if (!out || cap <= 0) return 0;
    g_procs.count = 0;
    SwitchScan scan = { out, 0, cap, only, settings };
    EnumWindows(switch_window, (LPARAM)&scan);
    return scan.count;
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

    WindowIdentity identity;
    window_identity(h, pid, own_settings, &identity);
    const wchar_t *exe = identity.exe, *pkg = identity.pkg, *waumid = identity.aumid;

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

static bool lists_window(HWND const *windows, int count, HWND window)
{
    for (int i = 0; i < count; i++)
        if (windows[i] == window) return true;
    return false;
}

static void keep_window_order(Item *it)
{
    int n = 0;
    for (int i = 0; i < ITEM_MAX_WINDOWS && it->order[i]; i++)
        if (lists_window(it->wins, it->nwin, it->order[i])) it->order[n++] = it->order[i];
    for (int i = 0; i < it->nwin; i++)
        if (!lists_window(it->order, n, it->wins[i])) it->order[n++] = it->wins[i];
    memset(it->order + n, 0, (size_t)(ITEM_MAX_WINDOWS - n) * sizeof it->order[0]);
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
    g_procs.count = 0;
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
        keep_window_order(it);
        bool now_running = it->nwin > 0;
        if (i < n0 && i < 256 && now_running != before[i]) res.changed = true;
        int minimized = 0;
        for (int k = 0; k < it->nwin; k++) minimized += IsIconic(it->wins[k]) != 0;
        if (it->minimized != minimized) {
            it->minimized = minimized;
            res.changed = true;
        }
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
    if (IsIconic(h) && !IsHungAppWindow(h)) ShowWindow(h, SW_RESTORE);
    if (IsIconic(h)) {
        SwitchToThisWindow(h, TRUE);
        return;
    }
    if (SetForegroundWindow(h)) return;
    INPUT unused = {0};
    unused.type = INPUT_KEYBOARD;
    unused.ki.wVk = 0xE8;
    unused.ki.dwFlags = KEYEVENTF_KEYUP;
    send_shortcut_input(&unused, 1);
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

void apps_minimize(HWND h)
{
    if (!ShowWindowAsync(h, SW_MINIMIZE)) PostMessageW(h, WM_SYSCOMMAND, SC_MINIMIZE, 0);
}

RECT apps_visible_bounds(HWND h)
{
    RECT bounds = {0};
    if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &bounds, sizeof bounds)))
        GetWindowRect(h, &bounds);
    return bounds;
}

bool apps_place(HWND h, RECT visible)
{
    if (!IsWindow(h) || IsHungAppWindow(h)) return false;
    if (IsIconic(h) || IsZoomed(h)) ShowWindow(h, SW_RESTORE);
    bool placed = false;
    for (int pass = 0; pass < 2; pass++) {
        RECT outer, shown = apps_visible_bounds(h);
        if (!GetWindowRect(h, &outer)) return false;
        RECT target = { visible.left + outer.left - shown.left, visible.top + outer.top - shown.top,
                        visible.right + outer.right - shown.right, visible.bottom + outer.bottom - shown.bottom };
        LONG w = target.right - target.left, height = target.bottom - target.top;
        if (!(GetWindowLongW(h, GWL_STYLE) & WS_THICKFRAME)) {
            LONG own_w = outer.right - outer.left, own_h = outer.bottom - outer.top;
            target.left += (w - own_w) / 2;
            target.top += (height - own_h) / 2;
            w = own_w;
            height = own_h;
        }
        placed = SetWindowPos(h, NULL, target.left, target.top, w, height,
                              SWP_NOZORDER | SWP_NOACTIVATE) != 0;
    }
    return placed;
}

void apps_click(Item *it)
{
    if (it->nwin <= 0) return;
    HWND fg = GetForegroundWindow();
    if (apps_owns_window(it, fg) && !IsIconic(fg)) {
        if (it->nwin > 1)
            apps_activate(it->wins[it->nwin - 1]);
        else
            apps_minimize(it->wins[0]);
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

static IContextMenu *app_shell_menu(const Item *it, HWND owner)
{
    wchar_t target[PATH_CAP];
    const wchar_t *path = it->path;
    if (it->match_aumid[0]) {
        int n = swprintf(target, ARRAYSIZE(target), L"shell:AppsFolder\\%ls", it->match_aumid);
        if (n < 0 || (size_t)n >= ARRAYSIZE(target)) return NULL;
        path = target;
    }
    PIDLIST_ABSOLUTE pidl = NULL;
    if (FAILED(SHParseDisplayName(path, NULL, &pidl, 0, NULL)) || !pidl) return NULL;
    IShellFolder *folder = NULL;
    PCUITEMID_CHILD child = NULL;
    IContextMenu *verbs = NULL;
    if (SUCCEEDED(SHBindToParent(pidl, &IID_IShellFolder, (void **)&folder, &child)) && folder && child)
        IShellFolder_GetUIObjectOf(folder, owner, 1, &child, &IID_IContextMenu, NULL, (void **)&verbs);
    if (folder) IShellFolder_Release(folder);
    CoTaskMemFree(pidl);
    return verbs;
}

static HRESULT invoke_shell_verb(IContextMenu *verbs, UINT offset, HWND owner, const wchar_t *args)
{
    CMINVOKECOMMANDINFOEX command = {0};
    command.cbSize = sizeof command;
    command.fMask = CMIC_MASK_UNICODE;
    command.hwnd = owner;
    command.lpVerb = MAKEINTRESOURCEA(offset);
    command.lpVerbW = MAKEINTRESOURCEW(offset);
    command.lpParametersW = args && *args ? args : NULL;
    command.nShow = SW_SHOWNORMAL;
    return IContextMenu_InvokeCommand(verbs, (LPCMINVOKECOMMANDINFO)&command);
}

static bool packaged_runas(const Item *it, HWND owner, bool launch)
{
    IContextMenu *verbs = app_shell_menu(it, owner);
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
                if (launch) supported = SUCCEEDED(invoke_shell_verb(verbs, i, owner, it->args));
                break;
            }
        }
        DestroyMenu(menu);
    }
    if (verbs) IContextMenu_Release(verbs);
    return supported;
}

typedef struct ShellMenuMessages {
    IContextMenu2 *base;
    IContextMenu3 *extended;
} ShellMenuMessages;

static LRESULT CALLBACK shell_menu_messages(HWND w, UINT msg, WPARAM wp, LPARAM lp,
                                            UINT_PTR id, DWORD_PTR data)
{
    (void)id;
    ShellMenuMessages *handler = (ShellMenuMessages *)data;
    if (msg == WM_INITMENUPOPUP || msg == WM_DRAWITEM || msg == WM_MEASUREITEM || msg == WM_MENUCHAR) {
        LRESULT result = 0;
        if (handler->extended &&
            IContextMenu3_HandleMenuMsg2(handler->extended, msg, wp, lp, &result) == S_OK) return result;
        if (handler->base && msg != WM_MENUCHAR &&
            IContextMenu2_HandleMenuMsg(handler->base, msg, wp, lp) == S_OK) return 0;
    }
    return DefSubclassProc(w, msg, wp, lp);
}

bool apps_windows_menu(const Item *it, HWND owner, POINT pt)
{
    if (!it || !owner || !it->path[0]) return false;
    IContextMenu *verbs = app_shell_menu(it, owner);
    if (!verbs) return false;
    HMENU menu = CreatePopupMenu();
    HRESULT queried = menu ? IContextMenu_QueryContextMenu(verbs, menu, 0, 1, 0x7fff, CMF_NORMAL) : E_FAIL;
    bool any = SUCCEEDED(queried) && GetMenuItemCount(menu) > 0;
    if (any) {
        ShellMenuMessages handler = {0};
        IContextMenu_QueryInterface(verbs, &IID_IContextMenu3, (void **)&handler.extended);
        if (!handler.extended) IContextMenu_QueryInterface(verbs, &IID_IContextMenu2, (void **)&handler.base);
        bool subclassed = (handler.extended || handler.base) &&
                          SetWindowSubclass(owner, shell_menu_messages, 1, (DWORD_PTR)&handler);
        SetForegroundWindow(owner);
        trace("shell: native Windows options available (%d items)", GetMenuItemCount(menu));
        UINT cmd = (UINT)TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, owner, NULL);
        if (subclassed) RemoveWindowSubclass(owner, shell_menu_messages, 1);
        if (cmd > 0 && cmd <= (UINT)HRESULT_CODE(queried)) invoke_shell_verb(verbs, cmd - 1, owner, NULL);
        if (handler.extended) IContextMenu3_Release(handler.extended);
        if (handler.base) IContextMenu2_Release(handler.base);
    }
    if (menu) DestroyMenu(menu);
    IContextMenu_Release(verbs);
    return any;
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
