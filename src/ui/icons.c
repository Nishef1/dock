/*
 * icons.c - Phosphor icons rasterised with NanoSVG (see icons.h).
 *
 * Each SVG is parsed the first time it is needed and kept; the masks drawn from
 * it are cached by the text cache in ui.c, so an icon is rasterised once per size.
 */
#include "icons.h"
#include "icons_data.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _MSC_VER
#pragma warning(push, 0)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmisleading-indentation"
#endif
#define NANOSVG_IMPLEMENTATION
#define NANOSVG_ALL_COLOR_KEYWORDS
#include "nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "nanosvgrast.h"
#ifdef _MSC_VER
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#define MAX_ICONS 256

static NSVGimage *g_img[MAX_ICONS];
static NSVGrasterizer *g_rast;

static int find(unsigned code)
{
    for (int i = 0; i < kIconSvgCount && i < MAX_ICONS; i++)
        if (kIconSvgs[i].code == code) return i;
    return -1;
}

bool icon_exists(unsigned code) { return find(code) >= 0; }

bool icon_mask(unsigned code, int px, Mask *out)
{
    memset(out, 0, sizeof *out);
    int i = find(code);
    if (i < 0 || px <= 0 || px > 1024) return false;
    if (!g_img[i]) {
        size_t n = strlen(kIconSvgs[i].svg);
        char *copy = (char *)malloc(n + 1);          /* nsvgParse edits its input */
        if (!copy) return false;
        memcpy(copy, kIconSvgs[i].svg, n + 1);
        g_img[i] = nsvgParse(copy, "px", 96.f);
        free(copy);
        if (!g_img[i]) return false;
    }
    if (!g_rast) g_rast = nsvgCreateRasterizer();
    if (!g_rast) return false;
    NSVGimage *img = g_img[i];
    float vw = img->width > 0.f ? img->width : 256.f;
    float scale = (float)px / vw;
    unsigned char *rgba = (unsigned char *)calloc((size_t)px * (size_t)px, 4);
    out->a = (uint8_t *)malloc((size_t)px * (size_t)px);
    if (!rgba || !out->a) { free(rgba); free(out->a); out->a = NULL; return false; }
    nsvgRasterize(g_rast, img, 0.f, 0.f, scale, rgba, px, px, px * 4);
    for (int k = 0; k < px * px; k++) out->a[k] = rgba[k * 4 + 3];
    free(rgba);
    out->w = out->h = px;
    return true;
}
