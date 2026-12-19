#include "edges.h"
#include "app.h"
#include "core/platform.h"
#include "dock/dock.h"
#include "menubar/menubar.h"
#include "menubar/panels.h"
#include "launchpad/launchpad.h"

static struct {
    RECT     mon;
    int      corner;
    bool     fired, at_top, at_dock;
    UINT_PTR timer;
    ULONGLONG corner_since;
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

static void CALLBACK sample_pointer(HWND h, UINT msg, UINT_PTR id, DWORD t)
{
    (void)h; (void)msg; (void)id; (void)t;
    POINT pt;
    if (!GetCursorPos(&pt)) return;
    int corner = corner_at(pt);
    int c = app.fullscreen || (GetAsyncKeyState(VK_LBUTTON) & 0x8000) ? 0 : corner;
    ULONGLONG now = GetTickCount64();
    if (c != E.corner) {
        E.corner = c;
        E.fired = false;
        E.corner_since = now;
    }
    if (c && !E.fired && now - E.corner_since >= 160) {
        E.fired = true;
        int action = action_of(c);
        if (action != CORNER_NONE) {
            trace("edges: corner %d runs action %d", c, action);
            run(action);
        }
    }
    bool top = PtInRect(&E.mon, pt) && pt.y <= E.mon.top + 1 && !corner &&
               app.cfg.mb_enabled && app.cfg.mb_autohide && !app.fullscreen;
    if (top && !E.at_top) menubar_reveal();
    E.at_top = top;
    bool dock_edge = dock_edge_hit(pt);
    if (dock_edge != E.at_dock) {
        E.at_dock = dock_edge;
        HWND dock = dock_hwnd();
        if (dock) PostMessageW(dock, WM_DOCK_EDGE, 0, 0);
    }
}

void edges_stop(void)
{
    if (E.timer) KillTimer(NULL, E.timer);
    E.timer = 0;
    E.corner = 0;
    E.fired = E.at_top = E.at_dock = false;
}

void edges_apply(void)
{
    const Config *c = &app.cfg;
    bool need = c->autohide || (c->intellihide && !c->reserve_space) ||
                (c->mb_enabled && c->mb_autohide) || c->corner_tl || c->corner_tr ||
                c->corner_bl || c->corner_br;
    if (!need) {
        if (E.timer) {
            edges_stop();
            trace("edges: stopped");
        }
        return;
    }
    RECT area;
    display_area(&area, NULL);
    if (!EqualRect(&area, &E.mon)) {
        E.mon = area;
        E.corner = 0;
        E.fired = E.at_top = E.at_dock = false;
    }
    if (!E.timer) {
        E.timer = SetTimer(NULL, 0, 32, sample_pointer);
        trace("edges: watching the pointer (%d)", E.timer != 0);
    }
}
