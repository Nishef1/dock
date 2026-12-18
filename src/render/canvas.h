/*
 * canvas.h - a tiny software rasteriser drawing into a DIB section that is
 * handed to UpdateLayeredWindow (true per-pixel alpha, no GPU device).
 */
#ifndef LITEDOCK_CANVAS_H
#define LITEDOCK_CANVAS_H

#include "image.h"

typedef struct Canvas {
    int w, h;
    uint32_t *px;
    HDC dc;
    HBITMAP bmp;
    HGDIOBJ old;
} Canvas;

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
/* push the canvas to a layered window at screen position (x, y) */
void canvas_present(Canvas *c, HWND hwnd, int x, int y);
void canvas_present_alpha(Canvas *c, HWND hwnd, int x, int y, int alpha);
/* send only part of the canvas (the rest of the window keeps its pixels) */
void canvas_present_rect(Canvas *c, HWND hwnd, int x, int y, int alpha, const RECT *dirty);
/* move a layered window or change its opacity without sending any pixels:
   the compositor redraws it on the GPU, so this costs almost no CPU.
   x == INT_MIN keeps the position */
void layered_move(HWND hwnd, int x, int y, int alpha);

/* signed distance to a rounded rectangle centred at (cx, cy) */
float sd_rrect(float px, float py, float cx, float cy, float hw, float hh, float r);

/* generic premultiplied area resampler (shared with the icon loader) */
void blit_scaled(uint32_t *dst, int dw, int dh, const Image *src,
                 float x0, float y0, float size, float alpha, float brightness);

/* text rendered by GDI into an 8-bit coverage mask */
bool text_mask(const wchar_t *text, const wchar_t *font, int px_height, int weight, Mask *out);

#endif
