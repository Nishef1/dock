#include "core/motion.h"
#include "canvas.h"
#include "font.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>


static inline uint8_t to_u8(float v)
{
    if (v <= 0.f) return 0;
    if (v >= 255.f) return 255;
    return (uint8_t)(v + 0.5f);
}

static inline void blend(uint32_t *d, float sr, float sg, float sb, float sa)
{
    if (sa <= 0.001f) return;
    uint32_t p = *d;
    float inv = 1.f - sa * (1.f / 255.f);
    float db = (float)(p & 255u);
    float dg = (float)((p >> 8) & 255u);
    float dr = (float)((p >> 16) & 255u);
    float da = (float)(p >> 24);
    *d = (uint32_t)to_u8(sb + db * inv)
       | ((uint32_t)to_u8(sg + dg * inv) << 8)
       | ((uint32_t)to_u8(sr + dr * inv) << 16)
       | ((uint32_t)to_u8(sa + da * inv) << 24);
}

static inline void blend_col(uint32_t *d, Rgba c, float cov)
{
    float a = c.a * cov * 255.f;
    blend(d, c.r * a, c.g * a, c.b * a, a);
}

static void fill_span(uint32_t *row, int from, int to, Rgba c)
{
    if (c.a >= 1.f) {
        uint32_t solid = 0xFF000000u | ((uint32_t)to_u8(c.r * 255.f) << 16) |
                         ((uint32_t)to_u8(c.g * 255.f) << 8) | (uint32_t)to_u8(c.b * 255.f);
        for (int px = from; px < to; px++) row[px] = solid;
    } else if (c.a > 0.f) {
        for (int px = from; px < to; px++) blend_col(&row[px], c, 1.f);
    }
}

bool image_alloc(Image *img, int w, int h)
{
    img->px = (uint32_t *)calloc((size_t)w * (size_t)h, sizeof(uint32_t));
    if (!img->px) { img->w = img->h = 0; return false; }
    img->w = w;
    img->h = h;
    return true;
}

void image_free(Image *img)
{
    free(img->px);
    img->px = NULL;
    img->w = img->h = 0;
}

void mask_free(Mask *m)
{
    free(m->a);
    m->a = NULL;
    m->w = m->h = 0;
}


bool canvas_resize(Canvas *c, int w, int h)
{
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (c->px && c->w == w && c->h == h) return true;
    canvas_free(c);

    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    HDC screen = GetDC(NULL);
    c->dc = CreateCompatibleDC(screen);
    ReleaseDC(NULL, screen);
    if (!c->dc) return false;

    void *bits = NULL;
    c->bmp = CreateDIBSection(c->dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!c->bmp || !bits) {
        DeleteDC(c->dc);
        c->dc = NULL;
        return false;
    }
    c->old = SelectObject(c->dc, c->bmp);
    c->px = (uint32_t *)bits;
    c->w = w;
    c->h = h;
    return true;
}

void canvas_free(Canvas *c)
{
    if (c->dc) {
        if (c->old) SelectObject(c->dc, c->old);
        DeleteDC(c->dc);
    }
    if (c->bmp) DeleteObject(c->bmp);
    memset(c, 0, sizeof *c);
}

void canvas_clear(Canvas *c)
{
    GdiFlush();
    memset(c->px, 0, (size_t)c->w * (size_t)c->h * 4u);
}

void canvas_fill_rect(Canvas *c, float x, float y, float w, float h, Rgba col)
{
    int x0 = (int)floorf(x), y0 = (int)floorf(y);
    int x1 = (int)ceilf(x + w), y1 = (int)ceilf(y + h);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > c->w) x1 = c->w;
    if (y1 > c->h) y1 = c->h;
    for (int py = y0; py < y1; py++) {
        float cy = clampf(fminf(y + h, (float)py + 1.f) - fmaxf(y, (float)py), 0.f, 1.f);
        uint32_t *row = c->px + (size_t)py * (size_t)c->w;
        int full0 = x1, full1 = x1;
        if (cy >= 1.f) {
            full0 = (int)fmaxf((float)x0, ceilf(x));
            full1 = (int)fminf((float)x1, floorf(x + w));
        }
        for (int px = x0; px < x1; px++) {
            if (px == full0 && full1 > full0) {
                fill_span(row, full0, full1, col);
                px = full1 - 1;
                continue;
            }
            float cx = clampf(fminf(x + w, (float)px + 1.f) - fmaxf(x, (float)px), 0.f, 1.f);
            blend_col(&row[px], col, cx * cy);
        }
    }
}

float corner_length(float x, float y, bool smooth)
{
    float x2 = x * x, y2 = y * y;
    return smooth ? sqrtf(sqrtf(x2 * x2 + y2 * y2)) : sqrtf(x2 + y2);
}

static float sd_shape(float px, float py, float cx, float cy,
                      float hw, float hh, float r, bool smooth)
{
    float qx = fabsf(px - cx) - (hw - r);
    float qy = fabsf(py - cy) - (hh - r);
    float ox = qx > 0.f ? qx : 0.f;
    float oy = qy > 0.f ? qy : 0.f;
    float outside = (ox > 0.f || oy > 0.f) ? corner_length(ox, oy, smooth) : 0.f;
    float inside = fminf(fmaxf(qx, qy), 0.f);
    return outside + inside - r;
}

float sd_rrect(float px, float py, float cx, float cy,
               float hw, float hh, float r)
{
    return sd_shape(px, py, cx, cy, hw, hh, r, false);
}

void canvas_ring(Canvas *c, float cx, float cy, float radius, float stroke, float progress, Rgba track, Rgba fill)
{
    if (!c->px || radius <= 0.f || stroke <= 0.f) return;
    float half = stroke*.5f, edge = radius+half+1.f;
    int x0 = (int)fmaxf(0.f, floorf(cx-edge)), x1 = (int)fminf((float)c->w, ceilf(cx+edge));
    int y0 = (int)fmaxf(0.f, floorf(cy-edge)), y1 = (int)fminf((float)c->h, ceilf(cy+edge));
    const float tau = 6.2831853f;
    float end = clampf(progress, 0.f, 1.f)*tau;
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++) {
            float dx = (float)x+.5f-cx, dy = (float)y+.5f-cy;
            float coverage = clampf(half+.5f-fabsf(sqrtf(dx*dx+dy*dy)-radius), 0.f, 1.f);
            if (coverage <= 0.f) continue;
            bool filled = end >= tau;
            if (end > 0.f && !filled) {
                float theta = atan2f(dx, -dy);
                if (theta < 0.f) theta += tau;
                filled = theta <= end;
            }
            blend_col(&c->px[(size_t)y*c->w+x], filled ? fill : track, coverage);
        }
}

void canvas_rrect(Canvas *c, float x, float y, float w, float h, float r,
                  Rgba fill, Rgba border, float bw)
{
    if (w <= 0.f || h <= 0.f) return;
    r = fminf(r, fminf(w, h) * 0.5f);
    float cx = x + w * 0.5f, cy = y + h * 0.5f;
    float hw = w * 0.5f, hh = h * 0.5f;
    int x0 = (int)floorf(x) - 1, y0 = (int)floorf(y) - 1;
    int x1 = (int)ceilf(x + w) + 1, y1 = (int)ceilf(y + h) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > c->w) x1 = c->w;
    if (y1 > c->h) y1 = c->h;

    for (int py = y0; py < y1; py++) {
        uint32_t *row = c->px + (size_t)py * (size_t)c->w;
        float fy = (float)py + 0.5f, away = fabsf(fy - cy);
        float margin = away <= hh - r - 1.f ? bw + 1.f : away <= hh - bw - 1.f ? r + 1.f : -1.f;
        int full0 = x1, full1 = x1;
        if (margin >= 0.f) {
            full0 = (int)fmaxf((float)x0, ceilf(x + margin));
            full1 = (int)fminf((float)x1, floorf(x + w - margin));
        }
        for (int px = x0; px < x1; px++) {
            if (px == full0 && full1 > full0) {
                fill_span(row, full0, full1, fill);
                px = full1 - 1;
                continue;
            }
            float d = sd_shape((float)px + 0.5f, fy, cx, cy, hw, hh, r, c->smooth);
            float outer = clampf(0.5f - d, 0.f, 1.f);
            if (outer <= 0.f) continue;
            if (bw > 0.f) {
                float inner = clampf(0.5f - (d + bw), 0.f, 1.f);
                if (inner > 0.f) blend_col(&row[px], fill, inner);
                if (outer - inner > 0.f) blend_col(&row[px], border, outer - inner);
            } else {
                blend_col(&row[px], fill, outer);
            }
        }
    }
}

void canvas_rrect_shadow(Canvas *c, float x, float y, float w, float h, float r,
                         float blur, float offset_y, float alpha)
{
    if (w <= 0.f || h <= 0.f || blur <= 0.f) return;
    r = fminf(r, fminf(w, h) * 0.5f);
    float cx = x + w * 0.5f, cy = y + h * 0.5f;
    float hw = w * 0.5f, hh = h * 0.5f;
    int x0 = (int)floorf(x - blur) - 1, y0 = (int)floorf(y - blur + offset_y) - 1;
    int x1 = (int)ceilf(x + w + blur) + 1, y1 = (int)ceilf(y + h + blur + offset_y) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > c->w) x1 = c->w;
    if (y1 > c->h) y1 = c->h;

    for (int py = y0; py < y1; py++) {
        uint32_t *row = c->px + (size_t)py * (size_t)c->w;
        float fy = (float)py + 0.5f;
        int inner0 = x1, inner1 = x1;
        if (r >= 0.5f && fabsf(fy - cy) <= hh - r) {
            inner0 = (int)ceilf(cx - hw + 0.5f - 0.5f);
            inner1 = (int)floorf(cx + hw - 0.5f - 0.5f) + 1;
        }
        for (int px = x0; px < x1; px++) {
            if (px >= inner0 && px < inner1) {
                px = inner1 - 1;
                continue;
            }
            float fx = (float)px + 0.5f;
            float self = sd_shape(fx, fy, cx, cy, hw, hh, r, c->smooth);
            float outside = clampf(self + 0.5f, 0.f, 1.f);
            if (outside <= 0.f) continue;
            float d = sd_shape(fx, fy - offset_y, cx, cy, hw, hh, r, c->smooth);
            float t = clampf(1.f - d / blur, 0.f, 1.f);
            float a = alpha * t * t * outside * 255.f;
            if (a > 0.05f) blend(&row[px], 0.f, 0.f, 0.f, a);
        }
    }
}


typedef struct BlitScratch {
    float *tmp, *span_w;
    int *span_start, *span_count;
    size_t tmp_cap, span_cap, spanw_cap;
} BlitScratch;

static INIT_ONCE scratch_once = INIT_ONCE_STATIC_INIT;
static DWORD scratch_key = FLS_OUT_OF_INDEXES;

static void CALLBACK scratch_free(void *value)
{
    BlitScratch *s = value;
    if (!s) return;
    free(s->tmp);
    free(s->span_w);
    free(s->span_start);
    free(s->span_count);
    free(s);
}

static BOOL CALLBACK scratch_init(PINIT_ONCE once, PVOID param, PVOID *context)
{
    (void)once;
    (void)param;
    (void)context;
    scratch_key = FlsAlloc(scratch_free);
    return scratch_key != FLS_OUT_OF_INDEXES;
}

static BlitScratch *scratch_for_blit(void)
{
    if (!InitOnceExecuteOnce(&scratch_once, scratch_init, NULL, NULL)) return NULL;
    BlitScratch *s = FlsGetValue(scratch_key);
    if (s) return s;
    s = calloc(1, sizeof *s);
    if (s && !FlsSetValue(scratch_key, s)) {
        free(s);
        return NULL;
    }
    return s;
}

static bool reserve_f(float **p, size_t *cap, size_t need)
{
    if (*cap >= need) return true;
    size_t n = need + need / 2 + 64;
    float *q = (float *)realloc(*p, n * sizeof(float));
    if (!q) return false;
    *p = q;
    *cap = n;
    return true;
}

static bool reserve_spans(BlitScratch *scratch, size_t n, size_t wn)
{
    if (scratch->span_cap < n) {
        size_t m = n + n / 2 + 16;
        int *a = (int *)realloc(scratch->span_start, m * sizeof(int));
        if (!a) return false;
        scratch->span_start = a;
        int *b = (int *)realloc(scratch->span_count, m * sizeof(int));
        if (!b) return false;
        scratch->span_count = b;
        scratch->span_cap = m;
    }
    return reserve_f(&scratch->span_w, &scratch->spanw_cap, wn);
}

static int make_spans(int o0, int n, float start, float k, int srcn,
                      int *sstart, int *scount, float *w, int stride)
{
    int total = 0;
    float inv = 1.f / k;
    for (int i = 0; i < n; i++) {
        float a = ((float)(o0 + i) - start) * k;
        float b = a + k;
        if (a < 0.f) a = 0.f;
        if (b > (float)srcn) b = (float)srcn;
        float *wi = w + (size_t)i * (size_t)stride;
        if (b <= a) { sstart[i] = 0; scount[i] = 0; continue; }
        int s0 = (int)floorf(a);
        int s1 = (int)ceilf(b);
        if (s1 - s0 > stride) s1 = s0 + stride;
        sstart[i] = s0;
        scount[i] = s1 - s0;
        for (int s = s0; s < s1; s++) {
            float lo = fmaxf(a, (float)s), hi = fminf(b, (float)s + 1.f);
            wi[s - s0] = (hi - lo) * inv;
        }
        total += s1 - s0;
    }
    return total;
}

void blit_scaled(uint32_t *dst, int dw, int dh, const Image *src,
                 float x0, float y0, float size, float alpha, float bright)
{
    if (!src || !src->px || size < 0.25f || alpha <= 0.002f) return;
    float k = (float)src->w / size;

    int ox0 = (int)floorf(x0), ox1 = (int)ceilf(x0 + size);
    int oy0 = (int)floorf(y0), oy1 = (int)ceilf(y0 + (float)src->h / k);
    if (ox0 < 0) ox0 = 0;
    if (oy0 < 0) oy0 = 0;
    if (ox1 > dw) ox1 = dw;
    if (oy1 > dh) oy1 = dh;
    int ow = ox1 - ox0, oh = oy1 - oy0;
    if (ow <= 0 || oh <= 0) return;

    int stride = (int)ceilf(k) + 2;
    BlitScratch *scratch = scratch_for_blit();
    if (!scratch || !reserve_spans(scratch, (size_t)(ow + oh), (size_t)(ow + oh) * (size_t)stride))
        return;
    int *cs = scratch->span_start, *cc = scratch->span_count;
    int *rs = scratch->span_start + ow, *rc = scratch->span_count + ow;
    float *cw = scratch->span_w;
    float *rw = scratch->span_w + (size_t)ow * (size_t)stride;

    make_spans(ox0, ow, x0, k, src->w, cs, cc, cw, stride);
    make_spans(oy0, oh, y0, k, src->h, rs, rc, rw, stride);

    int smin = src->h, smax = 0;
    for (int i = 0; i < oh; i++) {
        if (!rc[i]) continue;
        if (rs[i] < smin) smin = rs[i];
        if (rs[i] + rc[i] > smax) smax = rs[i] + rc[i];
    }
    if (smax <= smin) return;
    int srows = smax - smin;

    if (!reserve_f(&scratch->tmp, &scratch->tmp_cap, (size_t)srows * (size_t)ow * 4u)) return;
    float *tmp = scratch->tmp;

    for (int sy = 0; sy < srows; sy++) {
        const uint32_t *srow = src->px + (size_t)(smin + sy) * (size_t)src->w;
        float *trow = tmp + (size_t)sy * (size_t)ow * 4u;
        for (int j = 0; j < ow; j++) {
            float b = 0, g = 0, r = 0, a = 0;
            const float *wj = cw + (size_t)j * (size_t)stride;
            const uint32_t *sp = srow + cs[j];
            for (int t = 0; t < cc[j]; t++) {
                uint32_t p = sp[t];
                float wt = wj[t];
                b += wt * (float)(p & 255u);
                g += wt * (float)((p >> 8) & 255u);
                r += wt * (float)((p >> 16) & 255u);
                a += wt * (float)(p >> 24);
            }
            trow[j * 4 + 0] = b;
            trow[j * 4 + 1] = g;
            trow[j * 4 + 2] = r;
            trow[j * 4 + 3] = a;
        }
    }

    float cm = alpha * bright;
    for (int i = 0; i < oh; i++) {
        if (!rc[i]) continue;
        uint32_t *drow = dst + (size_t)(oy0 + i) * (size_t)dw + ox0;
        const float *wi = rw + (size_t)i * (size_t)stride;
        for (int j = 0; j < ow; j++) {
            float b = 0, g = 0, r = 0, a = 0;
            for (int t = 0; t < rc[i]; t++) {
                const float *tp = tmp + ((size_t)(rs[i] + t - smin) * (size_t)ow + (size_t)j) * 4u;
                float wt = wi[t];
                b += wt * tp[0];
                g += wt * tp[1];
                r += wt * tp[2];
                a += wt * tp[3];
            }
            if (a > 0.01f) blend(&drow[j], r * cm, g * cm, b * cm, a * alpha);
        }
    }
}

static uint32_t add_ink(uint32_t out, uint32_t ink, uint32_t plain, float share)
{
    uint32_t mixed = 0;
    for (int shift = 24; shift >= 0; shift -= 8) {
        int value = (int)((out >> shift) & 255u) +
                    (int)((float)((int)((ink >> shift) & 255u) - (int)((plain >> shift) & 255u)) * share);
        int ceiling = shift == 24 ? 255 : (int)(mixed >> 24);
        value = value < 0 ? 0 : value > ceiling ? ceiling : value;
        mixed |= (uint32_t)value << shift;
    }
    return mixed;
}

static int page_slice(int at, float start, float extent, int source, float corner)
{
    float local = (float)at + 0.5f - start;
    if (local < 0.f || local >= extent) return -1;
    int from = (int)motion_slice(local, extent, (float)source, corner);
    return from < 0 ? 0 : from >= source ? source - 1 : from;
}

static uint32_t page_ink(uint32_t out, const CanvasPage *page, int x, int y, float part, float share)
{
    if (y < 0 || y >= page->h) return out;
    size_t row = (size_t)y * (size_t)page->w;
    if (x >= 0 && x < page->w && page->ink[row + (size_t)x] != page->plain[row + (size_t)x])
        out = add_ink(out, page->ink[row + (size_t)x], page->plain[row + (size_t)x], share * (1.f - part));
    if (part > 0.f && x > 0 && x <= page->w && page->ink[row + (size_t)x - 1] != page->plain[row + (size_t)x - 1])
        out = add_ink(out, page->ink[row + (size_t)x - 1], page->plain[row + (size_t)x - 1], share * part);
    return out;
}

bool canvas_pages(Canvas *into, int w, int h, const CanvasPage page[2], CanvasBox panel, float margin,
                  float radius, float blend)
{
    if (!canvas_resize(into, w, h)) return false;
    int *columns = malloc((size_t)w * 2u * sizeof *columns);
    if (!columns) return false;
    canvas_clear(into);
    GdiFlush();
    float left = panel.x - margin, top = panel.y - margin;
    float width = panel.w + 2.f * margin, height = panel.h + 2.f * margin, corner = margin + radius;
    for (int i = 0; i < 2; i++)
        for (int x = 0; x < w; x++) columns[i * w + x] = page_slice(x, left, width, page[i].w, corner);
    unsigned late = (unsigned)lroundf(256.f * fminf(1.f, fmaxf(0.f, blend))), early = 256u - late;
    float cx = panel.x + panel.w * 0.5f, cy = panel.y + panel.h * 0.5f;
    for (int y = 0; y < h; y++) {
        int rows[2] = { page_slice(y, top, height, page[0].h, corner), page_slice(y, top, height, page[1].h, corner) };
        if (rows[0] < 0 || rows[1] < 0) continue;
        const uint32_t *first = page[0].plain + (size_t)rows[0] * (size_t)page[0].w;
        const uint32_t *second = page[1].plain + (size_t)rows[1] * (size_t)page[1].w;
        uint32_t *to = into->px + (size_t)y * (size_t)w;
        for (int x = 0; x < w; x++) {
            if (columns[x] < 0 || columns[w + x] < 0) continue;
            uint32_t a = first[columns[x]], b = second[columns[w + x]];
            uint32_t low = (((a & 0xff00ffu) * early + (b & 0xff00ffu) * late) >> 8) & 0xff00ffu;
            uint32_t high = (((a >> 8) & 0xff00ffu) * early + ((b >> 8) & 0xff00ffu) * late) & 0xff00ff00u;
            uint32_t out = low | high;
            float cover = 0.5f - sd_rrect((float)x + 0.5f, (float)y + 0.5f, cx, cy, panel.w * 0.5f, panel.h * 0.5f, radius);
            if (cover > 0.f) for (int i = 0; i < 2; i++) {
                float share = page[i].share * fminf(1.f, cover);
                if (share <= 0.f) continue;
                float base = floorf(page[i].x);
                out = page_ink(out, &page[i], x - (int)base, y - page[i].y, page[i].x - base, share);
            }
            to[x] = out;
        }
    }
    free(columns);
    return true;
}

bool canvas_morph(Canvas *into, const Canvas *content, const Image *surface, CanvasBox panel,
                  float margin_x, float margin_y, float trim, float radius, float reveal)
{
    int w = content->w, h = content->h;
    if (!content->px || !surface->px || surface->w != w || surface->h != h || !canvas_resize(into, w, h))
        return false;
    canvas_clear(into);
    GdiFlush();
    float left = roundf(panel.x - margin_x), top = roundf(panel.y - margin_y);
    float width = roundf(panel.w + 2.f * margin_x), height = roundf(panel.h + 2.f * margin_y);
    float corner = fmaxf(margin_x, margin_y) + radius;
    float cx = panel.x + panel.w * 0.5f, cy = panel.y + panel.h * 0.5f;
    float round = fminf(radius, fminf(panel.w, panel.h) * 0.5f);
    int x0 = left > 0.f ? (int)left : 0, x1 = (int)fminf(left + width, (float)w);
    int y0 = top > 0.f ? (int)top : 0, y1 = (int)fminf(top + height, (float)h);
    for (int y = y0; y < y1; y++) {
        int sy = (int)motion_slice((float)y + 0.5f - top, height, (float)h, corner);
        const uint32_t *from = surface->px + (size_t)(sy < 0 ? 0 : sy >= h ? h - 1 : sy) * (size_t)w;
        for (int x = x0; x < x1; x++) {
            size_t at = (size_t)y * (size_t)w + (size_t)x;
            int sx = (int)motion_slice((float)x + 0.5f - left, width, (float)w - trim, corner);
            uint32_t out = from[sx < 0 ? 0 : sx >= w ? w - 1 : sx];
            uint32_t ink = content->px[at], plain = surface->px[at];
            if (ink != plain && reveal > 0.f) {
                float cover = 0.5f - sd_rrect((float)x + 0.5f, (float)y + 0.5f, cx, cy,
                                              panel.w * 0.5f, panel.h * 0.5f, round);
                float share = reveal * fminf(1.f, fmaxf(0.f, cover));
                out = add_ink(out, ink, plain, share);
            }
            into->px[at] = out;
        }
    }
    return true;
}

void canvas_fill_below(Canvas *c, float x, float y, float w, float h, float radius, float level, Rgba col)
{
    if (!c->px || w <= 0.f || h <= 0.f) return;
    int x0 = (int)fmaxf(0.f, floorf(x)), x1 = (int)fminf((float)c->w, ceilf(x + w));
    int y0 = (int)fmaxf(0.f, floorf(fmaxf(y, level - 1.f))), y1 = (int)fminf((float)c->h, ceilf(y + h));
    float cx = x + w * 0.5f, cy = y + h * 0.5f;
    for (int py = y0; py < y1; py++) {
        float below = fminf(1.f, fmaxf(0.f, (float)py + 0.5f - level));
        for (int px = x0; px < x1; px++) {
            float inside = 0.5f - sd_rrect((float)px + 0.5f, (float)py + 0.5f, cx, cy, w * 0.5f, h * 0.5f, radius);
            float cover = below * fminf(1.f, fmaxf(0.f, inside));
            if (cover > 0.f) blend_col(&c->px[(size_t)py * (size_t)c->w + (size_t)px], col, cover);
        }
    }
}

void canvas_image(Canvas *c, const Image *src, float x, float y, float size,
                  float alpha, float brightness)
{
    blit_scaled(c->px, c->w, c->h, src, x, y, size, alpha, brightness);
}

void canvas_present(Canvas *c, HWND hwnd, int x, int y)
{
    canvas_present_alpha(c, hwnd, x, y, 255);
}

bool canvas_present_alpha(Canvas *c, HWND hwnd, int x, int y, int alpha)
{
    if (!c->px) return false;
    GdiFlush();
    POINT dst = { x, y }, src = { 0, 0 };
    SIZE sz = { c->w, c->h };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, (BYTE)(alpha < 0 ? 0 : alpha > 255 ? 255 : alpha), AC_SRC_ALPHA };
    return UpdateLayeredWindow(hwnd, NULL, &dst, &sz, c->dc, &src, 0, &bf, ULW_ALPHA);
}

bool canvas_present_rect(Canvas *c, HWND hwnd, int x, int y, int alpha, const RECT *dirty)
{
    if (!c->px) return false;
    GdiFlush();
    POINT dst = { x, y }, src = { 0, 0 };
    SIZE sz = { c->w, c->h };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, (BYTE)(alpha < 0 ? 0 : alpha > 255 ? 255 : alpha), AC_SRC_ALPHA };
    UPDATELAYEREDWINDOWINFO info;
    memset(&info, 0, sizeof info);
    info.cbSize = sizeof info;
    info.pptDst = &dst;
    info.psize = &sz;
    info.hdcSrc = c->dc;
    info.pptSrc = &src;
    info.pblend = &bf;
    info.dwFlags = ULW_ALPHA;
    info.prcDirty = dirty;
    return UpdateLayeredWindowIndirect(hwnd, &info) ||
           UpdateLayeredWindow(hwnd, NULL, &dst, &sz, c->dc, &src, 0, &bf, ULW_ALPHA);
}

bool layered_pose(const Canvas *c, HWND hwnd, int x, int y, int alpha)
{
    if (!c || !c->dc) return false;
    POINT dst = { x, y }, src = { 0, 0 };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, (BYTE)alpha, AC_SRC_ALPHA };
    return UpdateLayeredWindow(hwnd, NULL, x == INT_MIN ? NULL : &dst, NULL,
                               c->dc, &src, 0, &bf, ULW_ALPHA) != FALSE;
}


static void box_h(const uint32_t *src, uint32_t *dst, int w, int h, int r)
{
    float inv = 1.f / (float)(2 * r + 1);
    for (int y = 0; y < h; y++) {
        const uint32_t *s = src + (size_t)y * (size_t)w;
        uint32_t *d = dst + (size_t)y * (size_t)w;
        float acc[4] = { 0, 0, 0, 0 };
        for (int i = -r; i <= r; i++) {
            uint32_t p = s[i < 0 ? 0 : (i >= w ? w - 1 : i)];
            for (int k = 0; k < 4; k++) acc[k] += (float)((p >> (8 * k)) & 255u);
        }
        for (int x = 0; x < w; x++) {
            uint32_t o = 0;
            for (int k = 0; k < 4; k++) o |= (uint32_t)to_u8(acc[k] * inv) << (8 * k);
            d[x] = o;
            int xa = x + r + 1, xr = x - r;
            uint32_t pa = s[xa >= w ? w - 1 : xa], pr = s[xr < 0 ? 0 : xr];
            for (int k = 0; k < 4; k++)
                acc[k] += (float)((pa >> (8 * k)) & 255u) - (float)((pr >> (8 * k)) & 255u);
        }
    }
}

static void transpose(const uint32_t *src, uint32_t *dst, int w, int h)
{
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            dst[(size_t)x * (size_t)h + (size_t)y] = src[(size_t)y * (size_t)w + (size_t)x];
}

void image_blur(Image *img, int r)
{
    if (!img->px || r < 1 || img->w < 2 || img->h < 2) return;
    size_t n = (size_t)img->w * (size_t)img->h;
    uint32_t *tmp = malloc(n * sizeof *tmp);
    if (!tmp) return;
    int rr = (int)((float)r * 0.58f + 0.5f);
    if (rr < 1) rr = 1;
    uint32_t *px = img->px;
    int w = img->w, h = img->h;
    box_h(px, tmp, w, h, rr);
    box_h(tmp, px, w, h, rr);
    box_h(px, tmp, w, h, rr);
    transpose(tmp, px, w, h);
    box_h(px, tmp, h, w, rr);
    box_h(tmp, px, h, w, rr);
    box_h(px, tmp, h, w, rr);
    transpose(tmp, px, h, w);
    free(tmp);
}


bool text_reads_rtl(const wchar_t *text)
{
    for (; *text; text++) {
        wchar_t ch = *text;
        if ((ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z')) return false;
        if (ch < 128) continue;
        WORD direction;
        if (!GetStringTypeW(CT_CTYPE2, text, 1, &direction)) continue;
        if (direction == C2_RIGHTTOLEFT) return true;
        if (direction == C2_LEFTTORIGHT) return false;
    }
    return false;
}

bool text_mask_fit(const wchar_t *text, const wchar_t *face, int px_height, int weight, int max_width, Mask *out)
{
    memset(out, 0, sizeof *out);
    if (!text || !*text || px_height <= 0) return false;
    const int sample = font_render_style(&px_height, &weight);
    face = font_face_for_text(face, text);
    if (!weight) weight = FW_MEDIUM;
    face = font_face_for_weight(face, &weight);
    HFONT font = CreateFontW(-px_height * sample, 0, 0, 0, weight, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                             ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS,
                             face ? face : L"Segoe UI");
    if (!font) return false;

    HDC screen = GetDC(NULL);
    HDC dc = CreateCompatibleDC(screen);
    ReleaseDC(NULL, screen);
    if (!dc) { DeleteObject(font); return false; }
    HGDIOBJ oldf = SelectObject(dc, font);

    RECT rc = { 0, 0, 4096 * sample, 256 * sample };
    UINT fmt = DT_SINGLELINE | DT_NOPREFIX | DT_LEFT | DT_TOP;
    bool rtl = text_reads_rtl(text);
    if (rtl) fmt |= DT_RTLREADING;
    DrawTextW(dc, text, -1, &rc, fmt | DT_CALCRECT);
    int mw = (rc.right - rc.left + sample - 1) / sample + 2;
    int mh = (rc.bottom - rc.top + sample - 1) / sample + 2;
    if (mw > 2000) mw = 2000;
    bool clipped = max_width > 0 && mw - 2 > max_width;
    if (clipped) mw = max_width + 2;
    int w = mw * sample, h = mh * sample;

    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *bits = NULL;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    bool ok = false;
    if (bmp && bits) {
        HGDIOBJ oldb = SelectObject(dc, bmp);
        memset(bits, 0, (size_t)w * (size_t)h * 4u);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(255, 255, 255));
        RECT dr = { sample, sample, w - sample, h - sample };
        if (clipped && rtl) fmt |= DT_RIGHT;
        DrawTextW(dc, text, -1, &dr, fmt | DT_END_ELLIPSIS);
        GdiFlush();
        out->a = (uint8_t *)malloc((size_t)mw * (size_t)mh);
        if (out->a) {
            const uint32_t *pixels = (const uint32_t *)bits;
            const unsigned denom = 3u * (unsigned)(sample * sample);
            uint8_t ink[256];
            for (int i = 0; i < 256; i++)
                ink[i] = px_height <= 16 && sample > 1 ? (uint8_t)lroundf(255.f * powf((float)i / 255.f, 0.8f)) : (uint8_t)i;
            for (int y = 0; y < mh; y++) for (int x = 0; x < mw; x++) {
                unsigned total = 0;
                for (int dy = 0; dy < sample; dy++) for (int dx = 0; dx < sample; dx++) {
                    uint32_t v = pixels[(y * sample + dy) * w + x * sample + dx];
                    total += ((v >> 16) & 255u) + ((v >> 8) & 255u) + (v & 255u);
                }
                out->a[y * mw + x] = ink[(total + denom / 2) / denom];
            }
            out->w = mw;
            out->h = mh;
            ok = true;
        }
        SelectObject(dc, oldb);
        DeleteObject(bmp);
    }
    SelectObject(dc, oldf);
    DeleteObject(font);
    DeleteDC(dc);
    return ok;
}

bool text_mask(const wchar_t *text, const wchar_t *face, int px_height, int weight, Mask *out)
{
    return text_mask_fit(text, face, px_height, weight, 0, out);
}

void canvas_mask_hclip(Canvas *c, const Mask *m, float x, int y, int left, int right,
                       float fade_left, float fade_right, Rgba col)
{
    if (!m || !m->a) return;
    if (left < 0) left = 0;
    if (right > c->w) right = c->w;
    int base = (int)floorf(x);
    float part = x - (float)base;
    int first = left > base ? left - base : 0;
    int reach = m->w + (part > 0.f);
    int end = right - base < reach ? right - base : reach;
    if (first >= end) return;
    for (int j = 0; j < m->h; j++) {
        int py = y + j;
        if (py < 0 || py >= c->h) continue;
        uint32_t *row = c->px + (size_t)py * (size_t)c->w;
        const uint8_t *mr = m->a + (size_t)j * (size_t)m->w;
        for (int i = first; i < end; i++) {
            float cover = (i < m->w ? (float)mr[i] * (1.f - part) : 0.f) + (i > 0 ? (float)mr[i - 1] * part : 0.f);
            if (cover <= 0.f) continue;
            float px = (float)(base + i) + 0.5f;
            if (fade_left > 0.f) cover *= fminf(1.f, (px - (float)left) / fade_left);
            if (fade_right > 0.f) cover *= fminf(1.f, ((float)right - px) / fade_right);
            blend_col(&row[base + i], col, cover * (1.f / 255.f));
        }
    }
}

void canvas_mask(Canvas *c, const Mask *m, int x, int y, Rgba col)
{
    canvas_mask_hclip(c, m, (float)x, y, 0, c->w, 0.f, 0.f, col);
}

static float mask_at(const Mask *m, int x, int y)
{
    return x >= 0 && y >= 0 && x < m->w && y < m->h ? (float)m->a[(size_t)y * (size_t)m->w + (size_t)x] : 0.f;
}

void canvas_mask_centered(Canvas *c, const Mask *m, float cx, float cy, Rgba col)
{
    if (!m || !m->a) return;
    float ox = cx - (float)m->w * 0.5f;
    float oy = cy - (float)m->h * 0.5f;
    int bx = (int)floorf(ox), by = (int)floorf(oy);
    float fx = ox - (float)bx, fy = oy - (float)by;
    if (fx == 0.f && fy == 0.f) {
        canvas_mask(c, m, bx, by, col);
        return;
    }
    int mw = m->w + (fx > 0.f), mh = m->h + (fy > 0.f);
    float ix = 1.f - fx, iy = 1.f - fy;
    for (int j = 0; j < mh; j++) {
        int py = by + j;
        if (py < 0 || py >= c->h) continue;
        uint32_t *row = c->px + (size_t)py * (size_t)c->w;
        for (int i = 0; i < mw; i++) {
            int px = bx + i;
            if (px < 0 || px >= c->w) continue;
            float cover = mask_at(m, i, j) * ix * iy +
                          mask_at(m, i - 1, j) * fx * iy +
                          mask_at(m, i, j - 1) * ix * fy +
                          mask_at(m, i - 1, j - 1) * fx * fy;
            if (cover > 0.f) blend_col(&row[px], col, cover * (1.f / 255.f));
        }
    }
}

void canvas_mask_swung(Canvas *c, const Mask *m, int x, int y, float angle, Rgba col)
{
    if (!m || !m->a) return;
    float turn_x = cosf(angle), turn_y = sinf(angle), pivot = (float)m->w * 0.5f;
    int margin = (int)ceilf((float)m->h * fabsf(turn_y)) + 1;
    for (int j = -margin; j < m->h + margin; j++) {
        int py = y + j;
        if (py < 0 || py >= c->h) continue;
        uint32_t *row = c->px + (size_t)py * (size_t)c->w;
        for (int i = -margin; i < m->w + margin; i++) {
            int px = x + i;
            if (px < 0 || px >= c->w) continue;
            float dx = (float)i + 0.5f - pivot, dy = (float)j + 0.5f;
            float u = dx * turn_x + dy * turn_y + pivot - 0.5f, v = dy * turn_x - dx * turn_y - 0.5f;
            int left = (int)floorf(u), top = (int)floorf(v);
            float fx = u - (float)left, fy = v - (float)top;
            float cover = lerpf(lerpf(mask_at(m, left, top), mask_at(m, left + 1, top), fx),
                                lerpf(mask_at(m, left, top + 1), mask_at(m, left + 1, top + 1), fx), fy);
            if (cover > 0.5f) blend_col(&row[px], col, cover * (1.f / 255.f));
        }
    }
}
