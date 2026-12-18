#include "render/icon_alpha.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>

int main(void)
{
    assert(icon_alpha(0, 0xffffffu) == 0);
    assert(icon_alpha(0x00417abcu, 0x00417abcu) == 0xff417abcu);
    assert(icon_alpha(0x00004080u, 0x007fbfffu) == 0x80004080u);
    assert(icon_alpha(0x00000000u, 0x00000000u) == 0xff000000u);
    assert(icon_alpha(0x00ffffffu, 0x00000000u) == 0xffffffffu);
    puts("Visible, transparent, half-alpha and monochrome XOR icon pixels passed.");
    return 0;
}
