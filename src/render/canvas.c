/*
 * canvas.c - a tiny software rasteriser for the dock and the menu bar.
 *
 * Everything is drawn into a 32-bit premultiplied BGRA buffer that is handed
 * to UpdateLayeredWindow, so the dock gets true per-pixel alpha with no GPU
 * context, no GDI+ and no Direct2D to initialise. The canvas is only a few
 * hundred thousand pixels, so a full redraw costs well under a millisecond.
 *
 *   - rounded rectangles and circles use a signed distance field, which gives
 *     clean anti-aliased edges at any size and fractional position;
 *   - icons are resampled with an exact area (box) filter from the nearest
 *     mip level, at sub-pixel positions, so magnification never shimmers.
 */
#include "canvas.h"
#include "font.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>

/* ---------- pixels ---------- */

static inline uint8_t to_u8(float v)
{
    if (v <= 0.f) return 0;
    if (v >= 255.f) return 255;
    return (uint8_t)(v + 0.5f);
}

/* src-over with a premultiplied source given as floats in 0..255 */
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

/* ---------- images ---------- */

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

/* ---------- canvas ---------- */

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
    bi.bmiHeader.biHeight = -h;            /* top-down */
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
        for (int px = x0; px < x1; px++) {
            float cx = clampf(fminf(x + w, (float)px + 1.f) - fmaxf(x, (float)px), 0.f, 1.f);
            blend_col(&c->px[py * c->w + px], col, cx * cy);
        }
    }
}

/* signed distance from point to a rounded box centred at (cx, cy) */
float sd_rrect(float px, float py, float cx, float cy,
                             float hw, float hh, float r)
{
    float qx = fabsf(px - cx) - (hw - r);
    float qy = fabsf(py - cy) - (hh - r);
    float ox = qx > 0.f ? qx : 0.f;
    float oy = qy > 0.f ? qy : 0.f;
    float outside = (ox > 0.f || oy > 0.f) ? sqrtf(ox * ox + oy * oy) : 0.f;
    float inside = fminf(fmaxf(qx, qy), 0.f);
    return outside + inside - r;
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
        float fy = (float)py + 0.5f;
        for (int px = x0; px < x1; px++) {
            float d = sd_rrect((float)px + 0.5f, fy, cx, cy, hw, hh, r);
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

/* soft shadow drawn only outside the shape, so it never darkens the glass */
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
        for (int px = x0; px < x1; px++) {
            float fx = (float)px + 0.5f;
            float self = sd_rrect(fx, fy, cx, cy, hw, hh, r);
            float outside = clampf(self + 0.5f, 0.f, 1.f);
            if (outside <= 0.f) continue;
            float d = sd_rrect(fx, fy - offset_y, cx, cy, hw, hh, r);
            float t = clampf(1.f - d / blur, 0.f, 1.f);
            float a = alpha * t * t * outside * 255.f;
            if (a > 0.05f) blend(&row[px], 0.f, 0.f, 0.f, a);
        }
    }
}

/* ---------- area resampling ---------- */

/* Scratch memory reused across frames: no allocation once warmed up. */
static float *g_tmp;
static size_t g_tmp_cap;
static int   *g_span_start, *g_span_count;
static float *g_span_w;
static size_t g_span_cap, g_spanw_cap;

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

static bool reserve_spans(size_t n, size_t wn)
{
    if (g_span_cap < n) {
        size_t m = n + n / 2 + 16;
        int *a = (int *)realloc(g_span_start, m * sizeof(int));
        if (!a) return false;
        g_span_start = a;
        int *b = (int *)realloc(g_span_count, m * sizeof(int));
        if (!b) return false;
        g_span_count = b;
        g_span_cap = m;
    }
    return reserve_f(&g_span_w, &g_spanw_cap, wn);
}

/*
 * For output cells o0..o0+n-1 compute which source cells they cover and with
 * what weight. Weights are normalised so a fully covered cell sums to 1; the
 * partly covered border cells naturally come out lighter, which is exactly
 * the anti-aliasing we want at fractional positions.
 */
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
    float k = (float)src->w / size;            /* source px per output px */

    int ox0 = (int)floorf(x0), ox1 = (int)ceilf(x0 + size);
    int oy0 = (int)floorf(y0), oy1 = (int)ceilf(y0 + size);
    if (ox0 < 0) ox0 = 0;
    if (oy0 < 0) oy0 = 0;
    if (ox1 > dw) ox1 = dw;
    if (oy1 > dh) oy1 = dh;
    int ow = ox1 - ox0, oh = oy1 - oy0;
    if (ow <= 0 || oh <= 0) return;

    int stride = (int)ceilf(k) + 2;
    if (!reserve_spans((size_t)(ow + oh), (size_t)(ow + oh) * (size_t)stride)) return;
    int *cs = g_span_start, *cc = g_span_count;
    int *rs = g_span_start + ow, *rc = g_span_count + ow;
    float *cw = g_span_w;
    float *rw = g_span_w + (size_t)ow * (size_t)stride;

    make_spans(ox0, ow, x0, k, src->w, cs, cc, cw, stride);
    make_spans(oy0, oh, y0, k, src->h, rs, rc, rw, stride);

    /* rows of the source that the output touches */
    int smin = src->h, smax = 0;
    for (int i = 0; i < oh; i++) {
        if (!rc[i]) continue;
        if (rs[i] < smin) smin = rs[i];
        if (rs[i] + rc[i] > smax) smax = rs[i] + rc[i];
    }
    if (smax <= smin) return;
    int srows = smax - smin;

    if (!reserve_f(&g_tmp, &g_tmp_cap, (size_t)srows * (size_t)ow * 4u)) return;
    float *tmp = g_tmp;

    /* horizontal pass: source rows -> output columns */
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

    /* vertical pass + composite */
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

void canvas_image(Canvas *c, const Image *src, float x, float y, float size,
                  float alpha, float brightness)
{
    blit_scaled(c->px, c->w, c->h, src, x, y, size, alpha, brightness);
}

void canvas_present(Canvas *c, HWND hwnd, int x, int y)
{
    canvas_present_alpha(c, hwnd, x, y, 255);
}

void canvas_present_alpha(Canvas *c, HWND hwnd, int x, int y, int alpha)
{
    if (!c->px) return;
    GdiFlush();
    POINT dst = { x, y }, src = { 0, 0 };
    SIZE sz = { c->w, c->h };
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, (BYTE)(alpha < 0 ? 0 : alpha > 255 ? 255 : alpha), AC_SRC_ALPHA };
    UpdateLayeredWindow(hwnd, NULL, &dst, &sz, c->dc, &src, 0, &bf, ULW_ALPHA);
}

void canvas_present_rect(Canvas *c, HWND hwnd, int x, int y, int alpha, const RECT *dirty)
{
    if (!c->px) return;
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
    if (!UpdateLayeredWindowIndirect(hwnd, &info))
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

/* ---------- blur ---------- */

/* one horizontal box-blur pass over premultiplied rows, src -> dst (may not alias) */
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
    uint32_t *a = (uint32_t *)malloc(n * 4u), *b = (uint32_t *)malloc(n * 4u);
    if (!a || !b) { free(a); free(b); return; }
    /* three box passes approximate a gaussian; each pass radius ~ r/sqrt(3) */
    int rr = (int)((float)r * 0.58f + 0.5f);
    if (rr < 1) rr = 1;
    memcpy(a, img->px, n * 4u);
    box_h(a, b, img->w, img->h, rr); box_h(b, a, img->w, img->h, rr); box_h(a, b, img->w, img->h, rr);
    transpose(b, a, img->w, img->h);
    box_h(a, b, img->h, img->w, rr); box_h(b, a, img->h, img->w, rr); box_h(a, b, img->h, img->w, rr);
    transpose(b, img->px, img->h, img->w);
    free(a);
    free(b);
}

/* ---------- text ---------- */

/* Does the string hold Arabic-script characters? stb_truetype cannot shape them
   (no contextual forms, no RTL runs), so such text goes to GDI - and to the
   bundled Vazirmatn, which font.c registers privately for this process. */
static bool has_arabic(const wchar_t *text)
{
    for (const wchar_t *p = text; *p; p++) {
        uint32_t c = (uint32_t)*p;
        if ((c >= 0x0600 && c <= 0x06FF) ||  /* Arabic */
            (c >= 0x0750 && c <= 0x077F) ||  /* Arabic Supplement */
            (c >= 0x0870 && c <= 0x08FF) ||  /* Arabic Extended-A and -B */
            (c >= 0xFB50 && c <= 0xFDFF) ||  /* Presentation Forms-A */
            (c >= 0xFE70 && c <= 0xFEFF))    /* Presentation Forms-B */
            return true;
    }
    return false;
}

/*
 * Text is rendered once by GDI (white on black, grey-scale anti-aliasing)
 * into a scratch DIB; the brightness becomes a coverage mask that we tint and
 * composite ourselves, because GDI cannot write alpha into a layered surface.
 * DrawTextW handles complex and right-to-left scripts such as Persian.
 */
bool text_mask(const wchar_t *text, const wchar_t *face, int px_height, int weight, Mask *out)
{
    memset(out, 0, sizeof *out);
    if (!text || !*text) return false;
    if (font_is_builtin(face)) {
        if (has_arabic(text)) {
            /* shaped Arabic: the bundled Vazirmatn through GDI, Segoe UI if
               that could not be registered */
            face = font_persian();
            if (!face) face = L"Segoe UI";
        } else {
            /* the bundled Inter, drawn the macOS way; GDI only for what it lacks */
            if (font_mask(text, px_height, weight, out)) return true;
            face = L"Segoe UI";
        }
    }

    HFONT font = CreateFontW(-px_height, 0, 0, 0, weight ? weight : FW_MEDIUM, FALSE, FALSE, FALSE,
                             DEFAULT_CHARSET, OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS,
                             ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS,
                             face ? face : L"Segoe UI");
    if (!font) return false;

    HDC screen = GetDC(NULL);
    HDC dc = CreateCompatibleDC(screen);
    ReleaseDC(NULL, screen);
    HGDIOBJ oldf = SelectObject(dc, font);

    RECT rc = { 0, 0, 4096, 256 };
    UINT fmt = DT_SINGLELINE | DT_NOPREFIX | DT_LEFT | DT_TOP;
    DrawTextW(dc, text, -1, &rc, fmt | DT_CALCRECT);
    int w = rc.right - rc.left + 2, h = rc.bottom - rc.top + 2;
    if (w > 2000) w = 2000;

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
        RECT dr = { 1, 1, w - 1, h - 1 };
        DrawTextW(dc, text, -1, &dr, fmt | DT_END_ELLIPSIS);
        GdiFlush();
        out->a = (uint8_t *)malloc((size_t)w * (size_t)h);
        if (out->a) {
            /* GDI's grey coverage looks thin next to macOS text; a mild gamma
               curve gives strokes their proper weight */
            static uint8_t lut[256];
            if (!lut[255])
                for (int k = 0; k < 256; k++) lut[k] = (uint8_t)lroundf(powf((float)k / 255.f, 0.78f) * 255.f);
            const uint32_t *p = (const uint32_t *)bits;
            for (int i = 0; i < w * h; i++) {
                uint32_t v = p[i];
                unsigned r = (v >> 16) & 255u, g = (v >> 8) & 255u, b = v & 255u;
                unsigned m = r > g ? r : g;
                out->a[i] = lut[m > b ? m : b];
            }
            out->w = w;
            out->h = h;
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

void canvas_mask(Canvas *c, const Mask *m, int x, int y, Rgba col)
{
    if (!m || !m->a) return;
    for (int j = 0; j < m->h; j++) {
        int py = y + j;
        if (py < 0 || py >= c->h) continue;
        uint32_t *row = c->px + (size_t)py * (size_t)c->w;
        const uint8_t *mr = m->a + (size_t)j * (size_t)m->w;
        for (int i = 0; i < m->w; i++) {
            int px = x + i;
            if (px < 0 || px >= c->w || !mr[i]) continue;
            blend_col(&row[px], col, (float)mr[i] * (1.f / 255.f));
        }
    }
}
