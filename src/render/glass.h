/*
 * glass.h - Liquid Glass and frosted-glass materials.
 *
 * The desktop behind a window is captured with GDI (our own windows are
 * excluded from that one copy with SetWindowDisplayAffinity),
 * blurred once per capture, and then every frame the shelf is drawn from it
 * with lens refraction along the bevel, a little chromatic dispersion,
 * vibrancy (saturation), a tint and specular rim highlights.
 */
#ifndef LITEDOCK_GLASS_H
#define LITEDOCK_GLASS_H

#include "canvas.h"

typedef struct GlassParams {
    bool  dark;
    float tint;          /* 0..1 how milky the glass is            */
    float refraction;    /* px the bevel bends the background by   */
    float highlight;     /* 0..1 strength of the specular rim      */
    float saturation;    /* vibrancy, 1 = unchanged                */
    float scale;         /* DPI scale, for hairline widths         */
} GlassParams;

typedef struct Glass {
    Image    src;        /* blurred capture of what is behind the window */
    RECT     rc;         /* screen rectangle of src                      */
    int      blur;
    uint32_t sum;        /* cheap checksum to notice background changes  */
    ULONGLONG when;      /* GetTickCount64 of the last capture           */
    bool     clean;      /* our own windows were left out of the capture */
    HDC      dc;
    HBITMAP  bmp;
    void    *bits;
    int      bw, bh;
} Glass;

/* capture the screen under rc, leaving out the windows in exclude[], and
   blur it; returns true when the result differs from the previous capture */
bool glass_capture(Glass *g, RECT rc, int blur_px, const HWND *exclude, int nexclude);
bool glass_capture_reduced(Glass *g, RECT rc, int blur_px, const HWND *exclude, int nexclude, int divisor);
void glass_free(Glass *g);

/* draw a glass rounded rectangle into the canvas; (ox, oy) is the canvas'
   top-left corner on screen */
void glass_rrect(Canvas *c, const Glass *g, int ox, int oy,
                 float x, float y, float w, float h, float r, const GlassParams *p);

#endif
