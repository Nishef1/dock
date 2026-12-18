/*
 * LiteDock - a small, fast, macOS-style dock for Windows.
 * Plain C11 + Win32. Shared declarations for all modules.
 */
#ifndef LITEDOCK_H
#define LITEDOCK_H

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef COBJMACROS
#define COBJMACROS
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <stdint.h>
#include <stdbool.h>

#define DOCK_NAME        L"LiteDock"
#define DOCK_MAX_ITEMS   64
#define DOCK_MAX_WINDOWS 24
#define DOCK_PATH_CAP    1024

/* ---------- images ---------- */

/* 32-bit premultiplied BGRA, top-down, tightly packed. */
typedef struct Image {
    int w, h;
    uint32_t *px;
} Image;

/* 8-bit coverage mask (used for text). */
typedef struct Mask {
    int w, h;
    uint8_t *a;
} Mask;

/* A square icon kept as a small mip chain so any size can be drawn sharply. */
typedef struct IconMips {
    int levels;
    Image lv[8];          /* lv[0] is the largest */
} IconMips;

/* Straight (non-premultiplied) colour, components 0..1. */
typedef struct Rgba {
    float r, g, b, a;
} Rgba;

/* Drawing surface: a DIB section bound to a memory DC. */
typedef struct Canvas {
    int w, h;
    uint32_t *px;
    HDC dc;
    HBITMAP bmp;
    HGDIOBJ old;
} Canvas;

/* ---------- configuration ---------- */

enum { BACKDROP_NONE = 0, BACKDROP_BLUR = 1, BACKDROP_ACRYLIC = 2 };
enum { THEME_AUTO = 0, THEME_LIGHT = 1, THEME_DARK = 2 };

typedef struct Config {
    float icon_size;      /* DIP, resting icon size            */
    float max_size;       /* DIP, fully magnified icon size     */
    float spacing;        /* DIP, gap between icons             */
    float magnify_range;  /* in icons: how wide the wave is     */
    float bottom_margin;  /* DIP, gap to the screen edge        */
    float hide_delay_ms;
    bool  magnify;
    bool  autohide;
    bool  show_running;
    bool  reserve_space;
    bool  labels;
    bool  bounce;
    bool  hide_on_fullscreen;
    int   backdrop;       /* BACKDROP_*                         */
    int   theme;          /* THEME_*                            */
} Config;

/* ---------- dock items ---------- */

typedef enum { ITEM_APP = 0, ITEM_SEPARATOR = 1 } ItemKind;

typedef struct Item {
    ItemKind kind;
    bool     pinned;
    bool     alive;               /* false: fading out, removed when invisible */
    wchar_t  path[DOCK_PATH_CAP]; /* what we launch (file, .lnk, folder, shell:) */
    wchar_t  args[512];
    wchar_t  label[128];
    wchar_t  match_exe[MAX_PATH]; /* lower-case exe path used to find windows */
    wchar_t  match_aumid[256];    /* AppUserModelID used to find windows     */
    IconMips icon;
    bool     has_icon;

    HWND     wins[DOCK_MAX_WINDOWS];
    int      nwin;

    float    presence;            /* 0..1, animated */
    float    presence_target;
    float    bounce_t;            /* seconds since bounce began, <0 = idle */
    bool     seen;                /* scratch flag used while scanning windows */
} Item;

/* ---------- render.c ---------- */

bool canvas_resize(Canvas *c, int w, int h);
void canvas_free(Canvas *c);
void canvas_clear(Canvas *c);
void canvas_fill_rect(Canvas *c, float x, float y, float w, float h, Rgba col);
void canvas_rrect(Canvas *c, float x, float y, float w, float h, float r,
                  Rgba fill, Rgba border, float border_w);
void canvas_rrect_shadow(Canvas *c, float x, float y, float w, float h, float r,
                         float blur, float offset_y, float alpha);
void canvas_image(Canvas *c, const Image *src, float x, float y, float size,
                  float alpha, float brightness);
void canvas_mask(Canvas *c, const Mask *m, int x, int y, Rgba col);

/* Generic premultiplied area resampler (shared with icons.c). */
void blit_scaled(uint32_t *dst, int dw, int dh, const Image *src,
                 float x0, float y0, float size, float alpha, float brightness);

bool image_alloc(Image *img, int w, int h);
void image_free(Image *img);
bool text_mask(const wchar_t *text, int px_height, Mask *out);
void mask_free(Mask *m);

/* ---------- icons.c ---------- */

bool  icon_load(const wchar_t *path, int max_px, IconMips *out);
void  icon_free(IconMips *m);
const Image *icon_pick(const IconMips *m, float size);
void  item_resolve(Item *it);   /* fill label + match keys from path */
bool  exe_description(const wchar_t *exe, wchar_t *out, int cap);

/* ---------- apps.c ---------- */

typedef struct ScanResult {
    bool changed;        /* the set of items or their running state changed */
    bool added;          /* new unpinned items were appended                 */
} ScanResult;

ScanResult apps_scan(Item *items, int *count, int cap, bool show_running,
                     HWND self1, HWND self2);
void apps_click(Item *it);          /* activate / cycle / minimise */
void apps_close(Item *it);
bool apps_owns_window(const Item *it, HWND h);
bool launch_item(const Item *it);

/* ---------- config.c ---------- */

void config_defaults(Config *c);
bool config_load(const wchar_t *file, Config *c, Item *items, int *count, int cap);
bool config_write_default(const wchar_t *file);
bool config_pin(const wchar_t *file, const wchar_t *path);
bool config_unpin(const wchar_t *file, const wchar_t *path);
bool config_set(const wchar_t *file, const wchar_t *key, const wchar_t *value);

/* ---------- small helpers ---------- */

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

#endif
