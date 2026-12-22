#include "flags.h"
#include "ui.h"
#define COBJMACROS
#include <math.h>
#include <stdlib.h>
#include <wchar.h>
#include <wincodec.h>

typedef enum FlagKind {
    ROWS3, COLS3, ROWS2, BANDS, NORDIC, DISC, SWISS, CRESCENT, INDIA, EMIRATES, IRAN, BRITAIN, AMERICA
} FlagKind;

typedef struct Flag {
    wchar_t code[3];
    FlagKind kind;
    uint32_t a, b, c;
} Flag;

static const Flag flags[] = {
    {L"IR", IRAN, 0x239F40, 0xFFFFFF, 0xDA0000},
    {L"US", AMERICA, 0xB22234, 0xFFFFFF, 0x3C3B6E},
    {L"GB", BRITAIN, 0x012169, 0xFFFFFF, 0xC8102E},
    {L"AE", EMIRATES, 0x00732F, 0xFFFFFF, 0x000000},
    {L"AM", ROWS3, 0xD90012, 0x0033A0, 0xF2A800},
    {L"AT", ROWS3, 0xED2939, 0xFFFFFF, 0xED2939},
    {L"BD", DISC, 0x006A4E, 0xF42A41, 0},
    {L"BE", COLS3, 0x000000, 0xFDDA24, 0xEF3340},
    {L"BG", ROWS3, 0xFFFFFF, 0x00966E, 0xD62612},
    {L"CH", SWISS, 0xDA291C, 0xFFFFFF, 0},
    {L"DE", ROWS3, 0x000000, 0xDD0000, 0xFFCE00},
    {L"DK", NORDIC, 0xC8102E, 0xFFFFFF, 0},
    {L"EE", ROWS3, 0x0072CE, 0x000000, 0xFFFFFF},
    {L"ES", BANDS, 0xAA151B, 0xF1BF00, 0},
    {L"FI", NORDIC, 0xFFFFFF, 0x002F6C, 0},
    {L"FR", COLS3, 0x0055A4, 0xFFFFFF, 0xEF4135},
    {L"HU", ROWS3, 0xCE2939, 0xFFFFFF, 0x477050},
    {L"ID", ROWS2, 0xFF0000, 0xFFFFFF, 0},
    {L"IE", COLS3, 0x169B62, 0xFFFFFF, 0xFF883E},
    {L"IN", INDIA, 0xFF9933, 0xFFFFFF, 0x138808},
    {L"IS", NORDIC, 0x02529C, 0xFFFFFF, 0xDC1E35},
    {L"IT", COLS3, 0x008C45, 0xF4F5F0, 0xCD212A},
    {L"JP", DISC, 0xFFFFFF, 0xBC002D, 0},
    {L"LT", ROWS3, 0xFDB913, 0x006A44, 0xC1272D},
    {L"NL", ROWS3, 0xAE1C28, 0xFFFFFF, 0x21468B},
    {L"NO", NORDIC, 0xBA0C2F, 0xFFFFFF, 0x00205B},
    {L"PL", ROWS2, 0xFFFFFF, 0xDC143C, 0},
    {L"RO", COLS3, 0x002B7F, 0xFCD116, 0xCE1126},
    {L"RU", ROWS3, 0xFFFFFF, 0x0039A6, 0xD52B1E},
    {L"SE", NORDIC, 0x006AA7, 0xFECC00, 0},
    {L"TR", CRESCENT, 0xE30A17, 0xFFFFFF, 0},
    {L"UA", ROWS2, 0x0057B7, 0xFFD700, 0},
    {L"YE", ROWS3, 0xCE1126, 0xFFFFFF, 0x000000},
};

static bool within(float x, float y, float cx, float cy, float radius)
{
    return (x - cx) * (x - cx) + (y - cy) * (y - cy) < radius * radius;
}

static uint32_t thirds(const Flag *f, float t)
{
    return t < 1.f / 3.f ? f->a : t < 2.f / 3.f ? f->b : f->c;
}

static uint32_t sample(const Flag *f, float u, float v)
{
    float x = u * 1.5f, dx = x - 0.75f, dy = v - 0.5f;
    switch (f->kind) {
    case ROWS3: return thirds(f, v);
    case COLS3: return thirds(f, u);
    case ROWS2: return v < 0.5f ? f->a : f->b;
    case BANDS: return v < 0.25f || v >= 0.75f ? f->a : f->b;
    case NORDIC: {
        float side = fabsf(x - 0.54f), level = fabsf(dy);
        if (f->c && (side < 0.065f || level < 0.065f)) return f->c;
        return side < 0.13f || level < 0.13f ? f->b : f->a;
    }
    case DISC: return within(x, v, 0.75f, 0.5f, 0.3f) ? f->b : f->a;
    case SWISS:
        return (fabsf(dx) < 0.1f && fabsf(dy) < 0.32f) || (fabsf(dy) < 0.1f && fabsf(dx) < 0.32f) ? f->b : f->a;
    case CRESCENT:
        if (within(x, v, 0.92f, 0.5f, 0.09f)) return f->b;
        return within(x, v, 0.53f, 0.5f, 0.27f) && !within(x, v, 0.61f, 0.5f, 0.215f) ? f->b : f->a;
    case INDIA:
        if (within(x, v, 0.75f, 0.5f, 0.14f) && !within(x, v, 0.75f, 0.5f, 0.08f)) return 0x000080;
        return thirds(f, v);
    case EMIRATES: return u < 0.25f ? 0xFF0000 : thirds(f, v);
    case IRAN: return thirds(f, v);
    case BRITAIN: {
        if (fabsf(dx) < 0.1f || fabsf(dy) < 0.1f) return f->c;
        if (fabsf(dx) < 0.17f || fabsf(dy) < 0.17f) return f->b;
        float diagonal = fminf(fabsf(x - 1.5f * v), fabsf(x - 1.5f * (1.f - v))) / 1.803f;
        return diagonal < 0.045f ? f->c : diagonal < 0.11f ? f->b : f->a;
    }
    case AMERICA:
        if (u < 0.45f && v < 7.f / 13.f) {
            float column = fmodf(u, 0.45f / 4.f) - 0.45f / 8.f, row = fmodf(v, 7.f / 39.f) - 7.f / 78.f;
            return within(column * 1.5f, row, 0.f, 0.f, 0.042f) ? f->b : f->c;
        }
        return (int)(v * 13.f) % 2 ? f->b : f->a;
    }
    return f->a;
}

static bool decode_art(uint32_t *out, int w, int h)
{
    HRSRC resource = FindResourceW(NULL, MAKEINTRESOURCEW(211), MAKEINTRESOURCEW(10));
    HGLOBAL loaded = resource ? LoadResource(NULL, resource) : NULL;
    BYTE *bytes = loaded ? LockResource(loaded) : NULL;
    IWICImagingFactory *factory = NULL;
    IWICStream *stream = NULL;
    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICBitmapClipper *clipper = NULL;
    IWICBitmapScaler *scaler = NULL;
    IWICFormatConverter *converter = NULL;
    UINT sw = 0, sh = 0;
    bool ok = bytes &&
              SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                         &IID_IWICImagingFactory, (void **)&factory)) &&
              SUCCEEDED(IWICImagingFactory_CreateStream(factory, &stream)) &&
              SUCCEEDED(IWICStream_InitializeFromMemory(stream, bytes, SizeofResource(NULL, resource))) &&
              SUCCEEDED(IWICImagingFactory_CreateDecoderFromStream(factory, (IStream *)stream, NULL,
                                                                  WICDecodeMetadataCacheOnDemand, &decoder)) &&
              SUCCEEDED(IWICBitmapDecoder_GetFrame(decoder, 0, &frame)) &&
              SUCCEEDED(IWICBitmapFrameDecode_GetSize(frame, &sw, &sh)) && sw && sh;
    if (ok) {
        UINT cw = sh * (UINT)w / (UINT)h, ch = sh;
        if (cw > sw) { cw = sw; ch = sw * (UINT)h / (UINT)w; }
        WICRect crop = {(INT)((sw - cw) / 2), (INT)((sh - ch) / 2), (INT)cw, (INT)ch};
        ok = SUCCEEDED(IWICImagingFactory_CreateBitmapClipper(factory, &clipper)) &&
             SUCCEEDED(IWICBitmapClipper_Initialize(clipper, (IWICBitmapSource *)frame, &crop)) &&
             SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(factory, &scaler)) &&
             SUCCEEDED(IWICBitmapScaler_Initialize(scaler, (IWICBitmapSource *)clipper, (UINT)w, (UINT)h,
                                                   WICBitmapInterpolationModeFant)) &&
             SUCCEEDED(IWICImagingFactory_CreateFormatConverter(factory, &converter)) &&
             SUCCEEDED(IWICFormatConverter_Initialize(converter, (IWICBitmapSource *)scaler,
                       &GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, NULL, 0.0,
                       WICBitmapPaletteTypeCustom)) &&
             SUCCEEDED(IWICFormatConverter_CopyPixels(converter, NULL, (UINT)w * 4u, (UINT)(w * h) * 4u,
                                                      (BYTE *)out));
    }
    if (converter) IWICFormatConverter_Release(converter);
    if (scaler) IWICBitmapScaler_Release(scaler);
    if (clipper) IWICBitmapClipper_Release(clipper);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (decoder) IWICBitmapDecoder_Release(decoder);
    if (stream) IWICStream_Release(stream);
    if (factory) IWICImagingFactory_Release(factory);
    return ok;
}

static const uint32_t *iran_art(int w, int h)
{
    static struct { int w, h; uint32_t *px; } sizes[3];
    static int next;
    for (int i = 0; i < (int)ARRAYSIZE(sizes); i++)
        if (sizes[i].px && sizes[i].w == w && sizes[i].h == h) return sizes[i].px;
    uint32_t *px = malloc((size_t)w * (size_t)h * sizeof *px);
    if (!px || !decode_art(px, w, h)) { free(px); return NULL; }
    free(sizes[next].px);
    sizes[next].px = px;
    sizes[next].w = w;
    sizes[next].h = h;
    next = (next + 1) % (int)ARRAYSIZE(sizes);
    return px;
}

static const Flag *find(const wchar_t *country)
{
    for (size_t i = 0; i < ARRAYSIZE(flags); i++)
        if (!wcscmp(flags[i].code, country)) return &flags[i];
    return NULL;
}

static void paint(Canvas *c, const Flag *f, int left, int top, int w, int h, float radius)
{
    enum { GRID = 4 };
    const uint32_t *art = f->kind == IRAN ? iran_art(w, h) : NULL;
    for (int py = 0; py < h; py++) {
        if (top + py < 0 || top + py >= c->h) continue;
        for (int px = 0; px < w; px++) {
            if (left + px < 0 || left + px >= c->w) continue;
            unsigned red = 0, green = 0, blue = 0, hits = 0;
            for (int i = 0; i < GRID * GRID; i++) {
                float x = (float)px + ((float)(i % GRID) + 0.5f) / GRID;
                float y = (float)py + ((float)(i / GRID) + 0.5f) / GRID;
                if (sd_rrect(x, y, w * 0.5f, h * 0.5f, w * 0.5f, h * 0.5f, radius) > 0.f) continue;
                uint32_t rgb = art ? art[py * w + px] : sample(f, x / (float)w, y / (float)h);
                red += (rgb >> 16) & 255u;
                green += (rgb >> 8) & 255u;
                blue += rgb & 255u;
                hits++;
            }
            if (!hits) continue;
            uint32_t *out = &c->px[(size_t)(top + py) * (size_t)c->w + (size_t)(left + px)];
            unsigned rest = GRID * GRID - hits, under = *out;
            unsigned a = (hits * 255u + rest * (under >> 24)) / (GRID * GRID);
            unsigned r = (red + rest * ((under >> 16) & 255u)) / (GRID * GRID);
            unsigned g = (green + rest * ((under >> 8) & 255u)) / (GRID * GRID);
            unsigned b = (blue + rest * (under & 255u)) / (GRID * GRID);
            *out = (a << 24) | (r << 16) | (g << 8) | b;
        }
    }
}

void flag_draw(Canvas *c, const wchar_t *country, float x, float y, float w, float h, Rgba ink)
{
    if (!c->px || !country || !country[0] || w < 2.f || h < 2.f) return;
    int left = (int)lroundf(x), top = (int)lroundf(y), width = (int)lroundf(w), height = (int)lroundf(h);
    float radius = (float)height * 0.18f;
    const Flag *f = find(country);
    Rgba none = {0.f, 0.f, 0.f, 0.f};
    if (f) {
        paint(c, f, left, top, width, height, radius);
        Rgba edge = ink;
        edge.a *= 0.28f;
        canvas_rrect(c, (float)left, (float)top, (float)width, (float)height, radius, none, edge, 1.f);
        return;
    }
    Rgba plate = ink;
    plate.a *= 0.2f;
    canvas_rrect(c, (float)left, (float)top, (float)width, (float)height, radius, plate, none, 0.f);
    ui_draw_text(c, country, (float)left + (float)width * 0.5f, (float)top + (float)height * 0.5f,
                 (int)lroundf((float)height * 0.8f), FW_SEMIBOLD, ink, UI_CENTER, (float)width);
}
