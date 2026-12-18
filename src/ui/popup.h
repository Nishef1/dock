/*
 * popup.h - LiteDock's own popups: menus, Control Center, the calendar, the
 * weather, window previews and Launchpad all open in one of these.
 *
 * A popup is a layered window with a glass body. It runs a small modal loop
 * (like TrackPopupMenu does) that keeps the dock and menu bar animating, and
 * it closes when the user clicks elsewhere, presses Esc or switches apps.
 */
#ifndef LITEDOCK_POPUP_H
#define LITEDOCK_POPUP_H

#include "ui.h"

enum {
    POP_BELOW = 0,      /* under the anchor, left aligned (menu bar)          */
    POP_BELOW_RIGHT,    /* under the anchor, right edges aligned              */
    POP_ABOVE,          /* above the anchor, centred (dock at the bottom)     */
    POP_RIGHT,          /* right of the anchor, top aligned (submenus, dock left) */
    POP_LEFT,           /* left of the anchor (dock right)                    */
    POP_FULLSCREEN      /* covers the monitor (Launchpad)                     */
};

typedef struct Popup Popup;
typedef void (*PopupDraw)(Popup *p, Ui *u);

struct Popup {
    /* set by the caller */
    PopupDraw draw;
    void     *ctx;
    RECT      anchor;      /* screen rectangle the popup opens from */
    int       place;
    float     w, h;        /* body size in DIPs; the draw function may change it */
    float     radius;      /* corner radius in DIPs (default 12) */
    int       tick_ms;     /* redraw at least this often (0: only on input) */
    bool      no_activate; /* show without taking the keyboard (submenus) */
    bool      plain;       /* no shadow margin and no body (Launchpad draws its own) */
    /* draws a plain popup's background once; it is kept between frames */
    void    (*body_draw)(Popup *p, Canvas *c);
    Popup    *parent;
    RECT      keep;        /* parent area that keeps this one open (submenu row) */

    /* the menu bar: moving over another of its items switches menus */
    HWND      bar;
    int     (*bar_hit)(POINT pt, void *ctx);
    void     *bar_ctx;
    int       bar_current;

    /* results */
    int       result;      /* the draw function sets it, with done */
    bool      done;
    bool      back;        /* closed because the pointer went back to the parent */
    int       switch_to;   /* menu bar item to open next, or -1 */

    /* state */
    HWND      hwnd;
    Canvas    cv;
    Glass     glass;
    Image     body;        /* cached shadow + glass body */
    float     s;           /* DPI scale */
    int       x, y, cw, ch;/* window position and size in pixels */
    float     ox, oy;      /* body origin in the canvas */
    float     t;           /* fade in, 0..1 */
    bool      dirty, tracking;
    Ui        ui;
    LARGE_INTEGER last;
};

/* open, run until closed, close; returns p->result */
int  popup_run(Popup *p);
/* the same in steps, for menus that open submenus */
bool popup_open(Popup *p);
bool popup_step(Popup *p);         /* false once closed */
void popup_close(Popup *p);
/* close every open popup (e.g. the app is quitting) */
void popup_cancel_all(void);
bool popup_any_open(void);
/* the monitor work area a popup at this anchor will be kept inside */
void popup_work_area(const RECT *anchor, RECT *work);
/* request a redraw from another thread or callback */
void popup_invalidate(void);

#endif
