#include "icons.h"
#include "icons_data.h"
#include "core/platform.h"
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

static NSVGimage *read_override(const wchar_t *folder, const wchar_t *name)
{
    if (!name[0]) return NULL;
    wchar_t path[PATH_CAP];
    int len = swprintf(path, ARRAYSIZE(path), L"%ls\\%ls.svg", folder, name);
    if (len <= 0 || len >= (int)ARRAYSIZE(path)) return NULL;
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER bytes;
    DWORD read = 0;
    NSVGimage *img = NULL;
    if (GetFileSizeEx(f, &bytes) && bytes.QuadPart > 0 && bytes.QuadPart <= 65536) {
        size_t size = (size_t)bytes.QuadPart;
        char *svg = malloc(size+1);
        if (svg && ReadFile(f, svg, (DWORD)size, &read, NULL) && read == size) {
            svg[read] = 0;
            img = nsvgParse(svg, "px", 96.f);
            if (img && (!img->shapes || !(img->width > 0.f && img->width <= 4096.f) ||
                        !(img->height > 0.f && img->height <= 4096.f))) {
                nsvgDelete(img);
                img = NULL;
            }
        }
        free(svg);
    }
    CloseHandle(f);
    return img;
}

static NSVGimage *local_svg(unsigned code, const wchar_t *alias)
{
    static bool checked;
    static wchar_t folder[PATH_CAP];
    if (!checked) {
        checked = true;
        if (app_data_path(L"Icons", folder)) {
            DWORD attrs = GetFileAttributesW(folder);
            if (attrs == INVALID_FILE_ATTRIBUTES || !(attrs & FILE_ATTRIBUTE_DIRECTORY)) folder[0] = 0;
        } else folder[0] = 0;
    }
    if (!folder[0]) return NULL;
    wchar_t id[16];
    swprintf(id, ARRAYSIZE(id), L"%04X", code);
    NSVGimage *img = read_override(folder, id);
    return img ? img : read_override(folder, alias);
}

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
    if (!g_img[i]) g_img[i] = local_svg(code, kIconSvgs[i].alias);
    if (!g_img[i]) {
        size_t n = strlen(kIconSvgs[i].svg);
        char *copy = (char *)malloc(n + 1);
        if (!copy) return false;
        memcpy(copy, kIconSvgs[i].svg, n + 1);
        g_img[i] = nsvgParse(copy, "px", 96.f);
        free(copy);
        if (!g_img[i]) return false;
    }
    if (!g_rast) g_rast = nsvgCreateRasterizer();
    if (!g_rast) return false;
    NSVGimage *img = g_img[i];
    float scale = (float)px / fmaxf(img->width, img->height);
    float x = ((float)px - img->width * scale) * 0.5f;
    float y = ((float)px - img->height * scale) * 0.5f;
    unsigned char *rgba = (unsigned char *)calloc((size_t)px * (size_t)px, 4);
    out->a = (uint8_t *)malloc((size_t)px * (size_t)px);
    if (!rgba || !out->a) { free(rgba); free(out->a); out->a = NULL; return false; }
    nsvgRasterize(g_rast, img, x, y, scale, rgba, px, px, px * 4);
    for (int k = 0; k < px * px; k++) out->a[k] = rgba[k * 4 + 3];
    free(rgba);
    out->w = out->h = px;
    return true;
}
