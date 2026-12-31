#include "glass.h"
#include "glass_geometry.h"
#include "core/platform.h"
#include <dwmapi.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define GLASS_TOLERANCE 3

void glass_free(Glass *g)
{
    image_free(&g->src);
    if (g->dc) DeleteDC(g->dc);
    if (g->bmp) DeleteObject(g->bmp);
    memset(g, 0, sizeof *g);
}

UINT glass_period_for(const Glass *g, UINT base)
{
    if (!g || g->still < 4u) return base;
    UINT rest = g->still < 40u ? 1u : g->still < 80u ? 2u : 3u;
    UINT slow = base * 4u * rest;
    if (slow > 2000u * rest) slow = 2000u * rest;
    return slow > base ? slow : base;
}

bool glass_due(const Glass *g, UINT base, ULONGLONG now)
{
    if (!g || !g->when) return true;
    UINT period = glass_period_for(g, base);
    return now - g->when + 16u >= period;
}

static bool looks_same(const Image *shown, const Image *next)
{
    if (!shown->px || shown->w != next->w || shown->h != next->h) return false;
    size_t n = (size_t)shown->w * (size_t)shown->h;
    for (size_t i = 0; i < n; i += 5)
        for (unsigned shift = 0; shift < 24; shift += 8)
            if (abs((int)((shown->px[i] >> shift) & 255u) - (int)((next->px[i] >> shift) & 255u)) > GLASS_TOLERANCE)
                return false;
    return true;
}

static bool ensure_dib(Glass *g, int w, int h)
{
    if (g->bmp && g->bw == w && g->bh == h) return true;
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
    void *bits;
    HBITMAP next = CreateDIBSection(g->dc, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    if (!next) return false;
    HGDIOBJ prev = SelectObject(g->dc, next);
    if (!prev || prev == HGDI_ERROR) { DeleteObject(next); return false; }
    if (g->bmp) DeleteObject(g->bmp);
    g->bmp = next;
    g->bits = bits;
    g->bw = w;
    g->bh = h;
    return true;
}

typedef BOOL (WINAPI *SetAffinityFn)(HWND, DWORD);

bool glass_capture_reduced(Glass *g, RECT rc, int blur_px, const HWND *exclude, int nexclude, int divisor)
{
    uint64_t capture_started = trace_time_us();
    int full_w = rc.right - rc.left, full_h = rc.bottom - rc.top;
    if (divisor < 1) divisor = 1;
    int w = (full_w + divisor - 1) / divisor, h = (full_h + divisor - 1) / divisor;
    blur_px = (blur_px + divisor / 2) / divisor;
    g->when = GetTickCount64();
    if (w <= 0 || h <= 0 || !ensure_dib(g, w, h)) {
        g->clean = false;
        return false;
    }

    static SetAffinityFn set_affinity;
    static bool tried;
    if (!tried) {
        tried = true;
        set_affinity = (SetAffinityFn)(void *)GetProcAddress(GetModuleHandleW(L"user32.dll"),
                                                             "SetWindowDisplayAffinity");
    }
    HWND changed[16];
    DWORD prior[16];
    int changed_count = 0;
    bool clean = true;
    for (int i = 0; i < nexclude; i++) {
        HWND h = exclude[i];
        RECT bounds, overlap;
        if (!h || !IsWindowVisible(h) || !GetWindowRect(h, &bounds) || !IntersectRect(&overlap, &bounds, &rc)) continue;
        DWORD old;
        if (!GetWindowDisplayAffinity(h, &old)) { clean = false; continue; }
        if (old == 0x11) continue;
        if (changed_count == (int)ARRAYSIZE(changed) || !set_affinity || !set_affinity(h, 0x11)) { clean = false; continue; }
        changed[changed_count] = h;
        prior[changed_count++] = old;
    }
    if (changed_count) DwmFlush();
    HDC screen = GetDC(NULL);
    BOOL ok = FALSE;
    if (clean && screen) {
        if (divisor == 1) ok = BitBlt(g->dc, 0, 0, w, h, screen, rc.left, rc.top, SRCCOPY);
        else {
            SetStretchBltMode(g->dc, COLORONCOLOR);
            ok = StretchBlt(g->dc, 0, 0, w, h, screen, rc.left, rc.top, full_w, full_h, SRCCOPY);
        }
    }
    if (screen) ReleaseDC(NULL, screen);
    for (int i = changed_count - 1; i >= 0; i--) set_affinity(changed[i], prior[i]);
    g->clean = clean && ok;
    if (!ok) return false;
    GdiFlush();
    uint64_t captured = capture_started ? trace_time_us() : 0;

    uint32_t *px = (uint32_t *)g->bits;
    size_t n = (size_t)w * (size_t)h;
    uint32_t sum = 2166136261u;
    for (size_t i = 0; i < n; i += 13) sum = (sum ^ (px[i] & 0xFFFFFFu)) * 16777619u;
    bool same = g->src.px && g->src.w == w && g->src.h == h && sum == g->sum &&
                blur_px == g->blur && EqualRect(&rc, &g->rc);
    if (same) {
        g->still++;
        if (captured) trace("glass timing: capture=%llu us unchanged buffer=%dx%d",
                            (unsigned long long)(captured - capture_started), w, h);
        return false;
    }

    Image next = {0};
    if (!image_alloc(&next, w, h)) { g->clean = false; return false; }
    for (size_t i = 0; i < n; i++) next.px[i] = px[i] | 0xFF000000u;
    image_blur(&next, blur_px);
    g->sum = sum;
    if (blur_px == g->blur && EqualRect(&rc, &g->rc) && looks_same(&g->src, &next)) {
        image_free(&next);
        g->still++;
        return false;
    }
    image_free(&g->src);
    g->src = next;
    g->still = 0;
    g->blur = blur_px;
    g->rc = rc;
    if (captured) trace("glass timing: capture=%llu us process=%llu us buffer=%dx%d",
                        (unsigned long long)(captured - capture_started),
                        (unsigned long long)(trace_time_us() - captured), w, h);
    return true;
}

bool glass_capture(Glass *g, RECT rc, int blur_px, const HWND *exclude, int nexclude)
{
    return glass_capture_reduced(g, rc, blur_px, exclude, nexclude, 1);
}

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

    float sx0 = (float)(ox - g->rc.left), sy0 = (float)(oy - g->rc.top);
    float scale_x = glass_texel_scale(g->src.w, g->rc.right - g->rc.left);
    float scale_y = glass_texel_scale(g->src.h, g->rc.bottom - g->rc.top);
    if (scale_x <= 0.f || scale_y <= 0.f) return;

    float bevel = fminf(hh, clampf(r * 0.72f, 4.f * p->scale, 12.f * p->scale));
    float rim = fmaxf(1.f, 1.4f * p->scale);
    const float lx = -0.42f, ly = -0.91f;
    float tr = p->dark ? 0.084f : 0.97f;
    float tg = p->dark ? 0.084f : 0.97f;
    float tb = p->dark ? 0.092f : 0.98f;
    float tint = clampf(p->tint, 0.f, 1.f);
    float fill_luma = appearance_luma(tr, tg, tb);

    for (int py = y0; py < y1; py++) {
        uint32_t *row = c->px + (size_t)py * (size_t)c->w;
        float fy = (float)py + 0.5f, dy = fy - cy, qy = fabsf(dy) - (hh - r);
        float sheen = clampf(1.f - (fy - y) / h, 0.f, 1.f);
        sheen *= sheen * p->highlight * (p->dark ? 0.055f : 0.12f);
        float sy = glass_texel_position(fy, sy0, scale_y);
        int src_y = (int)clampf(sy, 0.f, (float)(g->src.h - 1));
        const uint32_t *src_row = g->src.px + (size_t)src_y * (size_t)g->src.w;
        for (int px = x0; px < x1; px++) {
            float fx = (float)px + 0.5f, dx = fx - cx, qx = fabsf(dx) - (hw - r);
            bool corner = qx > 0.f && qy > 0.f;
            float norm = corner ? corner_length(qx, qy, c->smooth) : 0.f;
            float d = (corner ? norm : (qx > qy ? qx : qy)) - r;
            float cov = clampf(0.5f - d, 0.f, 1.f);
            if (cov <= 0.f) continue;
            float t = -d;

            float cr, cg, cb;
            float k = t < bevel ? 1.f - clampf(t, 0.f, bevel) / bevel : 0.f;
            float sx = glass_texel_position(fx, sx0, scale_x);
            float facing = 0.f;
            bool refract = k > 0.f && p->refraction > 0.f;
            if (k > 0.f) {
                float nx, ny;
                if (corner) {
                    float gx = c->smooth ? qx * qx * qx : qx, gy = c->smooth ? qy * qy * qy : qy;
                    float length = sqrtf(gx * gx + gy * gy);
                    nx = gx / length;
                    ny = gy / length;
                } else if (qx > qy) { nx = 1.f; ny = 0.f; }
                else { nx = 0.f; ny = 1.f; }
                if (dx < 0.f) nx = -nx;
                if (dy < 0.f) ny = -ny;
                facing = nx * lx + ny * ly;
                if (refract) {
                    float bend = p->refraction * k * k * (3.f - 2.f * k);
                    sample(&g->src, sx + nx * bend * scale_x, sy + ny * bend * scale_y, &cr, &cg, &cb);
                }
            }
            if (!refract) {
                int x = (int)clampf(sx, 0.f, (float)(g->src.w - 1));
                uint32_t p = src_row[x];
                cr = (float)((p >> 16) & 255u) / 255.f;
                cg = (float)((p >> 8) & 255u) / 255.f;
                cb = (float)(p & 255u) / 255.f;
            }

            float l = appearance_luma(cr, cg, cb);
            cr = clampf(l + (cr - l) * p->saturation, 0.f, 1.f);
            cg = clampf(l + (cg - l) * p->saturation, 0.f, 1.f);
            cb = clampf(l + (cb - l) * p->saturation, 0.f, 1.f);

            float tt = clampf(tint + sheen + k * k * 0.09f, 0.f, 1.f);
            if (p->background_limit > 0.f)
                tt = appearance_readable_tint(p, tt, appearance_luma(cr, cg, cb), fill_luma);
            cr += (tr - cr) * tt;
            cg += (tg - cg) * tt;
            cb += (tb - cb) * tt;

            float rimk = clampf(1.f - t / rim, 0.f, 1.f);
            float spec = rimk * rimk * (0.16f + 0.48f * facing * facing) * p->highlight;
            float edge = facing >= 0.f ? 1.f : 0.10f;
            if (rimk > 0.f && p->rim > 0.f) {
                float glint = rimk * p->rim;
                spec += (1.f - spec) * glint;
                edge = 1.f;
            }
            if (p->glow > 0.f && t < rim * 2.f) {
                float ex = fx - p->glow_x, ey = fy - p->glow_y;
                float nearness = 1.f - (ex * ex + ey * ey) / (p->glow_radius * p->glow_radius);
                if (nearness > 0.f) {
                    float lit = p->glow * nearness * nearness * (1.f - t / (rim * 2.f));
                    edge += (1.f - edge) * lit;
                    spec += (1.f - spec) * lit;
                }
            }
            cr += (edge - cr) * spec;
            cg += (edge - cg) * spec;
            cb += (edge - cb) * spec;

            if (cov >= 1.f) {
                row[px] = 0xFF000000u | ((uint32_t)u8(cr) << 16) | ((uint32_t)u8(cg) << 8) | u8(cb);
                continue;
            }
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
