#include "ui/menu_geometry.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>

int main(void)
{
    assert(menu_visible_offset(100, 26, 0, 80, 200) == 46);
    assert(menu_visible_offset(15, 26, 46, 80, 200) == 15);
    assert(menu_visible_offset(190, 26, 0, 80, 200) == 120);
    assert(menu_scroll_limit(80, 50) == 0);
    assert(menu_tail_center(2, 200, 26) == 26);
    assert(menu_tail_center(199, 200, 26) == 174);
    assert(menu_tail_center(15, 30, 26) == 15);
    assert(menu_tail_width(8, 8, 7) == 0);
    assert(menu_tail_width(4, 8, 8) == 4);
    puts("Menu scrolling, selected row visibility and arrow bounds passed.");
    return 0;
}
