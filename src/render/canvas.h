#ifndef DOCK_CANVAS_H
#define DOCK_CANVAS_H

#include "image.h"

typedef struct Canvas {
    int w, h;
    uint32_t *px;
    HDC dc;
    HBITMAP bmp;
    HGDIOBJ old;
    bool smooth;
} Canvas;

bool canvas_resize(Canvas *c, int w, int h);
void canvas_free(Canvas *c);
void canvas_clear(Canvas *c);
void canvas_fill_rect(Canvas *c, float x, float y, float w, float h, Rgba col);
void canvas_ring(Canvas *c, float cx, float cy, float radius, float stroke, float progress, Rgba track, Rgba fill);
void canvas_rrect(Canvas *c, float x, float y, float w, float h, float r,
                  Rgba fill, Rgba border, float border_w);
void canvas_rrect_shadow(Canvas *c, float x, float y, float w, float h, float r,
                         float blur, float offset_y, float alpha);
void canvas_image(Canvas *c, const Image *src, float x, float y, float size,
                  float alpha, float brightness);
void canvas_mask(Canvas *c, const Mask *m, int x, int y, Rgba col);
void canvas_mask_centered(Canvas *c, const Mask *m, float cx, float cy, Rgba col);
void canvas_mask_swung(Canvas *c, const Mask *m, int x, int y, float angle, Rgba col);
void canvas_fill_below(Canvas *c, float x, float y, float w, float h, float radius, float level, Rgba col);
void canvas_mask_hclip(Canvas *c, const Mask *m, float x, int y, int left, int right,
                       float fade_left, float fade_right, Rgba col);
bool text_reads_rtl(const wchar_t *text);
void canvas_present(Canvas *c, HWND hwnd, int x, int y);
bool canvas_present_alpha(Canvas *c, HWND hwnd, int x, int y, int alpha);
bool canvas_present_rect(Canvas *c, HWND hwnd, int x, int y, int alpha, const RECT *dirty);
bool layered_pose(const Canvas *c, HWND hwnd, int x, int y, int alpha);

float corner_length(float x, float y, bool smooth);
float sd_rrect(float px, float py, float cx, float cy, float hw, float hh, float r);

typedef struct CanvasBox { float x, y, w, h; } CanvasBox;

typedef struct CanvasPage {
    const uint32_t *ink, *plain;
    int   w, h, y;
    float x, share;
} CanvasPage;

bool canvas_pages(Canvas *into, int w, int h, const CanvasPage page[2], CanvasBox panel, float margin,
                  float radius, float blend);
bool canvas_morph(Canvas *into, const Canvas *content, const Image *surface, CanvasBox panel,
                  float margin_x, float margin_y, float trim, float radius, float reveal);
void blit_scaled(uint32_t *dst, int dw, int dh, const Image *src,
                 float x0, float y0, float size, float alpha, float brightness);

bool text_mask(const wchar_t *text, const wchar_t *font, int px_height, int weight, Mask *out);
bool text_mask_fit(const wchar_t *text, const wchar_t *font, int px_height, int weight, int max_width, Mask *out);

#endif
