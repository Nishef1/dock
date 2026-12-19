#include "tray_mirror.h"
#include "tray_input.h"
#include "core/platform.h"
#include <uiautomationclient.h>
#include <oleauto.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static const CLSID kAutomation = {0xff48dba4,0x60ef,0x4201,{0xaa,0x87,0x54,0x10,0x3e,0xef,0x59,0x4e}};
static const IID kAutomationIID = {0x30cbe57d,0xd9d0,0x452a,{0xab,0x13,0x7a,0xc5,0xac,0x48,0x25,0xee}};
static const IID kAutomation2IID = {0x34723aff,0x0c9d,0x49d0,{0x98,0x96,0x7a,0xb5,0x2d,0xf8,0xcd,0x8a}};
static const IID kInvokeIID = {0xfb377fbe,0x8ea6,0x46d5,{0x9c,0x73,0x64,0x99,0x64,0x2d,0x30,0x59}};
static const IID kLegacyIID = {0x828055ad,0x355b,0x4435,{0x86,0xd5,0x3b,0x51,0xc1,0x4a,0x9b,0x1b}};

static SRWLOCK lock = SRWLOCK_INIT;
static struct {
    HWND notify;
    int limit, count;
    unsigned epoch;
    bool busy, refresh;
    uint64_t request_id;
    bool right_click;
    POINT click_from;
    ULONGLONG click_at;
    wchar_t request_name[96];
    TrayMirrorEntry snapshot[TRAY_MIRROR_MAX];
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

typedef enum ShotResult {
    SHOT_OK, SHOT_BOUNDS, SHOT_OWNER, SHOT_COPY, SHOT_MATTE, SHOT_COUNT
} ShotResult;

static ShotResult grab_icon(Shot *s, HWND tray, RECT b, UINT dpi, TrayMirrorEntry *out)
{
    int want = MulDiv(19, (int)dpi, 96);
    if (want < 8 || want > 96) return SHOT_BOUNDS;
    int w = (int)(b.right - b.left), h = (int)(b.bottom - b.top);
    if (w < 4 || h < 4 || w > 8 * want || h > 8 * want) return SHOT_BOUNDS;
    if (w < want) want = w;
    if (h < want) want = h;
    int x = (int)b.left + (w - want) / 2, y = (int)b.top + (h - want) / 2;
    int edge = want - 1;
    /* Never sample a covered icon, another window or content outside the taskbar. */
    if (!owner_at(tray, x, y) || !owner_at(tray, x + edge, y) ||
        !owner_at(tray, x, y + edge) || !owner_at(tray, x + edge, y + edge) ||
        !owner_at(tray, x + want / 2, y + want / 2)) return SHOT_OWNER;
    /* Capture at the icon's native size when it fits the buffer: resampling
       here would soften what the menu bar is about to downscale anyway. */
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
        if (!owner_at(tray, x, y) || !owner_at(tray, x+edge, y) ||
            !owner_at(tray, x, y+edge) || !owner_at(tray, x+edge, y+edge) ||
            !owner_at(tray, x+want/2, y+want/2)) return SHOT_OWNER;
        if (tray_pixels(s->bits, n, out->px)) return SHOT_OK;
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

static IUIAutomationElementArray *items(IUIAutomation *u, HWND root, PROPERTYID key, const wchar_t *text)
{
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
        IUIAutomationElement_FindAll(e, TreeScope_Descendants, condition, &array);
        IUIAutomationCondition_Release(condition);
    }
    VariantClear(&value);
    IUIAutomationElement_Release(e);
    return array;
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

static bool native_context(HWND tray, const Candidate *a, POINT from, ULONGLONG at)
{
    POINT now;
    if (!GetCursorPos(&now) || !tray_pointer_stayed(now.x, now.y, from.x, from.y, GetTickCount64()-at) ||
        (GetAsyncKeyState(VK_LBUTTON) & 0x8000) || (GetAsyncKeyState(VK_RBUTTON) & 0x8000)) return false;
    POINT p = {a->rect.left + (a->rect.right-a->rect.left)/2, a->rect.top + (a->rect.bottom-a->rect.top)/2};
    if (!owner_at(tray, p.x, p.y)) {
        BOOL available = FALSE;
        if (FAILED(IUIAutomationElement_GetClickablePoint(a->element, &p, &available)) || !available ||
            !PtInRect(&a->rect, p) || !owner_at(tray, p.x, p.y)) {
            trace("tray mirror: native context point not on the original tray");
            return false;
        }
    }
    int x = GetSystemMetrics(SM_XVIRTUALSCREEN), y = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int w = GetSystemMetrics(SM_CXVIRTUALSCREEN), h = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (w <= 0 || h <= 0 || p.x < x || p.y < y || p.x >= x+w || p.y >= y+h) return false;
    INPUT in[3] = {0};
    for (int i = 0; i < 3; i++) in[i].type = INPUT_MOUSE;
    in[0].mi.dx = tray_absolute_axis(p.x, x, w);
    in[0].mi.dy = tray_absolute_axis(p.y, y, h);
    in[0].mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    in[1].mi.dwFlags = MOUSEEVENTF_RIGHTDOWN;
    in[2].mi.dwFlags = MOUSEEVENTF_RIGHTUP;
    UINT sent = SendInput(ARRAYSIZE(in), in, sizeof in[0]);
    trace("tray mirror: native context input %u/%u", sent, (unsigned)ARRAYSIZE(in));
    return sent == ARRAYSIZE(in);
}

static int scan(IUIAutomation *u, TrayMirrorEntry *out, int limit, bool refresh, uint64_t click, const wchar_t *name, bool right_click, POINT from, ULONGLONG at, bool *clicked)
{
    HWND shell = FindWindowW(L"Shell_TrayWnd", NULL);
    RECT area;
    if (!u || !shell || !IsWindowVisible(shell) || !GetWindowRect(shell, &area)) return 0;
    IUIAutomationElementArray *list = items(u, shell, UIA_AutomationIdPropertyId, L"NotifyItemIcon");
    int total = 0;
    if (list) IUIAutomationElementArray_get_Length(list, &total);
    if (!total) {
        if (list) IUIAutomationElementArray_Release(list);
        list = items(u, shell, UIA_ClassNamePropertyId, L"SystemTray.NotifyIconView");
        if (list) IUIAutomationElementArray_get_Length(list, &total);
    }
    if (!total) {
        if (list) IUIAutomationElementArray_Release(list);
        list = NULL;
        HWND zone = FindWindowExW(shell, NULL, L"TrayNotifyWnd", NULL);
        HWND pager = zone ? FindWindowExW(zone, NULL, L"SysPager", NULL) : NULL;
        HWND toolbar = pager ? FindWindowExW(pager, NULL, L"ToolbarWindow32", NULL) : NULL;
        if (toolbar) list = items(u, toolbar, UIA_ControlTypePropertyId, NULL);
        if (list) IUIAutomationElementArray_get_Length(list, &total);
    }
    if (!list) return 0;
    Candidate found[32] = {0};
    int n = 0;
    for (int i = 0; i < total && n < (int)ARRAYSIZE(found); i++) {
        IUIAutomationElement *e = NULL;
        if (FAILED(IUIAutomationElementArray_GetElement(list, i, &e)) || !e) continue;
        BOOL off = TRUE;
        RECT b, clip;
        uint64_t id;
        if (FAILED(IUIAutomationElement_get_CurrentIsOffscreen(e, &off)) || off ||
            FAILED(IUIAutomationElement_get_CurrentBoundingRectangle(e, &b)) ||
            !IntersectRect(&clip, &area, &b) || !EqualRect(&clip, &b) || !(id = runtime_id(e))) {
            IUIAutomationElement_Release(e);
            continue;
        }
        BSTR caption = NULL;
        IUIAutomationElement_get_CurrentName(e, &caption);
        Candidate *c = &found[n++];
        c->element = e;
        c->id = id;
        c->rect = b;
        wcsncpy(c->name, caption && *caption ? caption : L"Windows tray app", ARRAYSIZE(c->name) - 1);
        SysFreeString(caption);
    }
    IUIAutomationElementArray_Release(list);
    qsort(found, (size_t)n, sizeof found[0], by_position);
    Shot shot = {0};
    bool use_shot = refresh && n > 0 && begin_shot(&shot);
    UINT dpi = win_dpi(shell);
    int result = refresh ? (n < limit ? n : limit) : 0;
    int shot_results[SHOT_COUNT] = {0};
    for (int i = 0; i < n; i++) {
        Candidate *a = &found[i];
        if (i < result) {
            TrayMirrorEntry *x = &out[i];
            x->id = a->id;
            wcscpy(x->name, a->name);
            ShotResult shot_result = use_shot ? grab_icon(&shot, shell, a->rect, dpi, x) : SHOT_COPY;
            shot_results[shot_result]++;
            x->has_pixels = shot_result == SHOT_OK;
            if (!x->has_pixels) memset(x->px, 0, sizeof x->px);
        }
        if (click && click == a->id && wcscmp(name, a->name) == 0 && !*clicked)
            *clicked = right_click ? native_context(shell, a, from, at) : invoke(a->element);
        IUIAutomationElement_Release(a->element);
    }
    end_shot(&shot);
    if (refresh && result)
        trace("tray mirror: artwork captured %d/%d (bounds=%d owner=%d copy=%d matte=%d dpi=%u)",
              shot_results[SHOT_OK], result, shot_results[SHOT_BOUNDS], shot_results[SHOT_OWNER],
              shot_results[SHOT_COPY], shot_results[SHOT_MATTE], dpi);
    return result;
}

static DWORD WINAPI work(void *unused)
{
    (void)unused;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    HRESULT co = CoInitializeEx(NULL, COINIT_MULTITHREADED);
    IUIAutomation *u = NULL;
    if (SUCCEEDED(co)) CoCreateInstance(&kAutomation, NULL, CLSCTX_INPROC_SERVER, &kAutomationIID, (void **)&u);
    IUIAutomation2 *timeouts = NULL;
    if (u && SUCCEEDED(IUIAutomation_QueryInterface(u, &kAutomation2IID, (void **)&timeouts)) && timeouts) {
        IUIAutomation2_put_ConnectionTimeout(timeouts, 750);
        IUIAutomation2_put_TransactionTimeout(timeouts, 1000);
        IUIAutomation2_Release(timeouts);
    }
    for (;;) {
        AcquireSRWLockExclusive(&lock);
        if (!T.notify || (!T.refresh && !T.request_id)) {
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
        bool refresh = T.refresh;
        T.refresh = false;
        T.request_id = 0;
        ReleaseSRWLockExclusive(&lock);
        TrayMirrorEntry view[TRAY_MIRROR_MAX] = {0};
        bool clicked = false;
        int n = scan(u, view, limit, refresh, click, name, right_click, from, at, &clicked);
        AcquireSRWLockExclusive(&lock);
        bool same_target = T.notify == notify && T.epoch == epoch;
        bool changed = false;
        if (refresh && same_target) for (int i = 0; i < n; i++) {
            if (view[i].has_pixels) continue;
            for (int j = 0; j < T.count; j++) {
                const TrayMirrorEntry *prev = &T.snapshot[j];
                if (prev->has_pixels && view[i].id == prev->id && !wcscmp(view[i].name, prev->name)) {
                    view[i] = *prev;  /* an obscured taskbar must not replace a known image */
                    break;
                }
            }
        }
        if (refresh && same_target && (T.count != n || memcmp(view, T.snapshot, (size_t)n * sizeof view[0]))) {
            T.count = n;
            memcpy(T.snapshot, view, (size_t)n * sizeof view[0]);
            changed = true;
        }
        ReleaseSRWLockExclusive(&lock);
        if (same_target && (changed || click)) PostMessageW(notify, WM_TRAY_MIRROR, changed, click && !clicked);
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
    if (T.notify != notify || T.limit != max) T.epoch++;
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

int tray_mirror_snapshot(TrayMirrorEntry *out)
{
    AcquireSRWLockShared(&lock);
    int n = T.count;
    memcpy(out, T.snapshot, (size_t)n * sizeof *out);
    ReleaseSRWLockShared(&lock);
    return n;
}

void tray_mirror_stop(void)
{
    AcquireSRWLockExclusive(&lock);
    T.notify = NULL;
    T.epoch++;
    T.refresh = false;
    T.request_id = 0;
    T.count = 0;
    ReleaseSRWLockExclusive(&lock);
}
