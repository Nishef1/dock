/*
 * glass.c - see glass.h.
 */
#include "glass.h"
#include <dwmapi.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

void glass_free(Glass *g)
{
    image_free(&g->src);
    if (g->dc) DeleteDC(g->dc);
    if (g->bmp) DeleteObject(g->bmp);
    memset(g, 0, sizeof *g);
}

static bool ensure_dib(Glass *g, int w, int h)
{
    if (g->bmp && g->bw == w && g->bh == h) return true;
    if (g->bmp) DeleteObject(g->bmp);
    g->bmp = NULL;
    if (!g->dc) {
        HDC screen = GetDC(NULL);
        g->dc = CreateCompatibleDC(screen);
        ReleaseDC(NULL, screen);
        if (!g->dc) return false;
    }
    BITMAPINFO bi;
    memset(&bi, 0, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    g->bmp = CreateDIBSection(g->dc, &bi, DIB_RGB_COLORS, &g->bits, NULL, 0);
    if (!g->bmp) return false;
    SelectObject(g->dc, g->bmp);
    g->bw = w;
    g->bh = h;
    return true;
}

typedef BOOL (WINAPI *SetAffinityFn)(HWND, DWORD);

bool glass_capture(Glass *g, RECT rc, int blur_px, const HWND *exclude, int nexclude)
{
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0 || !ensure_dib(g, w, h)) return false;

    /* Leave our own windows out of the picture. WDA_EXCLUDEFROMCAPTURE
       (Windows 10 2004+) is set only for the length of the copy, so screenshots
       the user takes still show the dock. */
    static SetAffinityFn set_affinity;
    static bool tried;
    if (!tried) {
        tried = true;
        set_affinity = (SetAffinityFn)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),
                                                             "SetWindowDisplayAffinity");
    }
    bool excluded = false;
    int visible = 0;
    for (int i = 0; i < nexclude; i++) {
        if (!exclude[i] || !IsWindowVisible(exclude[i])) continue;
        visible++;
        if (set_affinity && set_affinity(exclude[i], 0x11 /* WDA_EXCLUDEFROMCAPTURE */)) excluded = true;
    }
    if (excluded) DwmFlush();

    g->clean = excluded || visible == 0;
    HDC screen = GetDC(NULL);
    BOOL ok = BitBlt(g->dc, 0, 0, w, h, screen, rc.left, rc.top, SRCCOPY);   /* no CAPTUREBLT */
    ReleaseDC(NULL, screen);
    for (int i = 0; excluded && i < nexclude; i++)
        if (exclude[i]) set_affinity(exclude[i], 0 /* WDA_NONE */);
    if (!ok) return false;
    GdiFlush();

    uint32_t *px = (uint32_t *)g->bits;
    size_t n = (size_t)w * (size_t)h;
    uint32_t sum = 2166136261u;
    for (size_t i = 0; i < n; i += 13) sum = (sum ^ (px[i] & 0xFFFFFFu)) * 16777619u;
    bool same = g->src.px && g->src.w == w && g->src.h == h && sum == g->sum &&
                blur_px == g->blur && EqualRect(&rc, &g->rc);
    g->when = GetTickCount64();
    if (same) return false;

    if (g->src.w != w || g->src.h != h) {
        image_free(&g->src);
        if (!image_alloc(&g->src, w, h)) return false;
    }
    for (size_t i = 0; i < n; i++) g->src.px[i] = px[i] | 0xFF000000u;
    image_blur(&g->src, blur_px);
    g->sum = sum;
    g->blur = blur_px;
    g->rc = rc;
    return true;
}

/* bilinear sample of one channel set from the blurred capture */
static inline void sample(const Image *im, float x, float y, float *r, float *gr, float *b)
{
    x -= 0.5f;
    y -= 0.5f;
    if (x < 0.f) x = 0.f;
    if (y < 0.f) y = 0.f;
    float mx = (float)(im->w - 1), my = (float)(im->h - 1);
    if (x > mx) x = mx;
    if (y > my) y = my;
    int x0 = (int)x, y0 = (int)y;
    int x1 = x0 + 1 < im->w ? x0 + 1 : x0, y1 = y0 + 1 < im->h ? y0 + 1 : y0;
    float fx = x - (float)x0, fy = y - (float)y0;
    uint32_t p00 = im->px[(size_t)y0 * (size_t)im->w + (size_t)x0];
    uint32_t p10 = im->px[(size_t)y0 * (size_t)im->w + (size_t)x1];
    uint32_t p01 = im->px[(size_t)y1 * (size_t)im->w + (size_t)x0];
    uint32_t p11 = im->px[(size_t)y1 * (size_t)im->w + (size_t)x1];
    float w00 = (1 - fx) * (1 - fy), w10 = fx * (1 - fy), w01 = (1 - fx) * fy, w11 = fx * fy;
#define CH(p, s) ((float)(((p) >> (s)) & 255u))
    *r  = (w00 * CH(p00, 16) + w10 * CH(p10, 16) + w01 * CH(p01, 16) + w11 * CH(p11, 16)) * (1.f / 255.f);
    *gr = (w00 * CH(p00, 8)  + w10 * CH(p10, 8)  + w01 * CH(p01, 8)  + w11 * CH(p11, 8))  * (1.f / 255.f);
    *b  = (w00 * CH(p00, 0)  + w10 * CH(p10, 0)  + w01 * CH(p01, 0)  + w11 * CH(p11, 0))  * (1.f / 255.f);
#undef CH
}

static inline uint8_t u8(float v)
{
    v *= 255.f;
    return v <= 0.f ? 0 : (v >= 255.f ? 255 : (uint8_t)(v + 0.5f));
}

void glass_rrect(Canvas *c, const Glass *g, int ox, int oy,
                 float x, float y, float w, float h, float r, const GlassParams *p)
{
    if (w <= 1.f || h <= 1.f || !g->src.px) return;
    r = fminf(r, fminf(w, h) * 0.5f);
    float cx = x + w * 0.5f, cy = y + h * 0.5f, hw = w * 0.5f, hh = h * 0.5f;
    int x0 = (int)floorf(x) - 1, y0 = (int)floorf(y) - 1;
    int x1 = (int)ceilf(x + w) + 1, y1 = (int)ceilf(y + h) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > c->w) x1 = c->w;
    if (y1 > c->h) y1 = c->h;

    /* canvas -> capture coordinates */
    float sx0 = (float)(ox - g->rc.left), sy0 = (float)(oy - g->rc.top);

    float bevel = fmaxf(4.f * p->scale, fminf(r * 1.15f, hh));
    float rim = fmaxf(1.f, 1.35f * p->scale);
    const float lx = -0.42f, ly = -0.91f;            /* light from the top, a little left */
    float tr, tg, tb;                                 /* tint colour */
    if (p->dark) { tr = 0.09f; tg = 0.09f; tb = 0.11f; }
    else         { tr = 1.f;   tg = 1.f;   tb = 1.f; }
    float tint = clampf(p->tint, 0.f, 1.f);

    for (int py = y0; py < y1; py++) {
        uint32_t *row = c->px + (size_t)py * (size_t)c->w;
        float fy = (float)py + 0.5f;
        for (int px = x0; px < x1; px++) {
            float fx = (float)px + 0.5f;
            float d = sd_rrect(fx, fy, cx, cy, hw, hh, r);
            float cov = clampf(0.5f - d, 0.f, 1.f);
            if (cov <= 0.f) continue;
            float t = -d;                                 /* depth inside the edge */

            /* outward normal of the rounded rectangle */
            float dx = fx - cx, dy = fy - cy;
            float qx = fabsf(dx) - (hw - r), qy = fabsf(dy) - (hh - r);
            float nx, ny;
            if (qx > 0.f && qy > 0.f) {
                float l = sqrtf(qx * qx + qy * qy);
                nx = qx / l;
                ny = qy / l;
            } else if (qx > qy) {
                nx = 1.f; ny = 0.f;
            } else {
                nx = 0.f; ny = 1.f;
            }
            if (dx < 0.f) nx = -nx;
            if (dy < 0.f) ny = -ny;

            float cr, cg, cb;
            float k = t < bevel ? 1.f - clampf(t, 0.f, bevel) / bevel : 0.f;
            float sx = fx + sx0, sy = fy + sy0;
            if (k > 0.f && p->refraction > 0.f) {
                /* the bevel works like a lens: it pulls in what lies just past the edge,
                   red bends a little more than blue */
                float disp = p->refraction * k * k * (3.f - 2.f * k) ;
                float tmp1, tmp2;
                sample(&g->src, sx + nx * disp * 1.10f, sy + ny * disp * 1.10f, &cr, &tmp1, &tmp2);
                sample(&g->src, sx + nx * disp, sy + ny * disp, &tmp1, &cg, &tmp2);
                sample(&g->src, sx + nx * disp * 0.90f, sy + ny * disp * 0.90f, &tmp1, &tmp2, &cb);
            } else {
                sample(&g->src, sx, sy, &cr, &cg, &cb);
            }

            /* vibrancy */
            float l = 0.2126f * cr + 0.7152f * cg + 0.0722f * cb;
            cr = clampf(l + (cr - l) * p->saturation, 0.f, 1.f);
            cg = clampf(l + (cg - l) * p->saturation, 0.f, 1.f);
            cb = clampf(l + (cb - l) * p->saturation, 0.f, 1.f);

            /* tint, a touch stronger along the bevel so the edge reads as thick glass */
            float tt = clampf(tint + k * k * 0.10f * (p->dark ? 0.5f : 1.f), 0.f, 1.f);
            cr += (tr - cr) * tt;
            cg += (tg - cg) * tt;
            cb += (tb - cb) * tt;

            /* specular: a crisp rim lit from above plus a softer one on the far side */
            float rimk = clampf(1.f - t / rim, 0.f, 1.f);
            float facing = nx * lx + ny * ly;
            float spec = 0.f;
            if (rimk > 0.f) {
                float f1 = facing > 0.f ? facing : 0.f;
                float f2 = facing < 0.f ? -facing : 0.f;
                spec += rimk * (0.20f + 0.80f * f1 * f1 + 0.40f * f2 * f2);
            }
            if (k > 0.f && facing > 0.f) spec += 0.16f * k * k * facing;   /* glow inside the lit bevel */
            spec *= p->highlight;
            if (spec > 0.f) {
                spec = clampf(spec, 0.f, 1.f);
                cr += (1.f - cr) * spec;
                cg += (1.f - cg) * spec;
                cb += (1.f - cb) * spec;
            }

            /* composite the opaque glass with its edge coverage */
            uint32_t dp = row[px];
            float inv = 1.f - cov;
            float db = (float)(dp & 255u) / 255.f, dg = (float)((dp >> 8) & 255u) / 255.f;
            float dr = (float)((dp >> 16) & 255u) / 255.f, da = (float)(dp >> 24) / 255.f;
            row[px] = (uint32_t)u8(cb * cov + db * inv)
                    | ((uint32_t)u8(cg * cov + dg * inv) << 8)
                    | ((uint32_t)u8(cr * cov + dr * inv) << 16)
                    | ((uint32_t)u8(cov + da * inv) << 24);
        }
    }
}
