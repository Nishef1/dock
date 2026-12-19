/*
 * menu.h - LiteDock's own glass menus, built from an ordinary HMENU so the
 * dock and the menu bar keep building menus with AppendMenu.
 */
#ifndef LITEDOCK_MENU_H
#define LITEDOCK_MENU_H

#include "popup.h"

typedef struct MenuOpts {
    RECT  anchor;            /* screen rectangle the menu opens from        */
    int   place;             /* POP_BELOW, POP_ABOVE, ...                    */
    bool  first_glass;        /* Show glass in frame one rather than a second pass. */
    HWND  target;            /* another app's menu: it gets WM_INITMENUPOPUP */
    /* the menu bar: hovering another item, or Left/Right, switches menus */
    HWND  bar;
    int (*bar_hit)(POINT pt, void *ctx);
    void *bar_ctx;
    int   bar_current, bar_count;
} MenuOpts;

/* show the menu and wait; returns the chosen command id, or 0.
   switch_to (may be NULL) gets the menu bar item to open next, or -1 */
int menu_track(HMENU m, const MenuOpts *o, int *switch_to);

/* the same for the common case of a plain anchor point */
int menu_track_at(HMENU m, RECT anchor, int place);

#endif
