#ifndef DOCK_POPUP_H
#define DOCK_POPUP_H

#include "ui.h"

enum {
    POP_BELOW = 0,
    POP_BELOW_RIGHT,
    POP_ABOVE,
    POP_RIGHT,
    POP_LEFT,
    POP_FULLSCREEN,
    POP_CENTER,
    POP_BELOW_CENTER
};

typedef struct PopupBar {
    HWND  hwnd;
    int (*hit)(POINT pt, void *ctx);
    void *ctx;
    int   current;
} PopupBar;

typedef struct Popup Popup;
typedef void (*PopupDraw)(Popup *p, Ui *u);

struct Popup {
    PopupDraw draw;
    void     *ctx;
    RECT      anchor;
    int       place;
    float     w, h;
    float     radius, aside;
    int       tick_ms;
    uint64_t  tick_deadline;
    RECT      tick_rect;
    bool    (*tick_draw)(Popup *p, Ui *u);
    float     min_w, min_h, max_w, max_h;
    POINT     resize_origin;
    float     resize_w, resize_h;
    int       resize_x, resize_y;
    bool      resizing;
    unsigned  size_axes;
    bool      no_activate, separate_context_click, ordered_keys, instant;
    bool      first_glass, menubar_surface, capture_requested;
    int       surface_style;
    unsigned  appearance_version;
    bool      menu_surface, flush_anchor;
    bool      plain;
    void    (*body_draw)(Popup *p, Canvas *c);
    int       nclip;
    RECT      clip[4];
    void    (*on_alpha)(Popup *p, int alpha);
    Popup    *parent;
    RECT      keep;

    HWND      bar;
    int     (*bar_hit)(POINT pt, void *ctx);
    void     *bar_ctx;
    int       bar_current;

    int       result;
    bool      done;
    bool      back;
    int       switch_to;

    HWND      hwnd;
    Canvas    cv, zoomed;
    CanvasBox shown_box;
    Glass     glass;
    Image     body, glass_from, before_click, trans_from, trans_plain;
    int       trans_dir;
    RECT      trans_home;
    bool      trans_wait;
    float     s;
    int       x, y, cw, ch;
    float     ox, oy;
    float     t;
    bool      painted;
    int       shown_alpha;
    POINT     shown_at;
    bool      dirty, tracking, vsync;
    Ui        ui;
    LARGE_INTEGER opened_at, glass_swap_at, trans_at;
    float open_from, glide;
};

void popup_set_bar(Popup *p, const PopupBar *bar);
int  popup_run(Popup *p);
bool popup_open(Popup *p);
bool popup_step(Popup *p);
void popup_close(Popup *p);
void popup_cancel_all(void);
bool popup_any_open(void);
bool popup_covers(HWND window);
void popup_work_area(const RECT *anchor, RECT *work);
void popup_invalidate(void);
void popup_recapture(Popup *p);
void popup_appearance_changed(void);
void popup_crossfade_from_current(Popup *p, int drift_x);
void popup_fade_out(HWND h, Canvas *canvas, int from_alpha, float seconds, int drift_x, int drift_y);
bool popup_elastic(void);
bool popup_fading(void);
bool popup_moving(void);
void popup_fade_tick(void);
float popup_anim_seconds(void);
float popup_slide_seconds(void);

#endif
