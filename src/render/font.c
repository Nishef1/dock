#include "font.h"
#include <wchar.h>

static INIT_ONCE font_once = INIT_ONCE_STATIC_INIT;
static bool registered;
static INIT_ONCE default_once = INIT_ONCE_STATIC_INIT;
static const wchar_t *default_face = L"Segoe UI";
static bool high_quality = true, always_bold;
static float text_scale = 100.f;

bool font_configure(bool quality, bool bold, float scale)
{
    if (scale < 75.f || scale > 125.f) scale = 100.f;
    bool changed = high_quality != quality || always_bold != bold || text_scale != scale;
    high_quality = quality;
    always_bold = bold;
    text_scale = scale;
    return changed;
}

int font_render_style(int *pixels, int *weight)
{
    int scaled = (int)((float)*pixels * text_scale * 0.01f + 0.5f);
    *pixels = scaled > 0 ? scaled : 1;
    if (always_bold && *weight < FW_BOLD) *weight = FW_BOLD;
    return high_quality && *pixels <= 24 ? 2 : 1;
}

static BOOL CALLBACK load_font(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    (void)once; (void)param; (void)ctx;
    for (int id = 204; id <= 206; id++) {
        HRSRC resource = FindResourceW(NULL, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
        HGLOBAL h = resource ? LoadResource(NULL, resource) : NULL;
        void *bytes = h ? LockResource(h) : NULL;
        DWORD size = resource ? SizeofResource(NULL, resource) : 0, count = 0;
        if (bytes && size && AddFontMemResourceEx(bytes, size, NULL, &count) && count)
            registered = true;
    }
    return TRUE;
}

static int CALLBACK font_found(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type, LPARAM lp)
{
    (void)lf; (void)tm; (void)type;
    *(bool *)lp = true;
    return 0;
}

bool font_available(const wchar_t *face)
{
    if (!face || !face[0] || wcslen(face) >= LF_FACESIZE) return false;
    if (!_wcsicmp(face, FONT_BUILTIN)) return true;
    LOGFONTW lf = {0};
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy(lf.lfFaceName, face);
    HDC dc = GetDC(NULL);
    if (!dc) return false;
    bool found = false;
    EnumFontFamiliesExW(dc, &lf, font_found, (LPARAM)&found, 0);
    ReleaseDC(NULL, dc);
    return found;
}

static BOOL CALLBACK load_default(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    (void)once; (void)param; (void)ctx;
    if (font_available(FONT_DEFAULT)) default_face = FONT_DEFAULT;
    else if (font_available(L"Segoe UI Variable")) default_face = L"Segoe UI Variable";
    return TRUE;
}

const wchar_t *font_face(const wchar_t *face)
{
    if (!face || !*face || !_wcsicmp(face, L"auto")) {
        InitOnceExecuteOnce(&default_once, load_default, NULL, NULL);
        return default_face;
    } else if (_wcsicmp(face, FONT_BUILTIN)) {
        return face;
    }
    InitOnceExecuteOnce(&font_once, load_font, NULL, NULL);
    return registered ? FONT_BUILTIN : L"Segoe UI";
}

const wchar_t *font_face_for_text(const wchar_t *face, const wchar_t *text)
{
    const wchar_t *active = font_face(face);
    if (!face || !*face || !_wcsicmp(face, L"auto") || !_wcsicmp(active, FONT_DEFAULT) ||
        !_wcsicmp(active, L"Segoe UI Variable") || !_wcsicmp(active, L"Microsoft YaHei UI")) {
        for (const wchar_t *p = text; p && *p; p++) {
            unsigned code = (unsigned)*p;
            if ((code >= 0x0600 && code <= 0x06ff) || (code >= 0x0750 && code <= 0x077f) ||
                (code >= 0x0870 && code <= 0x08ff) || (code >= 0xfb50 && code <= 0xfdff) ||
                (code >= 0xfe70 && code <= 0xfeff)) return font_face(FONT_BUILTIN);
        }
    }
    return active;
}
