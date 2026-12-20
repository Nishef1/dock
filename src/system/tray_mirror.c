#include "tray_mirror.h"
#include "tray_artwork.h"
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
static const IID kExpandIID = {0x619be086,0x1f4e,0x4ee4,{0xba,0xfa,0x21,0x01,0x28,0x73,0x87,0x30}};
static const IID kLegacyIID = {0x828055ad,0x355b,0x4435,{0x86,0xd5,0x3b,0x51,0xc1,0x4a,0x9b,0x1b}};

typedef enum ShotResult {
    SHOT_OK, SHOT_BOUNDS, SHOT_OWNER, SHOT_COPY, SHOT_MATTE, SHOT_COUNT
} ShotResult;

typedef enum ContextResult {
    CONTEXT_NONE, CONTEXT_NO_ITEM, CONTEXT_POINTER, CONTEXT_OWNER,
    CONTEXT_SCREEN, CONTEXT_INPUT, CONTEXT_SENT, CONTEXT_UIA, CONTEXT_NATIVE_HIDDEN
} ContextResult;

typedef struct TrayDiagnostics {
    unsigned scans, dpi;
    int listed, visible, attempted, cached, outcomes[SHOT_COUNT];
    const wchar_t *source, *overflow;
    ContextResult context;
    bool authoritative, unavailable, has_overflow;
} TrayDiagnostics;

static SRWLOCK lock = SRWLOCK_INIT;
static struct {
    HWND notify, snapshot_shell;
    int limit, count;
    unsigned epoch;
    bool busy, refresh, has_overflow, open_overflow;
    uint64_t request_id;
    bool right_click;
    POINT click_from;
    ULONGLONG click_at;
    wchar_t request_name[96];
    TrayMirrorEntry snapshot[TRAY_MIRROR_MAX];
    TrayDiagnostics report;
    TrayShrink shrink;
} T;

typedef struct Shot {
    HDC screen, dc;
    HBITMAP bmp;
    uint32_t *bits;
} Shot;

static bool begin_shot(Shot *s)
{
    s->screen = GetDC(NULL);
    if (!s->screen) return false;
    s->dc = CreateCompatibleDC(s->screen);
    if (!s->dc) return false;
    BITMAPINFO bi = {0};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = TRAY_PX;
    bi.bmiHeader.biHeight = -TRAY_PX;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    s->bmp = CreateDIBSection(s->dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    s->bits = bits;
    return s->bmp && SelectObject(s->dc, s->bmp) != NULL;
}

static void end_shot(Shot *s)
{
    if (s->dc) DeleteDC(s->dc);
    if (s->bmp) DeleteObject(s->bmp);
    if (s->screen) ReleaseDC(NULL, s->screen);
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

static bool icon_uncovered(HWND tray, int x, int y, int n)
{
    int edge = n - 1;
    return owner_at(tray, x, y) && owner_at(tray, x + edge, y) &&
           owner_at(tray, x, y + edge) && owner_at(tray, x + edge, y + edge) &&
           owner_at(tray, x + n / 2, y + n / 2);
}

static ShotResult grab_icon(Shot *s, HWND tray, RECT b, UINT dpi, TrayMirrorEntry *out)
{
    int want = MulDiv(19, (int)dpi, 96);
    if (want < 8 || want > 96) return SHOT_BOUNDS;
    int w = (int)(b.right - b.left), h = (int)(b.bottom - b.top);
    if (w < 4 || h < 4 || w > 8 * want || h > 8 * want) return SHOT_BOUNDS;
    if (w < want) want = w;
    if (h < want) want = h;
    int x = (int)b.left + (w - want) / 2, y = (int)b.top + (h - want) / 2;
    if (!icon_uncovered(tray, x, y, want)) return SHOT_OWNER;
    int n = want < TRAY_PX ? want : TRAY_PX;
    memset(out->px, 0, sizeof out->px);
    out->size = n;
    bool copied_any = false;
    const DWORD rops[] = { SRCCOPY | CAPTUREBLT, SRCCOPY };
    for (int i = 0; i < (int)ARRAYSIZE(rops); i++) {
        BOOL copied;
        if (n == want) {
            copied = BitBlt(s->dc, 0, 0, n, n, s->screen, x, y, rops[i]);
        } else {
            SetStretchBltMode(s->dc, HALFTONE);
            SetBrushOrgEx(s->dc, 0, 0, NULL);
            copied = StretchBlt(s->dc, 0, 0, TRAY_PX, TRAY_PX, s->screen, x, y, want, want, rops[i]);
        }
        if (!copied) continue;
        copied_any = true;
        GdiFlush();
        if (!icon_uncovered(tray, x, y, want)) return SHOT_OWNER;
        if (tray_pixels(s->bits, n, out->px)) {
            out->size = tray_trim(out->px, n);
            out->lightness = tray_pixels_lightness(out->px, out->size);
            return SHOT_OK;
        }
    }
    return copied_any ? SHOT_MATTE : SHOT_COPY;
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
        wcscmp(class_name, L"Windows.UI.Composition.DesktopWindowContentBridge")) return TRUE;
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

static bool open_chevron(IUIAutomationElement *e)
{
    IUIAutomationExpandCollapsePattern *p = NULL;
    if (SUCCEEDED(IUIAutomationElement_GetCurrentPatternAs(e, UIA_ExpandCollapsePatternId, &kExpandIID, (void **)&p)) && p) {
        enum ExpandCollapseState state;
        HRESULT hr = IUIAutomationExpandCollapsePattern_get_CurrentExpandCollapseState(p, &state);
        bool opened = SUCCEEDED(hr) && (state == ExpandCollapseState_Expanded ||
                      (state != ExpandCollapseState_LeafNode && SUCCEEDED(IUIAutomationExpandCollapsePattern_Expand(p))));
        IUIAutomationExpandCollapsePattern_Release(p);
        if (opened) return true;
    }
    return invoke(e);
}

static bool overflow_control(IUIAutomation *u, bool invoke_control, const wchar_t **status)
{
    HWND shell = FindWindowW(L"Shell_TrayWnd", NULL);
    *status = !u ? L"UI Automation unavailable" : L"Windows taskbar not visible";
    if (!u || !shell || !IsWindowVisible(shell)) return false;
    const struct {
        PROPERTYID property;
        const wchar_t *name;
    } selectors[] = {
        {UIA_ClassNamePropertyId, L"SystemTray.ChevronIconView"},
        {UIA_ClassNamePropertyId, L"ChevronIconView"},
        {UIA_AutomationIdPropertyId, L"NotificationChevron"},
    };
    RECT area;
    if (!GetWindowRect(shell, &area)) return false;
    *status = L"Windows overflow button not available";
    for (int i = 0; i < (int)ARRAYSIZE(selectors); i++) {
        bool opened = false;
        int count;
        IUIAutomationElementArray *list = items(u, shell, selectors[i].property, selectors[i].name, &count);
        if (!list) continue;
        for (int j = 0; j < count && !opened; j++) {
            IUIAutomationElement *e = NULL;
            if (FAILED(IUIAutomationElementArray_GetElement(list, j, &e)) || !e) continue;
            BOOL enabled = FALSE, offscreen = TRUE;
            RECT box, clip;
            if (SUCCEEDED(IUIAutomationElement_get_CurrentIsEnabled(e, &enabled)) && enabled &&
                SUCCEEDED(IUIAutomationElement_get_CurrentIsOffscreen(e, &offscreen)) && !offscreen &&
                SUCCEEDED(IUIAutomationElement_get_CurrentBoundingRectangle(e, &box)) &&
                IntersectRect(&clip, &box, &area) && EqualRect(&clip, &box)) {
                opened = !invoke_control || open_chevron(e);
                if (invoke_control)
                    *status = opened ? L"Windows accepted the open request" : L"Windows did not accept the open request";
            }
            IUIAutomationElement_Release(e);
        }
        IUIAutomationElementArray_Release(list);
        if (opened) return true;
    }
    return false;
}

static int overflow_count(IUIAutomation *u, HWND shell)
{
    DWORD explorer = 0;
    GetWindowThreadProcessId(shell, &explorer);
    if (!explorer) return 0;
    const wchar_t *const classes[] = {L"TopLevelWindowForOverflowXamlIsland", L"NotifyIconOverflowWindow"};
    for (int i = 0; i < (int)ARRAYSIZE(classes); ++i) {
        HWND w = FindWindowW(classes[i], NULL);
        DWORD pid = 0;
        if (!w || !GetWindowThreadProcessId(w, &pid) || pid != explorer) continue;
        IUIAutomationElementArray *list = NULL;
        int n = 0;
        if (i == 1) {
            HWND toolbar = FindWindowExW(w, NULL, L"ToolbarWindow32", NULL);
            if (toolbar) list = items(u, toolbar, UIA_ControlTypePropertyId, NULL, &n);
        } else {
            list = notify_items(u, w, &n);
        }
        if (list) IUIAutomationElementArray_Release(list);
        if (n > 0) return n;
    }
    return 0;
}

static bool invoke_overflow(IUIAutomation *u, const wchar_t **status)
{
    HWND shell = FindWindowW(L"Shell_TrayWnd", NULL);
    if (!u || !shell || !IsWindowVisible(shell) || overflow_count(u, shell) <= 0) {
        *status = L"No accessible hidden tray icons";
        return false;
    }
    return overflow_control(u, true, status);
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

typedef struct MenuProbe {
    HWND seen[256];
    int count;
    DWORD pid;
    RECT origin;
    HWND found;
} MenuProbe;

static BOOL CALLBACK collect_window(HWND h, LPARAM context)
{
    MenuProbe *probe = (MenuProbe *)context;
    if (IsWindowVisible(h) && probe->count < (int)ARRAYSIZE(probe->seen)) probe->seen[probe->count++] = h;
    return TRUE;
}

static BOOL CALLBACK find_menu(HWND h, LPARAM context)
{
    MenuProbe *probe = (MenuProbe *)context;
    if (!IsWindowVisible(h)) return TRUE;
    for (int i = 0; i < probe->count; i++) if (probe->seen[i] == h) return TRUE;
    DWORD pid = 0;
    wchar_t cls[32];
    RECT r, near_icon = probe->origin;
    GetWindowThreadProcessId(h, &pid);
    if (pid == probe->pid || !GetClassNameW(h, cls, ARRAYSIZE(cls)) || !wcscmp(cls, L"SysShadow") ||
        !GetWindowRect(h, &r)) return TRUE;
    InflateRect(&near_icon, 400, 0);
    if (r.right <= near_icon.left || r.left >= near_icon.right ||
        r.bottom > probe->origin.bottom + 8 || r.bottom < probe->origin.top - 120) return TRUE;
    probe->found = h;
    return FALSE;
}

static void move_menu_under_pointer(HWND menu, POINT anchor, HWND bar)
{
    RECT box, strip;
    MONITORINFO monitor = {.cbSize = sizeof monitor};
    if (!GetWindowRect(menu, &box) || !GetMonitorInfoW(MonitorFromPoint(anchor, MONITOR_DEFAULTTONEAREST), &monitor)) return;
    int w = (int)(box.right - box.left);
    int x = (int)anchor.x - 16;
    int y = bar && GetWindowRect(bar, &strip) ? (int)strip.bottom + 2 : (int)anchor.y;
    if (x + w > monitor.rcMonitor.right - 8) x = (int)monitor.rcMonitor.right - 8 - w;
    if (x < monitor.rcMonitor.left + 8) x = (int)monitor.rcMonitor.left + 8;
    SetWindowPos(menu, NULL, x, y, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    trace("tray mirror: moved native menu to %d,%d", x, y);
}

static bool element_context_at(const Candidate *a, POINT anchor)
{
    MenuProbe probe = {.pid = GetCurrentProcessId(), .origin = a->rect};
    EnumWindows(collect_window, (LPARAM)&probe);
    if (!element_context(a->element)) return false;
    for (int i = 0; i < 25 && !probe.found; i++) {
        EnumWindows(find_menu, (LPARAM)&probe);
        if (!probe.found) Sleep(20);
    }
    if (probe.found) {
        AcquireSRWLockShared(&lock);
        HWND bar = T.notify;
        ReleaseSRWLockShared(&lock);
        move_menu_under_pointer(probe.found, anchor, bar);
    }
    return true;
}

static ContextResult native_context(HWND tray, const Candidate *a, POINT from, ULONGLONG at, bool onscreen)
{
    if (!context_input_current(from, at)) return CONTEXT_POINTER;
    if (element_context_at(a, from)) return CONTEXT_UIA;
    if (!onscreen || !IsWindowVisible(tray)) return CONTEXT_NATIVE_HIDDEN;
    POINT p = {a->rect.left + (a->rect.right-a->rect.left)/2, a->rect.top + (a->rect.bottom-a->rect.top)/2};
    if (!owner_at(tray, p.x, p.y)) {
        BOOL available = FALSE;
        if (FAILED(IUIAutomationElement_GetClickablePoint(a->element, &p, &available)) || !available ||
            !PtInRect(&a->rect, p) || !owner_at(tray, p.x, p.y)) {
            trace("tray mirror: native context point not on the original tray");
            return CONTEXT_OWNER;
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
    trace("tray mirror: native context input %u/%u", sent, (unsigned)ARRAYSIZE(in));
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
    INPUT keys[4] = {0};
    const WORD codes[4] = {VK_LWIN, 'B', 'B', VK_LWIN};
    for (int i = 0; i < 4; i++) {
        keys[i].type = INPUT_KEYBOARD;
        keys[i].ki.wVk = codes[i];
        if (i >= 2) keys[i].ki.dwFlags = KEYEVENTF_KEYUP;
    }
    SendInput(ARRAYSIZE(keys), keys, sizeof keys[0]);
}

static void lease_begin(TaskbarLease *lease, HWND shell)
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
    for (; waited < 60 && !shell_revealed(shell); waited++) {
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

static int scan_items(IUIAutomation *u, HWND shell, TrayMirrorEntry *out, int limit, bool refresh, uint64_t click, const wchar_t *name, bool right_click, POINT from, ULONGLONG at, bool *clicked, TrayDiagnostics *report)
{
    RECT area = {0};
    if (!shell) {
        report->unavailable = true;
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
    if (refresh && on_display) {
        int hidden = overflow_count(u, shell);
        const wchar_t *status;
        report->has_overflow = tray_overflow_available(hidden > 0 && overflow_control(u, false, &status), hidden);
    }
    int total;
    IUIAutomationElementArray *list = taskbar_items(u, shell, on_display, &total);
    if (!list) {
        report->unavailable = !shown;
        if (!shown) report->source = L"Hidden taskbar does not expose live tray buttons";
        return 0;
    }
    report->listed = total;
    bool complete = true;
    Candidate found[32] = {0}, context_target = {0};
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
        if (possible_context) {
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
    Shot shot = {0};
    bool use_shot = refresh && n > 0 && on_display && begin_shot(&shot);
    UINT dpi = report->dpi;
    int result = refresh ? (n < limit ? n : limit) : 0;
    report->visible = n;
    report->attempted = result;
    int *shot_results = report->outcomes;
    for (int i = 0; i < n; i++) {
        Candidate *a = &found[i];
        if (i < result) {
            TrayMirrorEntry *x = &out[i];
            x->id = a->id;
            x->bounds = a->rect;
            wcscpy(x->name, a->name);
            if (use_shot) {
                ShotResult shot_result = grab_icon(&shot, shell, a->rect, dpi, x);
                shot_results[shot_result]++;
                x->has_pixels = shot_result == SHOT_OK;
                if (!x->has_pixels) memset(x->px, 0, sizeof x->px);
            }
        }
        if (click && !right_click && click == a->id && wcscmp(name, a->name) == 0 && !*clicked)
            *clicked = invoke(a->element);
        IUIAutomationElement_Release(a->element);
    }
    end_shot(&shot);
    if (result > shot_results[SHOT_OK]) report->cached = tray_cached_artwork(out, result);
    if (context_target.element) {
        report->context = native_context(shell, &context_target, from, at, context_onscreen);
        *clicked = report->context == CONTEXT_SENT || report->context == CONTEXT_UIA;
        IUIAutomationElement_Release(context_target.element);
    }
    if (refresh && result)
        trace("tray mirror: artwork captured %d/%d (cached=%d bounds=%d owner=%d copy=%d matte=%d dpi=%u)",
              shot_results[SHOT_OK], result, report->cached, shot_results[SHOT_BOUNDS], shot_results[SHOT_OWNER],
              shot_results[SHOT_COPY], shot_results[SHOT_MATTE], dpi);
    return result;
}

static int scan(IUIAutomation *u, HWND shell, TrayMirrorEntry *out, int limit, bool refresh, uint64_t click, const wchar_t *name, bool right_click, POINT from, ULONGLONG at, bool *clicked, TrayDiagnostics *report)
{
    int result = scan_items(u, shell, out, limit, refresh, click, name, right_click, from, at, clicked, report);
    if (!click || *clicked || !u || !shell || shell_revealed(shell)) return result;
    TaskbarLease lease = {0};
    lease_begin(&lease, shell);
    if (lease.active) {
        result = scan_items(u, shell, out, limit, refresh, click, name, right_click, from, GetTickCount64(), clicked, report);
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
        if (!T.notify || (!T.refresh && !T.request_id && !T.open_overflow)) {
            T.busy = false;
            ReleaseSRWLockExclusive(&lock);
            break;
        }
        HWND notify = T.notify;
        unsigned epoch = T.epoch;
        int limit = T.limit;
        uint64_t click = T.request_id;
        bool right_click = T.right_click;
        POINT from = T.click_from;
        ULONGLONG at = T.click_at;
        wchar_t name[96];
        wcscpy(name, T.request_name);
        bool overflow = T.open_overflow;
        bool refresh = T.refresh && !click && !overflow;
        if (refresh) T.refresh = false;
        T.open_overflow = false;
        T.request_id = 0;
        ReleaseSRWLockExclusive(&lock);

        HWND shell = FindWindowW(L"Shell_TrayWnd", NULL);
        if (!automation_started && shell) {
            automation_started = true;
            co = CoInitializeEx(NULL, COINIT_MULTITHREADED);
            if (SUCCEEDED(co)) u = start_automation();
        }
        if (refresh) memset(view, 0, sizeof view);
        bool clicked = false;
        TrayDiagnostics report = {0};
        if (click && right_click) report.context = CONTEXT_NO_ITEM;
        bool opened = !overflow || invoke_overflow(u, &report.overflow);
        int n = refresh || click
            ? scan(u, shell, view, limit, refresh, click, name, right_click, from, at, &clicked, &report) : 0;
        if (overflow) trace("tray mirror: Explorer overflow invoked %d", (int)opened);
        if (click) trace("tray mirror: click right=%d listed=%d visible=%d context=%d clicked=%d", (int)right_click, report.listed, report.visible, (int)report.context, (int)clicked);
        AcquireSRWLockExclusive(&lock);
        bool same_target = T.notify == notify && T.epoch == epoch;
        bool changed = false;
        if (same_target) {
            if (refresh) {
                report.scans = T.report.scans + 1;
                if (!report.context) report.context = T.report.context;
                if (!report.overflow) report.overflow = T.report.overflow;
                T.report = report;
            } else {
                if (report.context) T.report.context = report.context;
                if (report.overflow) T.report.overflow = report.overflow;
            }
        }
        if (refresh && same_target) {
            bool same_shell = shell == T.snapshot_shell && !report.unavailable;
            uint64_t signature = 0;
            for (int i = 0; i < n; i++) signature = (signature ^ view[i].id) * UINT64_C(1099511628211);
            bool accept = tray_accept_snapshot(&T.shrink, report.authoritative,
                                               same_shell ? T.count : 0, n, signature);
            if (accept && same_shell) for (int i = 0; i < n; i++) {
                if (view[i].has_pixels) continue;
                for (int j = 0; j < T.count; j++) {
                    const TrayMirrorEntry *prev = &T.snapshot[j];
                    if (prev->has_pixels && view[i].id == prev->id && !wcscmp(view[i].name, prev->name)) {
                        view[i].has_pixels = true;
                        view[i].size = prev->size;
                        view[i].lightness = prev->lightness;
                        memcpy(view[i].px, prev->px, sizeof view[i].px);
                        break;
                    }
                }
            }
            if (accept || !same_shell) {
                if (!accept) n = 0;
                bool has_overflow = accept && report.has_overflow;
                changed = T.has_overflow != has_overflow || T.count != n ||
                          memcmp(view, T.snapshot, (size_t)n * sizeof view[0]) != 0;
                T.has_overflow = has_overflow;
                T.snapshot_shell = accept ? shell : NULL;
                T.count = n;
                if (changed) memcpy(T.snapshot, view, (size_t)n * sizeof view[0]);
            }
        }
        ReleaseSRWLockExclusive(&lock);
        if (same_target && (changed || click || overflow))
            PostMessageW(notify, WM_TRAY_MIRROR, changed, (click && !clicked) || !opened);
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

void tray_mirror_request(HWND notify, int limit)
{
    if (!notify || limit <= 0) return;
    AcquireSRWLockExclusive(&lock);
    int max = limit < TRAY_MIRROR_MAX ? limit : TRAY_MIRROR_MAX;
    if (T.notify != notify || T.limit != max) {
        T.epoch++;
        T.shrink.pending = false;
    }
    T.notify = notify;
    T.limit = max;
    T.refresh = true;
    wake_locked();
    ReleaseSRWLockExclusive(&lock);
}

static void request_click(const TrayMirrorEntry *item, bool right)
{
    if (!item || !item->id) return;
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

void tray_mirror_invoke(const TrayMirrorEntry *item) { request_click(item, false); }
void tray_mirror_open_context(const TrayMirrorEntry *item) { request_click(item, true); }

void tray_mirror_open_overflow(void)
{
    AcquireSRWLockExclusive(&lock);
    if (T.notify && T.has_overflow) {
        T.open_overflow = true;
        wake_locked();
    }
    ReleaseSRWLockExclusive(&lock);
}

int tray_mirror_snapshot(TrayMirrorEntry *out, bool *has_overflow)
{
    AcquireSRWLockShared(&lock);
    int n = T.count;
    *has_overflow = T.has_overflow;
    memcpy(out, T.snapshot, (size_t)n * sizeof *out);
    ReleaseSRWLockShared(&lock);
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
        L"Original tray point was obscured", L"Point is outside the virtual screen",
        L"Windows rejected some or all input", L"Input sent (menu not verified)",
        L"Windows accepted native context request", L"Original item unavailable while taskbar is hidden"
    };
    wchar_t report[736];
    int n = swprintf(report, ARRAYSIZE(report),
                     L"Dock tray diagnostics\r\nSource: %ls; scans=%u; DPI=%u\r\n"
                     L"Items: listed=%d, visible=%d, mirrored=%d\r\n"
                     L"Artwork: %d/%d live, %d from Explorer cache (bounds=%d, owner=%d, copy=%d, matte=%d)\r\nRight-click: %ls\r\nOverflow: %ls",
                     d.source ? d.source : L"No scan yet; check Show Windows tray apps", d.scans, d.dpi,
                     d.listed, d.visible, available, d.outcomes[SHOT_OK], d.attempted, d.cached, d.outcomes[SHOT_BOUNDS],
                     d.outcomes[SHOT_OWNER], d.outcomes[SHOT_COPY], d.outcomes[SHOT_MATTE], context[d.context],
                     d.overflow ? d.overflow : L"Not attempted");
    if (n < 0) return false;
    SIZE_T bytes = ((SIZE_T)n + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) return false;
    void *dst = GlobalLock(memory);
    if (!dst) { GlobalFree(memory); return false; }
    memcpy(dst, report, bytes);
    GlobalUnlock(memory);
    if (!OpenClipboard(owner)) { GlobalFree(memory); return false; }
    bool ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, memory) != NULL;
    CloseClipboard();
    if (!ok) GlobalFree(memory);
    return ok;
}

void tray_mirror_stop(bool clear)
{
    AcquireSRWLockExclusive(&lock);
    T.notify = NULL;
    T.epoch++;
    T.refresh = T.open_overflow = false;
    T.request_id = 0;
    T.has_overflow = false;
    T.shrink.pending = false;
    if (clear) T.count = 0;
    ReleaseSRWLockExclusive(&lock);
}
