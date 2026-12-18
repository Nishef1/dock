/*
 * edges.c - hot corners and the top edge.
 *
 * A low-level mouse hook is installed only while a hidden menu bar or a hot
 * corner needs it, and it does almost nothing per move: it compares the
 * pointer with the selected display's edges. A corner fires once the pointer
 * has rested in it for a moment, and again only after it has left.
 */
#include "edges.h"
#include "app.h"
#include "core/platform.h"
#include "menubar/menubar.h"
#include "menubar/panels.h"
#include "launchpad/launchpad.h"

static struct {
    HHOOK    hook;
    RECT     mon;
    int      corner;        /* 0 none, 1 TL, 2 TR, 3 BL, 4 BR */
    bool     fired, at_top;
    UINT_PTR timer;
} E;

static int action_of(int corner)
{
    const Config *c = &app.cfg;
    switch (corner) {
    case 1: return c->corner_tl;
    case 2: return c->corner_tr;
    case 3: return c->corner_bl;
    case 4: return c->corner_br;
    }
    return CORNER_NONE;
}

static void run(int action)
{
    switch (action) {
    case CORNER_LAUNCHPAD:   launchpad_show(false); break;
    case CORNER_DESKTOP:     send_chord(VK_LWIN, 0, 'D'); break;
    case CORNER_TASKVIEW:    send_chord(VK_LWIN, 0, VK_TAB); break;
    case CORNER_CONTROL:     menubar_open_panel(PANEL_CONTROL); break;
    case CORNER_LOCK:        LockWorkStation(); break;
    case CORNER_SCREENSAVER: DefWindowProcW(GetDesktopWindow(), WM_SYSCOMMAND, SC_SCREENSAVE, 0); break;
    }
}

static int corner_at(POINT pt)
{
    if (!PtInRect(&E.mon, pt)) return 0;
    int z = 2;
    bool l = pt.x <= E.mon.left + z, r = pt.x >= E.mon.right - 1 - z;
    bool t = pt.y <= E.mon.top + z, b = pt.y >= E.mon.bottom - 1 - z;
    if (t && l) return 1;
    if (t && r) return 2;
    if (b && l) return 3;
    if (b && r) return 4;
    return 0;
}

static void CALLBACK dwell(HWND h, UINT msg, UINT_PTR id, DWORD t)
{
    (void)h; (void)msg; (void)t;
    KillTimer(NULL, id);
    E.timer = 0;
    POINT pt;
    GetCursorPos(&pt);
    int c = corner_at(pt);
    if (c && c == E.corner && !E.fired && !app.fullscreen && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
        E.fired = true;
        int a = action_of(c);
        trace("edges: corner %d runs action %d", c, a);
        run(a);
    }
}

static LRESULT CALLBACK hook_proc(int code, WPARAM wp, LPARAM lp)
{
    if (code == HC_ACTION && wp == WM_MOUSEMOVE) {
        POINT pt = ((const MSLLHOOKSTRUCT *)lp)->pt;
        int c = corner_at(pt);
        if (c != E.corner) {
            E.corner = c;
            E.fired = false;
            if (E.timer) { KillTimer(NULL, E.timer); E.timer = 0; }
            if (c && action_of(c) != CORNER_NONE) E.timer = SetTimer(NULL, 0, 160, dwell);
        }
        bool top = PtInRect(&E.mon, pt) && pt.y <= E.mon.top + 1 && !c;
        if (top && !E.at_top && app.cfg.mb_enabled && app.cfg.mb_autohide && !app.fullscreen) menubar_reveal();
        E.at_top = top;
    }
    return CallNextHookEx(NULL, code, wp, lp);
}

void edges_stop(void)
{
    if (E.hook) UnhookWindowsHookEx(E.hook);
    E.hook = NULL;
    if (E.timer) KillTimer(NULL, E.timer);
    E.timer = 0;
}

void edges_apply(void)
{
    const Config *c = &app.cfg;
    bool need = (c->mb_enabled && c->mb_autohide) || c->corner_tl || c->corner_tr || c->corner_bl || c->corner_br;
    RECT area;
    display_area(&area, NULL);
    if (!EqualRect(&area, &E.mon)) {
        E.mon = area;
        E.corner = 0;
        E.fired = E.at_top = false;
        if (E.timer) KillTimer(NULL, E.timer);
        E.timer = 0;
    }
    if (need && !E.hook) {
        E.hook = SetWindowsHookExW(WH_MOUSE_LL, hook_proc, app.inst, 0);
        trace("edges: watching the pointer (%d)", E.hook != NULL);
    } else if (!need && E.hook) {
        edges_stop();
        trace("edges: stopped");
    }
}
