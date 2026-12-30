#ifndef DOCK_MENU_H
#define DOCK_MENU_H

#include "popup.h"
#include <time.h>

typedef struct MenuOpts {
    RECT  anchor;
    int   place;
    bool  first_glass, menubar_surface;
    HWND  target;
    HWND  bar;
    int (*bar_hit)(POINT pt, void *ctx);
    void *bar_ctx;
    const wchar_t *(*item_glyph)(UINT id, void *ctx);
    const Image *(*item_icon)(UINT id, void *ctx);
    void *item_ctx;
    int   bar_current, bar_count;
    float max_width;
} MenuOpts;

int menu_track(HMENU m, const MenuOpts *o, int *switch_to);

int menu_track_child(HMENU m, Popup *parent, RECT anchor);
int menu_track_at(HMENU m, RECT anchor, int place);

bool menu_confirm(HWND owner, Popup *parent, const wchar_t *glyph, const wchar_t *title,
                  const wchar_t *detail, const wchar_t *action);

int menu_shutdown_minutes(Popup *parent, int def_minutes, time_t pending_at);

#endif

