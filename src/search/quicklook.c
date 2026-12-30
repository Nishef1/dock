#include "quicklook.h"
#include "quicklook_model.h"
#include "core/platform.h"
#include "ui/popup.h"
#include <shlobj.h>
#include <shobjidl.h>
#include <shlwapi.h>
#include <exdisp.h>
#include <shlguid.h>
#include <servprov.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum { LOOK_WIDTH = 640, LOOK_HEIGHT = 480, LOOK_HEADER = 46, LOOK_PAD = 16, LOOK_LEAST_WIDTH = 300, LOOK_LEAST_HEIGHT = 160,
       TEXT_BYTES = 128 * 1024 };

typedef struct Look {
    wchar_t  path[QUICKLOOK_PATH], name[QUICKLOOK_NAME];
    QuickLookStep step;
    wchar_t *text;
    int      lines;
    float    scroll;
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

static bool picture_from_bitmap(HBITMAP bitmap, Image *out)
{
    BITMAP info;
    if (!GetObjectW(bitmap, sizeof info, &info) || info.bmWidth <= 0 || info.bmHeight == 0) return false;
    int w = info.bmWidth, h = abs(info.bmHeight);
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
              image_alloc(out, w, h);
    if (dc) ReleaseDC(NULL, dc);
    if (ok) {
        bool translucent = false;
        for (size_t i = 0; i < (size_t)w * (size_t)h && !translucent; i++) translucent = (pixels[i] >> 24) != 0;
        for (size_t i = 0; i < (size_t)w * (size_t)h; i++) out->px[i] = pixels[i] | (translucent ? 0u : 0xff000000u);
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
              picture_from_bitmap(bitmap, out);
    if (bitmap) DeleteObject(bitmap);
    IShellItemImageFactory_Release(factory);
    return ok;
}

static void draw_text(Ui *u, Look *look, float x, float y, float w, float h)
{
    float s = u->s, line = 17.f * s;
    int room = (int)(h / line);
    float by = -3.f * u->wheel + (float)((u->key == VK_DOWN) - (u->key == VK_UP)) +
               (float)((u->key == VK_NEXT) - (u->key == VK_PRIOR)) * (float)(room - 1);
    if (u->key == VK_HOME || u->key == VK_END) by = u->key == VK_END ? (float)look->lines : -(float)look->lines;
    look->scroll = look_scroll(look->scroll, by, look->lines, room);
    const wchar_t *at = look->text;
    for (int skip = (int)look->scroll; skip > 0 && (at = wcschr(at, L'\n')) != NULL; skip--) at++;
    for (int row = 0; row < room && at && *at; row++) {
        wchar_t shown[220];
        at = look_line(at, shown, ARRAYSIZE(shown));
        bool rtl = text_reads_rtl(shown);
        ui_draw_text(u->c, shown, rtl ? x + w : x, y + ((float)row + 0.5f) * line, (int)lroundf(12.f * s), 400,
                     u->th.text, rtl ? UI_RIGHT : UI_LEFT, w);
    }
    if (look->lines > room) {
        float track = (float)room * line, thumb = fmaxf(24.f * s, track * (float)room / (float)look->lines);
        float top = y + (track - thumb) * look->scroll / (float)(look->lines - room);
        canvas_rrect(u->c, x + w + 5.f * s, top, 4.f * s, thumb, 2.f * s, u->th.text3, u->th.text3, 0.f);
    }
}

static void load(Popup *p, float s)
{
    Look *look = p->ctx;
    free(look->text);
    image_free(&look->picture);
    look->text = text_kind(look->path) ? load_text(look->path) : NULL;
    look->lines = look->text ? look_line_count(look->text) : 0;
    look->scroll = 0.f;
    SIZE room = { (LONG)((LOOK_WIDTH - 2 * LOOK_PAD) * s), (LONG)((LOOK_HEIGHT - LOOK_HEADER - LOOK_PAD) * s) };
    bool picture = !look->text && load_picture(look->path, room, &look->picture);
    p->w = picture ? fmaxf(LOOK_LEAST_WIDTH, (float)look->picture.w / s + 2.f * LOOK_PAD) : LOOK_WIDTH;
    p->h = picture ? fmaxf(LOOK_LEAST_HEIGHT, (float)look->picture.h / s + LOOK_HEADER + LOOK_PAD) : LOOK_HEIGHT;
}

static void draw(Popup *p, Ui *u)
{
    Look *look = p->ctx;
    int direction = (u->key == VK_RIGHT) - (u->key == VK_LEFT);
    if (direction && look->step && look->step(direction, look->path, look->name)) load(p, u->s);
    float s = u->s, x = p->ox + LOOK_PAD * s, top = p->oy + LOOK_HEADER * s;
    float w = (p->w - 2.f * LOOK_PAD) * s, h = (p->h - LOOK_HEADER - LOOK_PAD) * s;
    if (ui_round_button(u, 760, p->ox + (UI_INSET_TEXT + 11.f) * s, p->oy + 23.f * s, 11.f * s, GL_CLOSE, false, true) ||
        u->key == VK_SPACE || u->key == VK_RETURN || (u->key == 'Y' && u->key_control)) p->done = true;
    ui_draw_text(u->c, look->name, p->ox + p->w * s * 0.5f, p->oy + 23.f * s, (int)lroundf(13.f * s), 600,
                 u->th.text, UI_CENTER, (p->w - 90.f) * s);
    ui_separator(u, x, p->oy + (LOOK_HEADER - 1.f) * s, w);
    if (look->text) draw_text(u, look, x, top + 6.f * s, w, h - 6.f * s);
    else if (look->picture.px) {
        float pw = (float)look->picture.w, ph = (float)look->picture.h, fit = fminf(1.f, fminf(w / pw, h / ph));
        canvas_image(u->c, &look->picture, roundf(x + (w - pw * fit) * 0.5f), roundf(top + (h - ph * fit) * 0.5f),
                     pw * fit, 1.f, 1.f);
    } else
        ui_draw_text(u->c, L"No preview available", x + w * 0.5f, top + h * 0.5f, (int)lroundf(14.f * s), 500,
                     u->th.text2, UI_CENTER, w);
    u->key = 0;
    u->wheel = 0.f;
}

void quicklook_run(const RECT *anchor, const wchar_t *path, const wchar_t *name, QuickLookStep step)
{
    Look look = { .step = step };
    wcsncpy(look.path, path, ARRAYSIZE(look.path) - 1);
    wcsncpy(look.name, name, ARRAYSIZE(look.name) - 1);
    Popup p = {0};
    p.draw = draw;
    p.ctx = &look;
    p.place = POP_CENTER;
    p.anchor = *anchor;
    p.radius = UI_RADIUS_PANEL;
    p.first_glass = true;
    load(&p, (float)win_dpi(NULL) / 96.f);
    popup_run(&p);
    free(look.text);
    image_free(&look.picture);
    trace("quick look: closed");
}

static bool selected_path(IDispatch *window, HWND wanted, wchar_t path[QUICKLOOK_PATH])
{
    IServiceProvider *services = NULL;
    IShellBrowser *browser = NULL;
    IShellView *view = NULL;
    IFolderView2 *folder = NULL;
    IShellItemArray *items = NULL;
    IShellItem *item = NULL;
    HWND shown = NULL;
    PWSTR name = NULL;
    DWORD count = 0;
    bool ok = SUCCEEDED(IDispatch_QueryInterface(window, &IID_IServiceProvider, (void **)&services)) &&
              SUCCEEDED(IServiceProvider_QueryService(services, &SID_STopLevelBrowser, &IID_IShellBrowser,
                                                      (void **)&browser)) &&
              SUCCEEDED(IShellBrowser_QueryActiveShellView(browser, &view)) &&
              SUCCEEDED(IShellView_GetWindow(view, &shown)) && shown == wanted &&
              SUCCEEDED(IShellView_QueryInterface(view, &IID_IFolderView2, (void **)&folder)) &&
              IFolderView2_GetSelection(folder, FALSE, &items) == S_OK &&
              SUCCEEDED(IShellItemArray_GetCount(items, &count)) && count &&
              SUCCEEDED(IShellItemArray_GetItemAt(items, 0, &item)) &&
              SUCCEEDED(IShellItem_GetDisplayName(item, SIGDN_FILESYSPATH, &name)) &&
              wcslen(name) < QUICKLOOK_PATH;
    if (ok) wcscpy(path, name);
    CoTaskMemFree(name);
    if (item) IShellItem_Release(item);
    if (items) IShellItemArray_Release(items);
    if (folder) IFolderView2_Release(folder);
    if (view) IShellView_Release(view);
    if (browser) IShellBrowser_Release(browser);
    if (services) IServiceProvider_Release(services);
    return ok;
}

static bool explorer_selection(HWND view, wchar_t path[QUICKLOOK_PATH])
{
    IShellWindows *windows = NULL;
    if (FAILED(CoCreateInstance(&CLSID_ShellWindows, NULL, CLSCTX_ALL, &IID_IShellWindows, (void **)&windows)))
        return false;
    long count = 0, hwnd = 0;
    bool found = false;
    IShellWindows_get_Count(windows, &count);
    for (long i = -1; i < count && !found; i++) {
        IDispatch *window = NULL;
        VARIANT index = { .vt = VT_I4, .lVal = i }, desktop = { .vt = VT_I4, .lVal = CSIDL_DESKTOP }, none = {0};
        HRESULT got = i < 0 ? IShellWindows_FindWindowSW(windows, &desktop, &none, SWC_DESKTOP, &hwnd,
                                                         SWFO_NEEDDISPATCH, &window)
                            : IShellWindows_Item(windows, index, &window);
        if (got != S_OK || !window) continue;
        found = selected_path(window, view, path);
        IDispatch_Release(window);
    }
    IShellWindows_Release(windows);
    return found;
}

bool quicklook_explorer(HWND view)
{
    wchar_t path[QUICKLOOK_PATH];
    bool ready = IsWindow(view) && !IsHungAppWindow(GetAncestor(view, GA_ROOT)) && explorer_selection(view, path);
    trace("quick look: explorer selection ready=%d", ready);
    if (!ready) return false;
    MONITORINFO monitor = { .cbSize = sizeof monitor };
    GetMonitorInfoW(MonitorFromWindow(view, MONITOR_DEFAULTTONEAREST), &monitor);
    quicklook_run(&monitor.rcWork, path, PathFindFileNameW(path), NULL);
    return true;
}
