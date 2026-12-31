#include "font.h"
#include <wchar.h>
#include <stdlib.h>

static INIT_ONCE font_once = INIT_ONCE_STATIC_INIT;
static bool registered;
static INIT_ONCE default_once = INIT_ONCE_STATIC_INIT;
static const wchar_t *default_face = L"Segoe UI";
static bool inter_medium, inter_semibold;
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
    return high_quality && *pixels <= 24 ? 4 : 1;
}

static bool register_fonts(int first, int last)
{
    bool any = false;
    for (int id = first; id <= last; id++) {
        HRSRC resource = FindResourceW(NULL, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
        HGLOBAL h = resource ? LoadResource(NULL, resource) : NULL;
        void *bytes = h ? LockResource(h) : NULL;
        DWORD size = resource ? SizeofResource(NULL, resource) : 0, count = 0;
        if (bytes && size && AddFontMemResourceEx(bytes, size, NULL, &count) && count) any = true;
    }
    return any;
}

static BOOL CALLBACK load_font(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    (void)once; (void)param; (void)ctx;
    registered = register_fonts(204, 206);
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

typedef struct FontList {
    FontFamily *families;
    int count, capacity;
} FontList;

static int CALLBACK collect_fonts(const LOGFONTW *font, const TEXTMETRICW *metric, DWORD type, LPARAM data)
{
    (void)metric; (void)type;
    FontList *list = (FontList *)data;
    const wchar_t *name = font->lfFaceName;
    if (!*name || *name == L'@' || !_wcsicmp(name, FONT_BUILTIN)) return 1;
    if (list->count == list->capacity) {
        int capacity = list->capacity ? list->capacity * 2 : 128;
        FontFamily *next = realloc(list->families, (size_t)capacity * sizeof *next);
        if (!next) return 0;
        list->families = next;
        list->capacity = capacity;
    }
    wcscpy(list->families[list->count++], name);
    return 1;
}

static int compare_font_names(const void *a, const void *b)
{
    return _wcsicmp((const wchar_t *)a, (const wchar_t *)b);
}

int font_family_list(FontFamily **families)
{
    FontList list = {0};
    LOGFONTW all = {0};
    all.lfCharSet = DEFAULT_CHARSET;
    HDC dc = GetDC(NULL);
    if (dc) {
        EnumFontFamiliesExW(dc, &all, collect_fonts, (LPARAM)&list, 0);
        ReleaseDC(NULL, dc);
    }
    if (list.count > 1)
        qsort(list.families, (size_t)list.count, sizeof *list.families, compare_font_names);
    int unique = 0;
    for (int i = 0; i < list.count; i++)
        if (!unique || _wcsicmp(list.families[i], list.families[unique - 1])) {
            if (unique != i) wcscpy(list.families[unique], list.families[i]);
            unique++;
        }
    *families = list.families;
    return unique;
}

static BOOL CALLBACK load_default(PINIT_ONCE once, PVOID param, PVOID *ctx)
{
    (void)once; (void)param; (void)ctx;
    if (font_available(FONT_PREFERRED)) {
        default_face = FONT_PREFERRED;
        inter_medium = font_available(L"Inter Medium") || register_fonts(209, 209);
        inter_semibold = font_available(L"Inter SemiBold") || register_fonts(210, 210);
    } else if (register_fonts(208, 208)) {
        default_face = FONT_PREFERRED;
        inter_medium = register_fonts(209, 209);
        inter_semibold = register_fonts(210, 210);
    } else if (font_available(FONT_DEFAULT)) default_face = FONT_DEFAULT;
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
    if (!face || !*face || !_wcsicmp(face, L"auto")) {
        for (const wchar_t *p = text; p && *p; p++) {
            unsigned code = (unsigned)*p;
            if ((code >= 0x0600 && code <= 0x06ff) || (code >= 0x0750 && code <= 0x077f) ||
                (code >= 0x0870 && code <= 0x08ff) || (code >= 0xfb50 && code <= 0xfdff) ||
                (code >= 0xfe70 && code <= 0xfeff)) return font_face(FONT_BUILTIN);
        }
    }
    return font_face(face);
}

const wchar_t *font_face_for_weight(const wchar_t *face, int *weight)
{
    if (!face || *weight >= FW_BOLD) return face;
    if (!_wcsicmp(face, FONT_BUILTIN) && registered && *weight >= FW_MEDIUM) {
        const wchar_t *cut = *weight >= FW_SEMIBOLD ? FONT_BUILTIN L" SemiBold" : FONT_BUILTIN L" Medium";
        *weight = FW_NORMAL;
        return cut;
    }
    if (_wcsicmp(face, FONT_PREFERRED)) return face;
    InitOnceExecuteOnce(&default_once, load_default, NULL, NULL);
    if (*weight >= FW_SEMIBOLD && inter_semibold) {
        *weight = FW_NORMAL;
        return L"Inter SemiBold";
    }
    if (*weight >= FW_MEDIUM && *weight < FW_SEMIBOLD && inter_medium) {
        *weight = FW_NORMAL;
        return L"Inter Medium";
    }
    return face;
}
