#include "edges.h"
#include "edges_model.h"
#include "app.h"
#include "core/platform.h"
#include "dock/dock.h"
#include "menubar/menubar.h"
#include "menubar/panels.h"
#include "search/spotlight.h"

static struct {
    RECT     mon, monitors[EDGE_MONITORS];
    int      count, corner, corner_monitor, calling;
    bool     fired, at_top, at_dock;
    UINT_PTR timer;
    ULONGLONG corner_since, calling_since;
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
    case CORNER_LAUNCHPAD:   spotlight_apps(); break;
    case CORNER_DESKTOP:     send_chord(VK_LWIN, 0, 'D'); break;
    case CORNER_TASKVIEW:    send_chord(VK_LWIN, 0, VK_TAB); break;
    case CORNER_CONTROL:     menubar_open_panel(PANEL_CONTROL); break;
    case CORNER_LOCK:        LockWorkStation(); break;
    case CORNER_SCREENSAVER: DefWindowProcW(GetDesktopWindow(), WM_SYSCOMMAND, SC_SCREENSAVE, 0); break;
    }
}

static BOOL CALLBACK track_monitor(HMONITOR monitor, HDC dc, LPRECT area, LPARAM data)
{
    (void)monitor; (void)dc; (void)data;
    E.monitors[E.count++] = *area;
    return E.count < EDGE_MONITORS;
}

static bool follows_pointer(void) { return app.cfg.follow_pointer && E.count > 1; }

static void follow_pointer(POINT pt, int monitor, bool held, ULONGLONG now)
{
    HideEdge edge = app.cfg.position == POS_LEFT ? HIDE_EDGE_LEFT :
                    app.cfg.position == POS_RIGHT ? HIDE_EDGE_RIGHT : HIDE_EDGE_BOTTOM;
    bool calls = follows_pointer() && !app.fullscreen && !held && monitor >= 0 && edge_calls_dock(E.monitors[monitor], E.mon, edge, pt);
    int calling = calls ? monitor + 1 : 0;
    if (calling != E.calling) {
        E.calling = calling;
        E.calling_since = now;
    }
    if (!calling || now - E.calling_since < EDGE_FOLLOW_MS) return;
    E.calling = 0;
    trace("edges: dock follows the pointer to monitor %d", monitor);
    display_follow(pt);
    app_displays_changed();
}

static void CALLBACK sample_pointer(HWND h, UINT msg, UINT_PTR id, DWORD t)
{
    (void)h; (void)msg; (void)id; (void)t;
    POINT pt;
    if (!GetCursorPos(&pt)) return;
    int monitor = edge_monitor_at(E.monitors, E.count, pt);
    int corner = monitor >= 0 ? edge_corner_at(E.monitors[monitor], pt) : 0;
    bool held = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    int c = app.fullscreen || held ? 0 : corner;
    ULONGLONG now = GetTickCount64();
    if (c != E.corner || (c && monitor != E.corner_monitor)) {
        E.corner = c;
        E.corner_monitor = monitor;
        E.fired = false;
        E.corner_since = now;
    }
    if (c && !E.fired && now - E.corner_since >= EDGE_CORNER_MS) {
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
    follow_pointer(pt, monitor, held, now);
}

void edges_stop(void)
{
    if (E.timer) KillTimer(NULL, E.timer);
    E.timer = 0;
    E.corner = E.calling = 0;
    E.fired = E.at_top = E.at_dock = false;
}

void edges_apply(void)
{
    const Config *c = &app.cfg;
    E.count = 0;
    EnumDisplayMonitors(NULL, NULL, track_monitor, 0);
    bool need = (!app.fullscreen && (follows_pointer() || (c->mb_enabled && c->mb_autohide) ||
                 c->corner_tl || c->corner_tr || c->corner_bl || c->corner_br)) ||
                c->autohide || (c->intellihide && !c->reserve_space);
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
