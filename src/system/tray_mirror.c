#include "tray_mirror.h"
#include "tray_artwork.h"
#include "tray_host.h"
#include "tray_input.h"
#include "core/platform.h"
#include "dock/hide_policy.h"
#include <uiautomationclient.h>
#include <oleauto.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static const CLSID kAutomation = {0xff48dba4,0x60ef,0x4201,{0xaa,0x87,0x54,0x10,0x3e,0xef,0x59,0x4e}};
static const IID kAutomationIID = {0x30cbe57d,0xd9d0,0x452a,{0xab,0x13,0x7a,0xc5,0xac,0x48,0x25,0xee}};
static const IID kAutomation2IID = {0x34723aff,0x0c9d,0x49d0,{0x98,0x96,0x7a,0xb5,0x2d,0xf8,0xcd,0x8a}};
static const IID kElement3IID = {0x8471df34,0xaee0,0x4a01,{0xa7,0xde,0x7d,0xb9,0xaf,0x12,0xc2,0x96}};
static const IID kInvokeIID = {0xfb377fbe,0x8ea6,0x46d5,{0x9c,0x73,0x64,0x99,0x64,0x2d,0x30,0x59}};
static const IID kLegacyIID = {0x828055ad,0x355b,0x4435,{0x86,0xd5,0x3b,0x51,0xc1,0x4a,0x9b,0x1b}};

typedef enum ContextResult {
    CONTEXT_NONE, CONTEXT_NO_ITEM, CONTEXT_POINTER, CONTEXT_OWNER,
    CONTEXT_SCREEN, CONTEXT_INPUT, CONTEXT_SENT, CONTEXT_UIA, CONTEXT_NATIVE_HIDDEN
} ContextResult;

typedef struct TrayDiagnostics {
    unsigned scans, dpi;
    int listed, visible, attempted, live, cached;
    const wchar_t *source;
    int hidden;
    ContextResult context;
    bool authoritative;
} TrayDiagnostics;

static SRWLOCK lock = SRWLOCK_INIT;
static struct {
    HWND notify, snapshot_shell;
    DWORD snapshot_pid;
    int count;
    unsigned epoch;
    bool busy, refresh;
    uint64_t request_id;
    bool right_click;
    POINT click_from;
    ULONGLONG click_at;
    wchar_t request_name[96];
    TrayMirrorEntry snapshot[TRAY_MIRROR_MAX];
    TrayDiagnostics report;
    TrayShrink shrink;
} T;

static TrayArtworkKey artwork_key(const TrayMirrorEntry *entry)
{
    RECT b = entry->bounds;
    return (TrayArtworkKey){entry->id, entry->name, {b.left, b.top, b.right, b.bottom}};
}

static void restore_artwork(TrayMirrorEntry *view, int count, const TrayMirrorEntry *previous, int previous_count)
{
    TrayArtworkKey keys[TRAY_MIRROR_MAX], old[TRAY_MIRROR_MAX];
    for (int i = 0; i < count; i++) keys[i] = artwork_key(&view[i]);
    for (int j = 0; j < previous_count; j++) old[j] = artwork_key(&previous[j]);
    for (int i = 0; i < count; i++) {
        if (view[i].has_pixels && view[i].key[0]) continue;
        int j = tray_artwork_previous(keys, count, i, old, previous_count);
        if (j < 0) continue;
        if (!view[i].key[0] && view[i].id == previous[j].id) wcscpy(view[i].key, previous[j].key);
        if (view[i].has_pixels) continue;
        if (!previous[j].has_pixels || previous[j].size < 2) continue;
        const TrayMirrorEntry *entry = &previous[j];
        view[i].has_pixels = true;
        view[i].cached = entry->cached;
        view[i].size = entry->size;
        view[i].lightness = entry->lightness;
        memcpy(view[i].px, entry->px, sizeof view[i].px);
    }
}

static bool owner_at(HWND tray, LONG x, LONG y)
{
    POINT p = {x, y};
    HWND hit = WindowFromPoint(p);
    if (!hit) return false;
    if (GetAncestor(hit, GA_ROOT) == tray) return true;
    if (GetAncestor(hit, GA_ROOTOWNER) != tray) return false;
    DWORD a = 0, b = 0;
    GetWindowThreadProcessId(tray, &a);
    GetWindowThreadProcessId(hit, &b);
    return a && a == b;
}

static uint64_t runtime_id(IUIAutomationElement *e)
{
    SAFEARRAY *a = NULL;
    if (FAILED(IUIAutomationElement_GetRuntimeId(e, &a)) || !a) return 0;
    LONG lo, hi, *v = NULL;
    uint64_t result = 0;
    if (SafeArrayGetDim(a) == 1 && SUCCEEDED(SafeArrayGetLBound(a, 1, &lo)) &&
        SUCCEEDED(SafeArrayGetUBound(a, 1, &hi)) && hi >= lo && hi - lo < 64 &&
        SUCCEEDED(SafeArrayAccessData(a, (void **)&v))) {
        result = UINT64_C(14695981039346656037);
        for (int i = 0; i <= hi - lo; i++) result = (result ^ (uint32_t)v[i]) * UINT64_C(1099511628211);
        SafeArrayUnaccessData(a);
    }
    SafeArrayDestroy(a);
    return result;
}

typedef struct Candidate {
    RECT rect;
    IUIAutomationElement *element;
    uint64_t id;
    wchar_t name[96];
} Candidate;

static int by_position(const void *left, const void *right)
{
    const Candidate *a = left, *b = right;
    if (a->rect.left != b->rect.left) return a->rect.left < b->rect.left ? -1 : 1;
    return a->rect.top < b->rect.top ? -1 : a->rect.top > b->rect.top;
}

static IUIAutomationElementArray *items(IUIAutomation *u, HWND root, PROPERTYID key, const wchar_t *text, int *count)
{
    *count = 0;
    IUIAutomationElement *e = NULL;
    if (FAILED(IUIAutomation_ElementFromHandle(u, root, &e)) || !e) return NULL;
    VARIANT value;
    VariantInit(&value);
    if (text) {
        V_VT(&value) = VT_BSTR;
        V_BSTR(&value) = SysAllocString(text);
    } else {
        V_VT(&value) = VT_I4;
        V_I4(&value) = UIA_ButtonControlTypeId;
    }
    IUIAutomationCondition *condition = NULL;
    IUIAutomationElementArray *array = NULL;
    if (SUCCEEDED(IUIAutomation_CreatePropertyCondition(u, key, value, &condition)) && condition) {
        if (FAILED(IUIAutomationElement_FindAll(e, TreeScope_Descendants, condition, &array)) ||
            (array && FAILED(IUIAutomationElementArray_get_Length(array, count)))) {
            if (array) IUIAutomationElementArray_Release(array);
            array = NULL;
            *count = 0;
        }
        IUIAutomationCondition_Release(condition);
    }
    VariantClear(&value);
    IUIAutomationElement_Release(e);
    return array;
}

static IUIAutomationElementArray *notify_items(IUIAutomation *u, HWND root, int *count)
{
    IUIAutomationElementArray *by_id = items(u, root, UIA_AutomationIdPropertyId, L"NotifyItemIcon", count);
    if (*count > 0) return by_id;
    IUIAutomationElementArray *by_class = items(u, root, UIA_ClassNamePropertyId, L"SystemTray.NotifyIconView", count);
    bool complete = by_id && by_class;
    if (by_id) IUIAutomationElementArray_Release(by_id);
    if (complete || *count > 0) return by_class;
    if (by_class) IUIAutomationElementArray_Release(by_class);
    return NULL;
}

static const wchar_t bridge_class[] = L"Windows.UI.Composition.DesktopWindowContentBridge";

typedef struct TrayTree {
    IUIAutomation *automation;
    IUIAutomationElementArray *list;
    int count;
} TrayTree;

static BOOL CALLBACK tray_bridge(HWND window, LPARAM context)
{
    TrayTree *tree = (TrayTree *)context;
    wchar_t class_name[64];
    if (!GetClassNameW(window, class_name, ARRAYSIZE(class_name)) ||
        wcscmp(class_name, bridge_class)) return TRUE;
    int count;
    IUIAutomationElementArray *list = notify_items(tree->automation, window, &count);
    if (list && !count) {
        int controls;
        IUIAutomationElementArray *markers = items(tree->automation, window, UIA_AutomationIdPropertyId,
                                                  L"SystemTrayIcon", &controls);
        if (markers) IUIAutomationElementArray_Release(markers);
        if (!controls) {
            IUIAutomationElementArray_Release(list);
            list = NULL;
        }
    }
    if (!list) return TRUE;
    tree->list = list;
    tree->count = count;
    return FALSE;
}

static IUIAutomationElementArray *taskbar_items(IUIAutomation *u, HWND shell, bool shown, int *count)
{
    IUIAutomationElementArray *list = NULL;
    *count = 0;
    if (shown) {
        list = notify_items(u, shell, count);
        if (*count) return list;
    }
    TrayTree tree = {.automation = u};
    EnumChildWindows(shell, tray_bridge, (LPARAM)&tree);
    if (tree.list) {
        if (list) IUIAutomationElementArray_Release(list);
        *count = tree.count;
        return tree.list;
    }
    if (!shown) return NULL;
    if (!*count) {
        HWND zone = FindWindowExW(shell, NULL, L"TrayNotifyWnd", NULL);
        HWND pager = zone ? FindWindowExW(zone, NULL, L"SysPager", NULL) : NULL;
        HWND toolbar = pager ? FindWindowExW(pager, NULL, L"ToolbarWindow32", NULL) : NULL;
        if (toolbar) {
            if (list) IUIAutomationElementArray_Release(list);
            list = items(u, toolbar, UIA_ControlTypePropertyId, NULL, count);
        }
    }
    return list;
}

static bool invoke(IUIAutomationElement *e)
{
    IUIAutomationInvokePattern *p = NULL;
    if (SUCCEEDED(IUIAutomationElement_GetCurrentPatternAs(e, UIA_InvokePatternId, &kInvokeIID, (void **)&p)) && p) {
        HRESULT hr = IUIAutomationInvokePattern_Invoke(p);
        IUIAutomationInvokePattern_Release(p);
        return SUCCEEDED(hr);
    }
    IUIAutomationLegacyIAccessiblePattern *legacy = NULL;
    if (SUCCEEDED(IUIAutomationElement_GetCurrentPatternAs(e, UIA_LegacyIAccessiblePatternId, &kLegacyIID, (void **)&legacy)) && legacy) {
        HRESULT hr = IUIAutomationLegacyIAccessiblePattern_DoDefaultAction(legacy);
        IUIAutomationLegacyIAccessiblePattern_Release(legacy);
        return SUCCEEDED(hr);
    }
    return false;
}

static bool context_input_current(POINT from, ULONGLONG at)
{
    POINT now;
    return GetCursorPos(&now) && tray_pointer_stayed(now.x, now.y, from.x, from.y, GetTickCount64()-at) &&
           !(GetAsyncKeyState(VK_LBUTTON) & 0x8000) && !(GetAsyncKeyState(VK_RBUTTON) & 0x8000);
}

static bool element_context(IUIAutomationElement *e)
{
    BOOL enabled = FALSE;
    IUIAutomationElement3 *element = NULL;
    if (FAILED(IUIAutomationElement_get_CurrentIsEnabled(e, &enabled)) || !enabled ||
        FAILED(IUIAutomationElement_QueryInterface(e, &kElement3IID, (void **)&element)) || !element) return false;
    HRESULT hr = IUIAutomationElement3_ShowContextMenu(element);
    IUIAutomationElement3_Release(element);
    trace("tray mirror: native context UIA result 0x%08lx", (unsigned long)hr);
    return hr == S_OK;
}

static bool point_has_item(IUIAutomation *u, POINT point, uint64_t id)
{
    IUIAutomationElement *e = NULL;
    if (FAILED(IUIAutomation_ElementFromPoint(u, point, &e)) || !e) return false;
    IUIAutomationTreeWalker *walker = NULL;
    IUIAutomation_get_ControlViewWalker(u, &walker);
    bool match = false;
    for (int i = 0; e && i < 6; i++) {
        if (runtime_id(e) == id) { match = true; break; }
        IUIAutomationElement *parent = NULL;
        if (walker) IUIAutomationTreeWalker_GetParentElement(walker, e, &parent);
        IUIAutomationElement_Release(e);
        e = parent;
    }
    if (e) IUIAutomationElement_Release(e);
    if (walker) IUIAutomationTreeWalker_Release(walker);
    return match;
}

static bool exact_context_point(IUIAutomation *u, HWND tray, const Candidate *a, POINT p)
{
    return PtInRect(&a->rect, p) && owner_at(tray, p.x, p.y) && point_has_item(u, p, a->id);
}

static ContextResult native_context(IUIAutomation *u, HWND tray, const Candidate *a, POINT from, ULONGLONG at, bool onscreen)
{
    if (!context_input_current(from, at)) return CONTEXT_POINTER;
    if (!onscreen || !IsWindowVisible(tray))
        return element_context(a->element) ? CONTEXT_UIA : CONTEXT_NATIVE_HIDDEN;
    POINT p = {a->rect.left + (a->rect.right-a->rect.left)/2, a->rect.top + (a->rect.bottom-a->rect.top)/2};
    if (!exact_context_point(u, tray, a, p)) {
        BOOL available = FALSE;
        if (FAILED(IUIAutomationElement_GetClickablePoint(a->element, &p, &available)) || !available ||
            !exact_context_point(u, tray, a, p)) {
            trace("tray mirror: native context point did not identify the original tray item");
            if (!context_input_current(from, at)) return CONTEXT_POINTER;
            return element_context(a->element) ? CONTEXT_UIA : CONTEXT_OWNER;
        }
    }
    int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int w = GetSystemMetrics(SM_CXVIRTUALSCREEN), h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (w <= 0 || h <= 0 || p.x < x || p.y < y || p.x >= x+w || p.y >= y+h) return CONTEXT_SCREEN;
    if (!context_input_current(from, at) || !owner_at(tray, p.x, p.y)) return CONTEXT_POINTER;
    INPUT in[3] = {0};
    for (int i = 0; i < 3; i++) in[i].type = INPUT_MOUSE;
    in[0].mi.dx = tray_absolute_axis(p.x, x, w);
    in[0].mi.dy = tray_absolute_axis(p.y, y, h);
    in[0].mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    in[1].mi.dwFlags = MOUSEEVENTF_RIGHTDOWN;
    in[2].mi.dwFlags = MOUSEEVENTF_RIGHTUP;
    UINT sent = SendInput(ARRAYSIZE(in), in, sizeof in[0]);
    trace("tray mirror: exact native context input %u/%u", sent, (unsigned)ARRAYSIZE(in));
    return sent == ARRAYSIZE(in) ? CONTEXT_SENT : CONTEXT_INPUT;
}

static bool shell_on_screen(HWND shell, RECT *area)
{
    MONITORINFO monitor = {.cbSize = sizeof monitor};
    HMONITOR output = MonitorFromWindow(shell, MONITOR_DEFAULTTONEAREST);
    if (!IsWindowVisible(shell) || !GetWindowRect(shell, area)) return false;
    POINT center = {area->left + (area->right - area->left) / 2, area->top + (area->bottom - area->top) / 2};
    return output && GetMonitorInfoW(output, &monitor) && PtInRect(&monitor.rcMonitor, center);
}

static bool shell_revealed(HWND shell)
{
    RECT area;
    MONITORINFO monitor = {.cbSize = sizeof monitor};
    HMONITOR output = MonitorFromWindow(shell, MONITOR_DEFAULTTONEAREST);
    return shell_on_screen(shell, &area) && output && GetMonitorInfoW(output, &monitor) &&
           area.bottom <= monitor.rcMonitor.bottom && area.top >= monitor.rcMonitor.top;
}

typedef struct TaskbarLease {
    HWND shell;
    HANDLE event;
    LONG_PTR style;
    COLORREF key;
    BYTE alpha;
    DWORD flags;
    bool active, was_visible;
} TaskbarLease;

static void reveal_tray_focus(void)
{
    send_chord(VK_LWIN, 0, 'B');
}

static void lease_begin(TaskbarLease *lease, HWND shell, bool right_click, POINT from, ULONGLONG at)
{
    memset(lease, 0, sizeof *lease);
    lease->shell = shell;
    lease->style = GetWindowLongPtrW(shell, GWL_EXSTYLE);
    lease->was_visible = IsWindowVisible(shell) != 0;
    lease->active = GetLayeredWindowAttributes(shell, &lease->key, &lease->alpha, &lease->flags) != 0;
    if (!lease->active) return;
    lease->event = OpenEventW(EVENT_MODIFY_STATE, FALSE, TASKBAR_LEASE_EVENT);
    if (lease->event) SetEvent(lease->event);
    SetWindowLongPtrW(shell, GWL_EXSTYLE, lease->style | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
    SetLayeredWindowAttributes(shell, 0, 0, LWA_ALPHA);
    ShowWindow(shell, SW_SHOWNOACTIVATE);
    if (shell_revealed(shell)) return;
    AcquireSRWLockShared(&lock);
    HWND own = T.notify;
    ReleaseSRWLockShared(&lock);
    bool focused = own && SetForegroundWindow(own);
    trace("tray mirror: taskbar lease own focus=%d", (int)focused);
    reveal_tray_focus();
    int waited = 0;
    for (; waited < 60 && !shell_revealed(shell) &&
           (!right_click || context_input_current(from, at)); waited++) {
        Sleep(20);
        ShowWindow(shell, SW_SHOWNOACTIVATE);
        if (waited == 25) reveal_tray_focus();
    }
    Sleep(60);
    trace("tray mirror: taskbar lease waited %d ms revealed=%d", waited * 20, (int)shell_revealed(shell));
}

static void lease_end(TaskbarLease *lease)
{
    if (!lease->active) return;
    RECT area;
    if (!lease->was_visible) ShowWindow(lease->shell, SW_HIDE);
    for (int i = 0; i < 40 && lease->was_visible && shell_on_screen(lease->shell, &area); i++) Sleep(20);
    SetLayeredWindowAttributes(lease->shell, lease->key, lease->alpha, lease->flags);
    SetWindowLongPtrW(lease->shell, GWL_EXSTYLE, lease->style);
    if (lease->event) {
        ResetEvent(lease->event);
        CloseHandle(lease->event);
    }
    lease->active = false;
}

static int scan_items(IUIAutomation *u, HWND shell, TrayMirrorEntry *out, bool refresh, uint64_t click, const wchar_t *name, bool right_click, POINT from, ULONGLONG at, bool *clicked, TrayDiagnostics *report)
{
    RECT area = {0};
    if (!shell) {
        report->source = L"Windows taskbar not found";
        return 0;
    }
    if (!GetWindowRect(shell, &area)) return 0;
    bool shown = IsWindowVisible(shell) != 0;
    RECT screen_area;
    bool on_display = shell_on_screen(shell, &screen_area);
    report->source = u ? L"Incomplete Windows tray scan" : L"UI Automation unavailable";
    if (!u) return 0;
    report->dpi = win_dpi(shell);
    int total;
    IUIAutomationElementArray *list = taskbar_items(u, shell, on_display, &total);
    if (!list) {
        if (!shown) report->source = L"Hidden taskbar does not expose live tray buttons";
        return 0;
    }
    report->listed = total;
    bool complete = true;
    Candidate found[TRAY_MIRROR_MAX] = {0}, context_target = {0};
    bool context_onscreen = false;
    int n = 0;
    for (int i = 0; i < total && (n < (int)ARRAYSIZE(found) || (right_click && !context_target.element)); i++) {
        IUIAutomationElement *e = NULL;
        if (FAILED(IUIAutomationElementArray_GetElement(list, i, &e)) || !e) {
            complete = false;
            continue;
        }
        BOOL off = TRUE;
        RECT b = {0}, clip;
        bool readable = SUCCEEDED(IUIAutomationElement_get_CurrentIsOffscreen(e, &off)) &&
                        (off || SUCCEEDED(IUIAutomationElement_get_CurrentBoundingRectangle(e, &b)));
        bool in_tray = readable && !off && IntersectRect(&clip, &area, &b) && EqualRect(&clip, &b);
        uint64_t id = (in_tray || (right_click && click)) ? runtime_id(e) : 0;
        if (!readable || (in_tray && !id)) complete = false;
        bool possible_context = right_click && click && click == id && !context_target.element;
        if (!id || ((!in_tray || n == (int)ARRAYSIZE(found)) && !possible_context)) {
            IUIAutomationElement_Release(e);
            continue;
        }
        BSTR caption = NULL;
        IUIAutomationElement_get_CurrentName(e, &caption);
        Candidate c = {0};
        c.element = e;
        c.id = id;
        c.rect = b;
        wcsncpy(c.name, caption && *caption ? caption : L"Windows tray app", ARRAYSIZE(c.name) - 1);
        SysFreeString(caption);
        if (possible_context && tray_context_matches(click, id,
            CompareStringOrdinal(name, -1, c.name, -1, TRUE) == CSTR_EQUAL)) {
            IUIAutomationElement_AddRef(e);
            context_target = c;
            context_onscreen = on_display && in_tray;
        }
        if (in_tray && n < (int)ARRAYSIZE(found)) found[n++] = c;
        else IUIAutomationElement_Release(e);
    }
    IUIAutomationElementArray_Release(list);
    RECT current;
    report->authoritative = complete && shown == (IsWindowVisible(shell) != 0) &&
                            GetWindowRect(shell, &current) && EqualRect(&area, &current);
    if (report->authoritative)
        report->source = on_display ? L"Scanned Windows tray" : L"Scanned Windows tray through its XAML bridge";
    qsort(found, (size_t)n, sizeof found[0], by_position);
    int result = refresh ? n : 0;
    report->visible = result;
    for (int i = 0; i < n; i++) {
        Candidate *a = &found[i];
        if (i < result) {
            TrayMirrorEntry *x = &out[i];
            x->hidden = false;
            x->id = a->id;
            x->bounds = a->rect;
            wcscpy(x->name, a->name);
        }
        if (!right_click && !*clicked && tray_context_matches(click, a->id,
            CompareStringOrdinal(name, -1, a->name, -1, TRUE) == CSTR_EQUAL))
            *clicked = invoke(a->element);
        IUIAutomationElement_Release(a->element);
    }
    if (refresh) {
        int explorer = result;
        result = tray_host_match(out, result, TRAY_MIRROR_MAX);
        report->hidden = result - explorer;
        report->attempted = result;
        for (int i = 0; i < result; i++) report->live += out[i].has_pixels;
        report->cached = tray_cached_artwork(out, result);
    }
    if (context_target.element) {
        report->context = native_context(u, shell, &context_target, from, at, context_onscreen);
        *clicked = report->context == CONTEXT_SENT || report->context == CONTEXT_UIA;
        IUIAutomationElement_Release(context_target.element);
    }
    if (refresh && result) {
        trace("tray mirror: artwork live %d/%d (cached=%d dpi=%u)",
              report->live, result, report->cached, report->dpi);
        for (int i = 0; i < result; i++)
            if (!out[i].has_pixels && !out[i].cached)
                trace("tray mirror: missing artwork for \"%ls\" hidden=%d bounds=%ld,%ld-%ld,%ld",
                      out[i].name, out[i].hidden, out[i].bounds.left, out[i].bounds.top, out[i].bounds.right,
                      out[i].bounds.bottom);
    }
    return result;
}

static int scan(IUIAutomation *u, HWND shell, TrayMirrorEntry *out, bool refresh, uint64_t click, const wchar_t *name, bool right_click, POINT from, ULONGLONG at, bool *clicked, TrayDiagnostics *report)
{
    int result = scan_items(u, shell, out, refresh, click, name, right_click, from, at, clicked, report);
    if (!click || !u || !shell ||
        !tray_context_retry(*clicked, shell_revealed(shell), !right_click || context_input_current(from, at))) return result;
    TaskbarLease lease = {0};
    lease_begin(&lease, shell, right_click, from, at);
    if (lease.active) {
        result = scan_items(u, shell, out, refresh, click, name, right_click, from, at, clicked, report);
        if (!right_click && *clicked) Sleep(250);
        lease_end(&lease);
    }
    return result;
}

static IUIAutomation *start_automation(void)
{
    IUIAutomation *u = NULL;
    CoCreateInstance(&kAutomation, NULL, CLSCTX_INPROC_SERVER, &kAutomationIID, (void **)&u);
    IUIAutomation2 *timeouts = NULL;
    if (u && SUCCEEDED(IUIAutomation_QueryInterface(u, &kAutomation2IID, (void **)&timeouts)) && timeouts) {
        IUIAutomation2_put_ConnectionTimeout(timeouts, 750);
        IUIAutomation2_put_TransactionTimeout(timeouts, 1000);
        IUIAutomation2_Release(timeouts);
    }
    return u;
}

static DWORD WINAPI work(void *unused)
{
    (void)unused;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    HRESULT co = E_FAIL;
    IUIAutomation *u = NULL;
    bool automation_started = false;
    TrayMirrorEntry view[TRAY_MIRROR_MAX];
    for (;;) {
        AcquireSRWLockExclusive(&lock);
        if (!T.notify || (!T.refresh && !T.request_id)) {
            T.busy = false;
            ReleaseSRWLockExclusive(&lock);
            break;
        }
        HWND notify = T.notify;
        unsigned epoch = T.epoch;
        uint64_t click = T.request_id;
        bool right_click = T.right_click;
        POINT from = T.click_from;
        ULONGLONG at = T.click_at;
        wchar_t name[96];
        wcscpy(name, T.request_name);
        bool refresh = T.refresh && !click;
        if (refresh) T.refresh = false;
        T.request_id = 0;
        ReleaseSRWLockExclusive(&lock);

        HWND shell = win_taskbar();
        DWORD shell_pid = 0;
        if (shell) GetWindowThreadProcessId(shell, &shell_pid);
        if (!automation_started && shell) {
            automation_started = true;
            co = CoInitializeEx(NULL, COINIT_MULTITHREADED);
            if (SUCCEEDED(co)) u = start_automation();
        }
        if (refresh) memset(view, 0, sizeof view);
        bool clicked = false;
        TrayDiagnostics report = {0};
        if (click && right_click) report.context = CONTEXT_NO_ITEM;
        int n = refresh || click
            ? scan(u, shell, view, refresh, click, name, right_click, from, at, &clicked, &report) : 0;
        if (click) trace("tray mirror: click right=%d listed=%d visible=%d context=%d clicked=%d", (int)right_click, report.listed, report.visible, (int)report.context, (int)clicked);
        AcquireSRWLockExclusive(&lock);
        bool same_target = T.notify == notify && T.epoch == epoch;
        bool changed = false;
        if (same_target) {
            if (refresh) {
                report.scans = T.report.scans + 1;
                if (!report.context) report.context = T.report.context;
                T.report = report;
            } else {
                if (report.context) T.report.context = report.context;
            }
        }
        if (refresh && same_target) {
            bool same_shell = tray_same_shell((uintptr_t)T.snapshot_shell, T.snapshot_pid,
                                              (uintptr_t)shell, shell_pid);
            bool replaced = tray_shell_replaced((uintptr_t)T.snapshot_shell, T.snapshot_pid,
                                                (uintptr_t)shell, shell_pid);
            uint64_t signature = 0;
            for (int i = 0; i < n; i++) signature = (signature ^ view[i].id) * UINT64_C(1099511628211);
            bool accept = tray_accept_snapshot(&T.shrink, report.authoritative && shell_pid,
                                               same_shell ? T.count : 0, n, signature);
            if (accept && same_shell)
                restore_artwork(view, n, T.snapshot, T.count);
            if (accept || replaced) {
                if (!accept) n = 0;
                changed = T.count != n ||
                          memcmp(view, T.snapshot, (size_t)n * sizeof view[0]) != 0;
                T.snapshot_shell = shell;
                T.snapshot_pid = shell_pid;
                T.count = n;
                if (changed) memcpy(T.snapshot, view, (size_t)n * sizeof view[0]);
            }
        }
        ReleaseSRWLockExclusive(&lock);
        if (same_target && (changed || click))
            PostMessageW(notify, WM_TRAY_MIRROR, changed, click && !clicked);
    }
    if (u) IUIAutomation_Release(u);
    if (SUCCEEDED(co)) CoUninitialize();
    return 0;
}

static void wake_locked(void)
{
    if (T.busy) return;
    HANDLE h = CreateThread(NULL, 0, work, NULL, 0, NULL);
    if (h) {
        T.busy = true;
        CloseHandle(h);
    }
}

void tray_mirror_request(HWND notify)
{
    if (!notify) return;
    AcquireSRWLockExclusive(&lock);
    if (T.notify != notify) {
        T.epoch++;
        T.shrink.pending = false;
    }
    T.notify = notify;
    T.refresh = true;
    wake_locked();
    ReleaseSRWLockExclusive(&lock);
}

void tray_mirror_changed(bool rescan)
{
    AcquireSRWLockExclusive(&lock);
    if (T.notify) {
        if (rescan) {
            T.refresh = true;
            wake_locked();
        } else PostMessageW(T.notify, WM_TRAY_MIRROR, 1, 0);
    }
    ReleaseSRWLockExclusive(&lock);
}

static void request_click(const TrayMirrorEntry *item, bool right, POINT anchor)
{
    if (!item || !item->id || tray_host_activate(item->source, right, anchor)) return;
    POINT from = {0};
    if (right && !GetCursorPos(&from)) return;
    AcquireSRWLockExclusive(&lock);
    if (T.notify) {
        T.request_id = item->id;
        T.right_click = right;
        T.click_from = from;
        T.click_at = GetTickCount64();
        wcscpy(T.request_name, item->name);
        wake_locked();
    }
    ReleaseSRWLockExclusive(&lock);
}

void tray_mirror_invoke(const TrayMirrorEntry *item, POINT anchor) { request_click(item, false, anchor); }
void tray_mirror_open_context(const TrayMirrorEntry *item, POINT anchor) { request_click(item, true, anchor); }

int tray_mirror_snapshot(TrayMirrorEntry *out, int previous, bool *layout_changed)
{
    AcquireSRWLockShared(&lock);
    int n = T.count;
    *layout_changed = n != previous;
    for (int i = 0; i < n && !*layout_changed; i++)
        *layout_changed = out[i].id != T.snapshot[i].id || out[i].hidden != T.snapshot[i].hidden ||
                          wcscmp(out[i].key, T.snapshot[i].key) != 0;
    memcpy(out, T.snapshot, (size_t)n * sizeof *out);
    ReleaseSRWLockShared(&lock);
    for (int i = 0; i < n; i++) tray_host_paint(&out[i]);
    return n;
}

bool tray_mirror_copy_diagnostics(HWND owner)
{
    TrayDiagnostics d;
    int available;
    AcquireSRWLockShared(&lock);
    d = T.report;
    available = T.count;
    ReleaseSRWLockShared(&lock);
    static const wchar_t *const context[] = {
        L"Not attempted", L"Original tray item no longer matched", L"Pointer moved or request expired",
        L"Original tray item could not be verified at the pointer", L"Point is outside the virtual screen",
        L"Windows rejected some or all input", L"Input sent (menu not verified)",
        L"Windows accepted native context request (menu not verified)", L"Original item unavailable while taskbar is hidden"
    };
    wchar_t report[736];
    int n = swprintf(report, ARRAYSIZE(report),
                     L"Dock tray diagnostics\r\nSource: %ls; scans=%u; DPI=%u\r\n"
                     L"Items: listed=%d, visible=%d, mirrored=%d\r\n"
                     L"Artwork: %d/%d live from tray messages, %d from Explorer cache\r\nRight-click: %ls\r\nHidden: %d",
                     d.source ? d.source : L"No scan yet; check Show Windows tray apps", d.scans, d.dpi,
                     d.listed, d.visible, available, d.live, d.attempted, d.cached, context[d.context],
                     d.hidden);
    if (n < 0) return false;
    return clipboard_set_text(owner, report);
}

void tray_mirror_stop(bool clear)
{
    AcquireSRWLockExclusive(&lock);
    T.notify = NULL;
    T.epoch++;
    T.refresh = false;
    T.request_id = 0;
    T.shrink.pending = false;
    if (clear) {
        T.count = 0;
        T.snapshot_shell = NULL;
        T.snapshot_pid = 0;
    }
    ReleaseSRWLockExclusive(&lock);
}
