#include "quicklook.h"
#include "core/platform.h"
#include "ui/popup.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum { LOOK_WIDTH = 640, LOOK_HEIGHT = 480, LOOK_HEADER = 46, LOOK_PAD = 16, TEXT_BYTES = 16 * 1024 };

typedef struct Look {
    const wchar_t *name;
    wchar_t *text;
    Image    picture;
} Look;

static bool text_kind(const wchar_t *path)
{
    static const wchar_t *const kinds[] = {
        L".txt", L".md", L".log", L".ini", L".cfg", L".conf", L".json", L".xml", L".yaml", L".yml", L".toml",
        L".csv", L".c", L".h", L".cpp", L".hpp", L".cs", L".go", L".rs", L".py", L".js", L".ts", L".tsx",
        L".jsx", L".java", L".kt", L".sh", L".ps1", L".bat", L".cmd", L".css", L".html", L".sql", L".cmake",
    };
    const wchar_t *dot = wcsrchr(path, L'.');
    for (size_t i = 0; dot && i < ARRAYSIZE(kinds); i++)
        if (!_wcsicmp(dot, kinds[i])) return true;
    return false;
}

static wchar_t *load_text(const wchar_t *path)
{
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return NULL;
    unsigned char *bytes = calloc(TEXT_BYTES + 2, 1);
    wchar_t *text = calloc(TEXT_BYTES + 1, sizeof *text);
    DWORD got = 0;
    bool ok = bytes && text && ReadFile(file, bytes, TEXT_BYTES, &got, NULL) && got;
    CloseHandle(file);
    if (ok && got >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE)
        memcpy(text, bytes + 2, (got - 2) & ~1u);
    else if (ok && !memchr(bytes, 0, got)) {
        int skip = got >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF ? 3 : 0;
        ok = MultiByteToWideChar(CP_UTF8, 0, (const char *)bytes + skip, (int)got - skip, text, TEXT_BYTES) > 0;
    } else ok = false;
    free(bytes);
    if (ok) return text;
    free(text);
    return NULL;
}

static bool square_from_bitmap(HBITMAP bitmap, Image *out)
{
    BITMAP info;
    if (!GetObjectW(bitmap, sizeof info, &info) || info.bmWidth <= 0 || info.bmHeight == 0) return false;
    int w = info.bmWidth, h = abs(info.bmHeight), side = w > h ? w : h;
    uint32_t *pixels = malloc((size_t)w * (size_t)h * sizeof *pixels);
    BITMAPINFO format = {0};
    format.bmiHeader.biSize = sizeof format.bmiHeader;
    format.bmiHeader.biWidth = w;
    format.bmiHeader.biHeight = -h;
    format.bmiHeader.biPlanes = 1;
    format.bmiHeader.biBitCount = 32;
    format.bmiHeader.biCompression = BI_RGB;
    HDC dc = GetDC(NULL);
    bool ok = pixels && dc && GetDIBits(dc, bitmap, 0, (UINT)h, pixels, &format, DIB_RGB_COLORS) == h &&
              image_alloc(out, side, side);
    if (dc) ReleaseDC(NULL, dc);
    if (ok) {
        bool translucent = false;
        for (size_t i = 0; i < (size_t)w * (size_t)h && !translucent; i++) translucent = (pixels[i] >> 24) != 0;
        for (int y = 0; y < h; y++) {
            uint32_t *row = out->px + (size_t)((side - h) / 2 + y) * (size_t)side + (side - w) / 2;
            for (int x = 0; x < w; x++)
                row[x] = pixels[(size_t)y * (size_t)w + (size_t)x] | (translucent ? 0u : 0xff000000u);
        }
    }
    free(pixels);
    return ok;
}

static bool load_picture(const wchar_t *path, SIZE room, Image *out)
{
    static const IID factory_id = {0xbcc18b79,0xba16,0x442f,{0x80,0xc4,0x8a,0x59,0xc3,0x0c,0x46,0x3b}};
    IShellItemImageFactory *factory = NULL;
    if (FAILED(SHCreateItemFromParsingName(path, NULL, &factory_id, (void **)&factory)) || !factory) return false;
    HBITMAP bitmap = NULL;
    bool ok = SUCCEEDED(IShellItemImageFactory_GetImage(factory, room, SIIGBF_RESIZETOFIT, &bitmap)) && bitmap &&
              square_from_bitmap(bitmap, out);
    if (bitmap) DeleteObject(bitmap);
    IShellItemImageFactory_Release(factory);
    return ok;
}

static void draw_text(Ui *u, wchar_t *text, float x, float y, float w, float h)
{
    float s = u->s, line = 17.f * s;
    int room = (int)(h / line);
    const wchar_t *at = text;
    for (int row = 0; row < room && *at; row++) {
        wchar_t shown[220];
        int n = 0;
        while (*at && *at != L'\n') {
            if (*at == L'\t') for (int i = 0; i < 4 && n < (int)ARRAYSIZE(shown) - 1; i++) shown[n++] = L' ';
            else if (*at != L'\r' && n < (int)ARRAYSIZE(shown) - 1) shown[n++] = *at;
            at++;
        }
        if (*at) at++;
        shown[n] = 0;
        if (n) ui_draw_text(u->c, shown, x, y + ((float)row + 0.5f) * line, (int)lroundf(12.f * s), 400,
                            u->th.text, UI_LEFT, w);
    }
}

static void draw(Popup *p, Ui *u)
{
    Look *look = p->ctx;
    float s = u->s, x = p->ox + LOOK_PAD * s, top = p->oy + LOOK_HEADER * s;
    float w = (p->w - 2.f * LOOK_PAD) * s, h = (p->h - LOOK_HEADER - LOOK_PAD) * s;
    if (ui_round_button(u, 760, p->ox + 26.f * s, p->oy + 23.f * s, 11.f * s, GL_CLOSE, false, true) ||
        u->key == VK_SPACE || u->key == VK_RETURN || (u->key == 'Y' && u->key_control)) p->done = true;
    ui_draw_text(u->c, look->name, p->ox + p->w * s * 0.5f, p->oy + 23.f * s, (int)lroundf(13.f * s), 600,
                 u->th.text, UI_CENTER, (p->w - 90.f) * s);
    ui_separator(u, x, p->oy + (LOOK_HEADER - 1.f) * s, w);
    if (look->text) draw_text(u, look->text, x, top + 6.f * s, w, h - 6.f * s);
    else if (look->picture.px) {
        float side = (float)look->picture.w;
        canvas_image(u->c, &look->picture, roundf(x + (w - side) * 0.5f), roundf(top + (h - side) * 0.5f),
                     side, 1.f, 1.f);
    } else
        ui_draw_text(u->c, L"No preview available", x + w * 0.5f, top + h * 0.5f, (int)lroundf(14.f * s), 500,
                     u->th.text2, UI_CENTER, w);
}

void quicklook_run(const RECT *anchor, const wchar_t *path, const wchar_t *name)
{
    float s = (float)win_dpi(NULL) / 96.f;
    Look look = { .name = name };
    if (text_kind(path)) look.text = load_text(path);
    SIZE room = { (LONG)((LOOK_WIDTH - 2 * LOOK_PAD) * s), (LONG)((LOOK_HEIGHT - LOOK_HEADER - LOOK_PAD) * s) };
    if (!look.text) load_picture(path, room, &look.picture);
    Popup p = {0};
    p.draw = draw;
    p.ctx = &look;
    p.place = POP_CENTER;
    p.anchor = *anchor;
    p.w = LOOK_WIDTH;
    p.h = LOOK_HEIGHT;
    p.radius = 22.f;
    p.first_glass = true;
    popup_run(&p);
    free(look.text);
    image_free(&look.picture);
    trace("quick look: closed");
}
