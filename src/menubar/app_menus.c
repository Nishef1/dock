#define COBJMACROS
#include "app_menus.h"
#include "core/platform.h"
#include "system/uia.h"
#include <string.h>
#include <wchar.h>

enum { MENU_CACHE = 16, WALK_LIMIT = 160, WALK_MS = 1200, CALL_TIMEOUT_MS = 400, EMPTY_MS = 30000, SETTLE_MS = 1200 };

typedef struct CachedMenus {
    HWND      window;
    DWORD     pid;
    ULONGLONG read_at;
    AppMenus  menus;
} CachedMenus;

typedef struct MenuWalk {
    IUIAutomation             *automation;
    IUIAutomationCondition    *all;
    IUIAutomationCacheRequest *cache;
} MenuWalk;

static struct {
    SRWLOCK     lock;
    CachedMenus cached[MENU_CACHE];
    int         next;
    HWND        wanted, expand, notify;
    UINT        message;
    int         expand_index;
    HANDLE      wake;
    bool        running;
} A;

static DWORD window_pid(HWND window)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    return pid;
}

static CachedMenus *find_cached(HWND window)
{
    DWORD pid = window_pid(window);
    for (int i = 0; i < MENU_CACHE; i++)
        if (window && A.cached[i].window == window && A.cached[i].pid == pid) return &A.cached[i];
    return NULL;
}

static bool switches_on_web_accessibility(HWND window)
{
    wchar_t name[64] = L"";
    GetClassNameW(window, name, ARRAYSIZE(name));
    return !wcsncmp(name, L"Chrome_WidgetWin", 16) || !wcscmp(name, L"MozillaWindowClass");
}

static bool may_hold_menu_bar(CONTROLTYPEID type)
{
    return type == UIA_WindowControlTypeId || type == UIA_PaneControlTypeId || type == UIA_GroupControlTypeId ||
           type == UIA_CustomControlTypeId || type == UIA_ToolBarControlTypeId;
}

static IUIAutomationElementArray *children_of(MenuWalk *walk, IUIAutomationElement *parent)
{
    IUIAutomationElementArray *children = NULL;
    if (FAILED(IUIAutomationElement_FindAllBuildCache(parent, TreeScope_Children, walk->all, walk->cache, &children)))
        return NULL;
    return children;
}

static int read_items(MenuWalk *walk, IUIAutomationElement *bar, AppMenus *menus, int index, IUIAutomationElement **picked)
{
    IUIAutomationElementArray *items = children_of(walk, bar);
    int total = 0;
    menus->count = 0;
    if (items) IUIAutomationElementArray_get_Length(items, &total);
    for (int i = 0; i < total && menus->count < APP_MENU_MAX; i++) {
        IUIAutomationElement *item = NULL;
        CONTROLTYPEID type = 0;
        BSTR name = NULL;
        if (FAILED(IUIAutomationElementArray_GetElement(items, i, &item)) || !item) continue;
        IUIAutomationElement_get_CachedControlType(item, &type);
        IUIAutomationElement_get_CachedName(item, &name);
        if (type == UIA_MenuItemControlTypeId && name && name[0]) {
            if (menus->count == index && picked) {
                *picked = item;
                IUIAutomationElement_AddRef(item);
            }
            wcsncpy(menus->title[menus->count], name, APP_MENU_TITLE - 1);
            menus->title[menus->count++][APP_MENU_TITLE - 1] = 0;
        }
        SysFreeString(name);
        IUIAutomationElement_Release(item);
    }
    if (items) IUIAutomationElementArray_Release(items);
    return menus->count;
}

static bool walk_window(MenuWalk *walk, HWND window, AppMenus *menus, int index, IUIAutomationElement **picked)
{
    IUIAutomationElement *queue[WALK_LIMIT] = {0};
    int head = 0, tail = 0;
    bool found = false;
    ULONGLONG deadline = GetTickCount64() + WALK_MS;
    menus->count = 0;
    if (!IsWindow(window) || IsHungAppWindow(window) ||
        FAILED(IUIAutomation_ElementFromHandle(walk->automation, window, &queue[0])) || !queue[0]) return false;
    tail = 1;
    while (head < tail && !found && GetTickCount64() < deadline) {
        IUIAutomationElementArray *children = children_of(walk, queue[head++]);
        int total = 0;
        if (!children) continue;
        IUIAutomationElementArray_get_Length(children, &total);
        for (int i = 0; i < total && !found; i++) {
            IUIAutomationElement *child = NULL;
            CONTROLTYPEID type = 0;
            if (FAILED(IUIAutomationElementArray_GetElement(children, i, &child)) || !child) continue;
            IUIAutomationElement_get_CachedControlType(child, &type);
            if (type == UIA_MenuBarControlTypeId) found = read_items(walk, child, menus, index, picked) > 0;
            else if (may_hold_menu_bar(type) && tail < WALK_LIMIT) {
                queue[tail++] = child;
                continue;
            }
            IUIAutomationElement_Release(child);
        }
        IUIAutomationElementArray_Release(children);
    }
    for (int i = 0; i < tail; i++) IUIAutomationElement_Release(queue[i]);
    return found;
}

static bool walk_open(MenuWalk *walk)
{
    IUIAutomation2 *timed = NULL;
    if (FAILED(CoCreateInstance(&CLSID_CUIAutomation8, NULL, CLSCTX_INPROC_SERVER, &IID_IUIAutomation2, (void **)&timed)))
        return false;
    IUIAutomation2_put_ConnectionTimeout(timed, CALL_TIMEOUT_MS);
    IUIAutomation2_put_TransactionTimeout(timed, CALL_TIMEOUT_MS);
    walk->automation = (IUIAutomation *)timed;
    return SUCCEEDED(IUIAutomation_CreateTrueCondition(walk->automation, &walk->all)) &&
           SUCCEEDED(IUIAutomation_CreateCacheRequest(walk->automation, &walk->cache)) &&
           SUCCEEDED(IUIAutomationCacheRequest_AddProperty(walk->cache, UIA_ControlTypePropertyId)) &&
           SUCCEEDED(IUIAutomationCacheRequest_AddProperty(walk->cache, UIA_NamePropertyId));
}

static void walk_close(MenuWalk *walk)
{
    if (walk->cache) IUIAutomationCacheRequest_Release(walk->cache);
    if (walk->all) IUIAutomationCondition_Release(walk->all);
    if (walk->automation) IUIAutomation_Release(walk->automation);
}

static void expand_item(IUIAutomationElement *item)
{
    IUIAutomationExpandCollapsePattern *expand = NULL;
    IUIAutomationInvokePattern *invoke = NULL;
    HRESULT shown = E_FAIL;
    IUIAutomationElement_GetCurrentPatternAs(item, UIA_ExpandCollapsePatternId,
                                             &IID_IUIAutomationExpandCollapsePattern, (void **)&expand);
    if (expand) {
        shown = IUIAutomationExpandCollapsePattern_Expand(expand);
        IUIAutomationExpandCollapsePattern_Release(expand);
    }
    if (FAILED(shown))
        IUIAutomationElement_GetCurrentPatternAs(item, UIA_InvokePatternId, &IID_IUIAutomationInvokePattern,
                                                 (void **)&invoke);
    if (invoke) {
        IUIAutomationInvokePattern_Invoke(invoke);
        IUIAutomationInvokePattern_Release(invoke);
    }
}

static bool superseded(void)
{
    AcquireSRWLockShared(&A.lock);
    bool other = A.wanted || A.expand;
    ReleaseSRWLockShared(&A.lock);
    return other;
}

static void remember(HWND window, const AppMenus *menus)
{
    AcquireSRWLockExclusive(&A.lock);
    CachedMenus *slot = find_cached(window);
    if (!slot) {
        slot = &A.cached[A.next];
        A.next = (A.next + 1) % MENU_CACHE;
    }
    *slot = (CachedMenus){ window, window_pid(window), GetTickCount64(), *menus };
    HWND notify = A.notify;
    UINT message = A.message;
    ReleaseSRWLockExclusive(&A.lock);
    if (menus->count) PostMessageW(notify, message, (WPARAM)window, 0);
}

static DWORD WINAPI menu_worker(void *arg)
{
    (void)arg;
    HRESULT com = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    MenuWalk walk = {0};
    bool ready = walk_open(&walk);
    for (;;) {
        AcquireSRWLockExclusive(&A.lock);
        HWND expand = A.expand, wanted = expand ? NULL : A.wanted;
        int index = A.expand_index;
        if (expand) A.expand = NULL;
        else A.wanted = NULL;
        if (!expand && !wanted) A.running = false;
        ReleaseSRWLockExclusive(&A.lock);
        if (!expand && !wanted) break;
        if (!ready) continue;
        AppMenus menus;
        ULONGLONG since = GetTickCount64();
        if (expand) {
            IUIAutomationElement *item = NULL;
            walk_window(&walk, expand, &menus, index, &item);
            if (item) {
                expand_item(item);
                IUIAutomationElement_Release(item);
            }
            trace("app menus: open %d found=%d", index, item != NULL);
            continue;
        }
        if (!walk_window(&walk, wanted, &menus, -1, NULL) && !superseded()) {
            if (A.wake) WaitForSingleObject(A.wake, SETTLE_MS);
            else Sleep(SETTLE_MS);
            if (!superseded()) walk_window(&walk, wanted, &menus, -1, NULL);
        }
        trace("app menus: %d titles in %llu ms", menus.count, GetTickCount64() - since);
        remember(wanted, &menus);
    }
    walk_close(&walk);
    if (SUCCEEDED(com)) CoUninitialize();
    return 0;
}

static void start_worker(void)
{
    if (!A.wake) A.wake = CreateEventW(NULL, FALSE, FALSE, NULL);
    if (A.running) {
        if (A.wake) SetEvent(A.wake);
        return;
    }
    if (A.wake) ResetEvent(A.wake);
    HANDLE thread = CreateThread(NULL, 0, menu_worker, NULL, 0, NULL);
    if (!thread) return;
    A.running = true;
    CloseHandle(thread);
}

void app_menus_request(HWND window, HWND notify, UINT message)
{
    if (switches_on_web_accessibility(window)) return;
    AcquireSRWLockExclusive(&A.lock);
    const CachedMenus *known = find_cached(window);
    if (!known || (!known->menus.count && GetTickCount64() - known->read_at >= EMPTY_MS)) {
        A.wanted = window;
        A.notify = notify;
        A.message = message;
        start_worker();
    }
    ReleaseSRWLockExclusive(&A.lock);
}

bool app_menus_read(HWND window, AppMenus *out)
{
    AcquireSRWLockShared(&A.lock);
    const CachedMenus *known = find_cached(window);
    if (known) *out = known->menus;
    ReleaseSRWLockShared(&A.lock);
    return known && out->count;
}

void app_menus_expand(HWND window, int index)
{
    AcquireSRWLockExclusive(&A.lock);
    A.expand = window;
    A.expand_index = index;
    start_worker();
    ReleaseSRWLockExclusive(&A.lock);
}
