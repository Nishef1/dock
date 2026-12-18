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
    assert(!tray_pixels(bg, px));
    assert(px[0] == 0);
    bg[(TRAY_PX / 2) * TRAY_PX + TRAY_PX / 2] = 0xffcc0011u;
    assert(tray_pixels(bg, px));
    assert((px[(TRAY_PX / 2) * TRAY_PX + TRAY_PX / 2] >> 24) == 255);
    assert(px[0] == 0);
    puts("Tray pixels preserve a coloured icon and omit empty background.");
    return 0;
}
