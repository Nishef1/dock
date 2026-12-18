#include "system/tray_pixels.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>

int main(void)
{
    uint32_t bg[TRAY_PX * TRAY_PX], px[TRAY_PX * TRAY_PX];
    for (int i = 0; i < TRAY_PX * TRAY_PX; i++) bg[i] = 0xffccccccu;
    assert(!tray_pixels(bg, TRAY_PX, px));
    assert(px[0] == 0);
    /* an opaque glyph pixel: alpha 255 keeps the icon's own colour exactly,
       without the taskbar blend mixed in */
    bg[(TRAY_PX / 2) * TRAY_PX + TRAY_PX / 2] = 0xff000011u;
    assert(tray_pixels(bg, TRAY_PX, px));
    int c = (TRAY_PX / 2) * TRAY_PX + TRAY_PX / 2;
    assert((px[c] >> 24) == 255);
    assert((px[c] & 0x00ffffffu) == 0x000011u); /* icon's own colour, not taskbar-blended */
    assert(px[0] == 0);
    /* the same capture read at native size: rows of out pack at stride n */
    bg[3 * TRAY_PX + 3] = 0xff000011u;
    assert(tray_pixels(bg, 8, px));
    assert((px[3 * 8 + 3] >> 24) == 255);
    assert(px[0] == 0);
    puts("Tray pixels preserve a coloured icon and omit empty background.");
    return 0;
}