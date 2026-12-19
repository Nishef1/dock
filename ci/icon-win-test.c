#include "render/icon_source.h"
#include "render/font.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

int main(void)
{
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
