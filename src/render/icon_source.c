#include "icon_source.h"
#include "icon_alpha.h"
#include <stdlib.h>
#include <string.h>

bool icon_render_hicon(HICON h, Image *out)
{
    *out = (Image){0};
    ICONINFO ii;
    if (!GetIconInfo(h, &ii)) return false;
    BITMAP size = {0};
    HBITMAP source = ii.hbmColor ? ii.hbmColor : ii.hbmMask;
    bool got_size = source && GetObject(source, sizeof size, &size);
    int w = size.bmWidth, hgt = ii.hbmColor ? size.bmHeight : size.bmHeight / 2;
    if (ii.hbmColor) DeleteObject(ii.hbmColor);
    if (ii.hbmMask) DeleteObject(ii.hbmMask);
    if (!got_size || w < 1 || hgt < 1 || w > 512 || hgt > 512) return false;

    HDC dc = CreateCompatibleDC(NULL);
    if (!dc) return false;
    BITMAPINFO bi = {0};
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = -hgt;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void *mapped = NULL;
    HBITMAP bmp = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, &mapped, NULL, 0);
    HGDIOBJ old = bmp ? SelectObject(dc, bmp) : NULL;
    size_t n = (size_t)w * (size_t)hgt;
    uint32_t *black = old && old != HGDI_ERROR ? image_pixels_alloc(n, false) : NULL;
    bool visible = false;
    if (black && mapped) {
        memset(mapped, 0, n * sizeof *black);
        bool ok = DrawIconEx(dc, 0, 0, h, w, hgt, 0, NULL, DI_NORMAL | DI_NOMIRROR) != 0;
        if (ok) {
            GdiFlush();
            memcpy(black, mapped, n * sizeof *black);
            memset(mapped, 255, n * sizeof *black);
            ok = DrawIconEx(dc, 0, 0, h, w, hgt, 0, NULL, DI_NORMAL | DI_NOMIRROR) != 0;
            GdiFlush();
        }
        if (ok) {
            const uint32_t *white = mapped;
            for (size_t i = 0; i < n; i++) {
                black[i] = icon_alpha(black[i], white[i]);
                visible |= (black[i] >> 24) != 0;
            }
        }
    }
    if (old && old != HGDI_ERROR) SelectObject(dc, old);
    if (bmp) DeleteObject(bmp);
    DeleteDC(dc);
    if (visible) *out = (Image){w, hgt, black};
    else image_pixels_free(black, n);
    return visible;
}
