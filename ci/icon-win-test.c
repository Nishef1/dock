#include "ui/icons.h"
#include "ui/icons_data.h"
#include "core/platform.h"
#include "render/icon_source.h"
#include "render/font.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static wchar_t overrides[PATH_CAP];

bool app_data_path(const wchar_t *relative, wchar_t out[PATH_CAP])
{
    if (!relative || wcscmp(relative, L"Icons") || !overrides[0]) return false;
    wcscpy(out, overrides);
    return true;
}

static void put_svg(const wchar_t *name, const char *svg)
{
    wchar_t path[PATH_CAP];
    assert(swprintf(path, ARRAYSIZE(path), L"%ls\\%ls", overrides, name) > 0);
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    assert(f != INVALID_HANDLE_VALUE);
    DWORD done = 0, size = (DWORD)strlen(svg);
    assert(WriteFile(f, svg, size, &done, NULL) && done == size);
    CloseHandle(f);
}

static void test_overrides(void)
{
    wchar_t temp[MAX_PATH];
    assert(GetTempPathW(ARRAYSIZE(temp), temp));
    assert(swprintf(overrides, ARRAYSIZE(overrides), L"%lsLiteDockIconTest-%lu", temp, (unsigned long)GetCurrentProcessId()) > 0);
    assert(CreateDirectoryW(overrides, NULL));
    const char *square = "<svg width='16' height='16' xmlns='http://www.w3.org/2000/svg'><rect width='16' height='16'/></svg>";
    put_svg(L"sfChevronDown.svg", square);
    put_svg(L"E70E.svg", square);
    put_svg(L"sfPlus.svg", "not an svg");
    put_svg(L"sfMagnifyingglass.svg",
            "<svg width='8' height='16' xmlns='http://www.w3.org/2000/svg'><rect width='8' height='16'/></svg>");
    Mask m = {0};
    assert(icon_mask(0xE70D, 16, &m) && m.a[17] > 220);
    free(m.a);
    assert(icon_mask(0xE70E, 16, &m) && m.a[17] > 220);
    free(m.a);
    assert(icon_mask(0xE710, 16, &m) && m.a[17] < 12 && m.a[8*16+8] > 20);
    free(m.a);
    assert(icon_mask(0xE721, 16, &m) && m.a[2*16] == 0 && m.a[2*16+8] > 220 && m.a[14*16+8] > 220);
    free(m.a);
    const wchar_t *names[] = {L"sfChevronDown.svg", L"E70E.svg", L"sfPlus.svg", L"sfMagnifyingglass.svg"};
    for (unsigned i = 0; i < ARRAYSIZE(names); i++) {
        wchar_t path[PATH_CAP];
        swprintf(path, ARRAYSIZE(path), L"%ls\\%ls", overrides, names[i]);
        DeleteFileW(path);
    }
    RemoveDirectoryW(overrides);
    puts("Local icon filename aliases, numeric overrides and malformed-SVG fallback passed.");
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--embedded")) {
        assert(kIconSvgCount > 0);
        for (int i = 0; i < kIconSvgCount; i++) {
            Mask m = {0};
            assert(icon_mask(kIconSvgs[i].code, 32, &m));
            int visible = 0;
            for (int j = 0; j < 32 * 32; j++) visible |= m.a[j];
            assert(visible);
            free(m.a);
        }
        printf("Rendered %d embedded icons without local files.\n", kIconSvgCount);
        return 0;
    }
    test_overrides();
    BITMAPINFO bi = {0};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = 16;
    bi.bmiHeader.biHeight = -16;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    void *bits = NULL;
    HBITMAP colour = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, &bits, NULL, 0);
    BYTE mask_bits[32] = {0};
    HBITMAP mask = CreateBitmap(16, 16, 1, 1, mask_bits);
    assert(colour && bits && mask);
    uint32_t *p = bits;
    for (int i = 0; i < 256; i++) p[i] = i % 16 < 5 ? 0 : i % 16 < 10 ? 0x80000080u : 0xff20a0f0u;
    ICONINFO info = {0};
    info.fIcon = TRUE;
    info.hbmColor = colour;
    info.hbmMask = mask;
    HICON ico = CreateIconIndirect(&info);
    assert(ico);
    Image rendered;
    assert(icon_render_hicon(ico, &rendered));
    assert(rendered.w == 16 && rendered.h == 16);
    assert(rendered.px[128] == 0);
    assert((rendered.px[135] >> 24) >= 126 && (rendered.px[135] >> 24) <= 129);
    assert(rendered.px[140] == 0xff20a0f0u);
    free(rendered.px);
    DestroyIcon(ico);
    DeleteObject(mask);
    DeleteObject(colour);
    puts("Native Windows HICON render preserved transparency, alpha and colour.");
    FontFamily *fonts = NULL;
    int count = font_family_list(&fonts);
    assert(fonts && count > 0);
    for (int i = 0; i < count; i++) {
        assert(fonts[i][0] && fonts[i][0] != L'@');
        if (i) assert(_wcsicmp(fonts[i - 1], fonts[i]) < 0);
    }
    free(fonts);
    puts("Installed Windows font families were enumerated in order without duplicates.");
    return 0;
}
