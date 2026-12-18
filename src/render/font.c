/*
 * font.c - text with the bundled Inter font through stb_truetype (see font.h).
 */
#include "font.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#ifdef _MSC_VER
#pragma warning(push, 0)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#endif
#include "stb_truetype.h"
#ifdef _MSC_VER
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

enum { F_REGULAR, F_MEDIUM, F_SEMIBOLD, F_COUNT };

static stbtt_fontinfo g_font[F_COUNT];
static bool g_ok[F_COUNT];
static INIT_ONCE g_once = INIT_ONCE_STATIC_INIT;
static uint8_t g_gamma[256];

static BOOL CALLBACK load(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    (void)once; (void)param; (void)ctx;
    for (int i = 0; i < F_COUNT; i++) {
        HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(201 + i), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
        HGLOBAL h = r ? LoadResource(NULL, r) : NULL;
        const unsigned char *data = h ? (const unsigned char *)LockResource(h) : NULL;
        if (data) g_ok[i] = stbtt_InitFont(&g_font[i], data, stbtt_GetFontOffsetForIndex(data, 0)) != 0;
    }
    /* stb_truetype gives exact coverage; a mild curve gives the strokes the
       weight they have on a Mac screen */
    for (int k = 0; k < 256; k++) g_gamma[k] = (uint8_t)lroundf(powf((float)k / 255.f, 0.80f) * 255.f);
    return TRUE;
}

bool font_is_builtin(const wchar_t *face)
{
    return !face || !face[0] || !_wcsicmp(face, FONT_BUILTIN) || !_wcsicmp(face, L"auto");
}

static stbtt_fontinfo *pick(int weight)
{
    InitOnceExecuteOnce(&g_once, load, NULL, NULL);
    int i = weight >= 580 ? F_SEMIBOLD : weight >= 480 ? F_MEDIUM : F_REGULAR;
    if (g_ok[i]) return &g_font[i];
    return g_ok[F_REGULAR] ? &g_font[F_REGULAR] : NULL;
}

/* Inter's recommended tracking for a size, in ems (from rsms.me/inter/dynmetrics) */
static float tracking(float px)
{
    return -0.0223f + 0.185f * expf(-0.1745f * px);
}

#define MAX_GLYPHS 512

bool font_mask(const wchar_t *text, int px, int weight, Mask *out)
{
    memset(out, 0, sizeof *out);
    if (!text || !text[0] || px <= 0) return false;
    stbtt_fontinfo *f = pick(weight);
    if (!f) return false;

    int n = (int)wcslen(text);
    if (n > MAX_GLYPHS) n = MAX_GLYPHS;
    int glyph[MAX_GLYPHS];
    float gx[MAX_GLYPHS];
    float scale = stbtt_ScaleForMappingEmToPixels(f, (float)px);
    float track = tracking((float)px) * (float)px;
    int asc, desc, gap;
    stbtt_GetFontVMetrics(f, &asc, &desc, &gap);

    float x = 0.f;
    int prev = 0;
    for (int i = 0; i < n; i++) {
        wchar_t ch = text[i];
        if (ch >= 0xD800 && ch <= 0xDFFF) return false;          /* emoji etc.: system fonts */
        if (ch == L'\t') ch = L' ';
        int g = stbtt_FindGlyphIndex(f, ch);
        if (!g && ch != L' ') return false;
        if (prev) x += (float)stbtt_GetGlyphKernAdvance(f, prev, g) * scale;
        int adv, lsb;
        stbtt_GetGlyphHMetrics(f, g, &adv, &lsb);
        glyph[i] = g;
        gx[i] = x;
        x += (float)adv * scale + track;
        prev = g;
    }
    int w = (int)ceilf(x - track) + 3, h = (int)ceilf((float)(asc - desc) * scale) + 2;
    if (w > 4000) w = 4000;
    if (w < 3) w = 3;
    float base = 1.f + roundf((float)asc * scale);
    out->a = (uint8_t *)calloc((size_t)w * (size_t)h, 1);
    if (!out->a) return false;
    out->w = w;
    out->h = h;

    uint8_t *tmp = NULL;
    size_t tmp_cap = 0;
    for (int i = 0; i < n; i++) {
        if (!glyph[i] || stbtt_IsGlyphEmpty(f, glyph[i])) continue;
        float ox = 1.f + gx[i];
        float fx = ox - floorf(ox);
        int x0, y0, x1, y1;
        stbtt_GetGlyphBitmapBoxSubpixel(f, glyph[i], scale, scale, fx, 0.f, &x0, &y0, &x1, &y1);
        int gw = x1 - x0, gh = y1 - y0;
        if (gw <= 0 || gh <= 0) continue;
        size_t need = (size_t)gw * (size_t)gh;
        if (need > tmp_cap) {
            uint8_t *t = (uint8_t *)realloc(tmp, need);
            if (!t) break;
            tmp = t;
            tmp_cap = need;
        }
        stbtt_MakeGlyphBitmapSubpixel(f, tmp, gw, gh, gw, scale, scale, fx, 0.f, glyph[i]);
        int dx = (int)floorf(ox) + x0, dy = (int)base + y0;
        for (int yy = 0; yy < gh; yy++) {
            int ty = dy + yy;
            if (ty < 0 || ty >= h) continue;
            uint8_t *row = out->a + (size_t)ty * (size_t)w;
            const uint8_t *src = tmp + (size_t)yy * (size_t)gw;
            for (int xx = 0; xx < gw; xx++) {
                int tx = dx + xx;
                if (tx < 0 || tx >= w || !src[xx]) continue;
                int v = row[tx] + src[xx];
                row[tx] = (uint8_t)(v > 255 ? 255 : v);
            }
        }
    }
    free(tmp);
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++) out->a[i] = g_gamma[out->a[i]];
    return true;
}

/*
 * Persian and other Arabic-script text needs real shaping, which stb_truetype
 * does not do; canvas.c routes it to GDI. GDI can only use fonts that are
 * installed or registered, so the bundled Vazirmatn weights are unpacked to
 * %TEMP% and registered privately (FR_NOT_ENUM): nothing is installed on the
 * PC and no other application can see them.
 */
#ifndef FR_PRIVATE
#define FR_PRIVATE 0x10
#endif
#ifndef FR_NOT_ENUM
#define FR_NOT_ENUM 0x20
#endif

static INIT_ONCE g_fa_once = INIT_ONCE_STATIC_INIT;
static const wchar_t *g_fa_face;

static bool add_face(int res_id, const wchar_t *weight)
{
    HRSRC r = FindResourceW(NULL, MAKEINTRESOURCEW(res_id), MAKEINTRESOURCEW(10) /* RT_RCDATA */);
    if (!r) return false;
    HGLOBAL h = LoadResource(NULL, r);
    const unsigned char *data = h ? (const unsigned char *)LockResource(h) : NULL;
    DWORD size = SizeofResource(NULL, r);
    if (!data || !size) return false;
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, dir);
    if (!n || n >= MAX_PATH - 64) return false;
    int len = _snwprintf(path, MAX_PATH - 1, L"%sLiteDock-Vazirmatn-%s.ttf", dir, weight);
    if (len < 0 || len >= MAX_PATH - 1) return false;
    path[len] = L'\0';
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) {
        /* already on disk but locked: register what is there as it is */
        f = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                        NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f == INVALID_HANDLE_VALUE) return false;
    } else {
        DWORD got = 0;
        bool wrote = WriteFile(f, data, size, &got, NULL) && got == size;
        CloseHandle(f);
        if (!wrote) return false;
    }
    bool ok = AddFontResourceExW(path, FR_PRIVATE | FR_NOT_ENUM, 0) != 0;
    /* GDI keeps the file mapped while this process lives, so the delete stays
       pending until exit; if it was copied into memory instead, the file is
       simply gone now. Either way the temp dir does not fill up. */
    DeleteFileW(path);
    return ok;
}

static BOOL CALLBACK load_persian(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    (void)once; (void)param; (void)ctx;
    bool ok = add_face(204, L"Regular");
    add_face(205, L"Medium");
    add_face(206, L"SemiBold");
    if (ok) g_fa_face = L"Vazirmatn";
    return TRUE;
}

const wchar_t *font_persian(void)
{
    InitOnceExecuteOnce(&g_fa_once, load_persian, NULL, NULL);
    return g_fa_face;
}
