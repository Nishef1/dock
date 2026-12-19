#include "font.h"
#include <wchar.h>

static INIT_ONCE font_once = INIT_ONCE_STATIC_INIT;
static bool registered;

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

const wchar_t *font_face(const wchar_t *face)
{
    if (face && *face && _wcsicmp(face, L"auto") && _wcsicmp(face, FONT_BUILTIN))
        return face;
    InitOnceExecuteOnce(&font_once, load_font, NULL, NULL);
    return registered ? FONT_BUILTIN : L"Segoe UI";
}
