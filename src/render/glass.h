#ifndef LITEDOCK_GLASS_H
#define LITEDOCK_GLASS_H

#include "canvas.h"

#include "appearance.h"

typedef struct Glass {
    Image    src;
    RECT     rc;
    int      blur;
    uint32_t sum;
    ULONGLONG when;
    bool     clean;
    HDC      dc;
    HBITMAP  bmp;
    void    *bits;
    int      bw, bh;
} Glass;

bool glass_capture(Glass *g, RECT rc, int blur_px, const HWND *exclude, int nexclude);
bool glass_capture_reduced(Glass *g, RECT rc, int blur_px, const HWND *exclude, int nexclude, int divisor);
void glass_free(Glass *g);
unsigned glass_still_captures(void);

void glass_rrect(Canvas *c, const Glass *g, int ox, int oy,
                 float x, float y, float w, float h, float r, const GlassParams *p);

#endif
