#include "ui/menu_geometry.h"
#include "system/memory_devices.h"
#include "system/cpu_model.h"
#include <string.h>
#include <stdbool.h>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>

int main(void)
{
    float usage = cpu_process_pct(5000000, 10000000, 1000, 16);
    assert(usage > 3.12f && usage < 3.13f);
    assert(cpu_process_pct(20, 10, 1000, 16) < 0.f);
    assert(cpu_process_pct(10, 15, 0, 16) < 0.f);
    assert(menu_visible_offset(100, 26, 0, 80, 200) == 46);
    assert(menu_visible_offset(15, 26, 46, 80, 200) == 15);
    assert(menu_visible_offset(190, 26, 0, 80, 200) == 120);
    assert(menu_scroll_limit(80, 50) == 0);
    assert(menu_tail_center(2, 200, 26) == 26);
    assert(menu_tail_center(199, 200, 26) == 174);
    assert(menu_tail_center(15, 30, 26) == 15);
    assert(menu_tail_width(8, 8, 7) == 0);
    assert(menu_tail_width(4, 8, 8) == 4);
    assert(menu_bar_separation(8.f, true, 0.f, 40.f) == 4.f);
    assert(menu_bar_separation(12.f, true, 0.f, 40.f) == 6.f);
    assert(menu_bar_separation(8.f, false, 0.f, 40.f) == 0.f);
    assert(menu_bar_separation(8.f, false, 3.f, 40.f) == 3.f);
    assert(menu_bar_separation(8.f, true, 3.f, 3.f) == 0.f);
    uint8_t firmware[48] = {0};
    firmware[4] = 40;
    firmware[8] = 17; firmware[9] = 34;
    firmware[21] = 32;    /* 8 GiB */
    firmware[24] = 1;    /* locator string */
    firmware[31] = 2;    /* vendor string */
    firmware[40] = 0x80; firmware[41] = 0x0c;    /* 3200 MT/s */
    memcpy(firmware + 42, "A\0B\0\0", 6);
    MemoryDevice dimm[2];
    assert(memory_devices(firmware, sizeof firmware, dimm, 2) == 1);
    assert(dimm[0].bytes == (UINT64_C(8) << 30) && dimm[0].speed == 3200);
    assert(!strcmp(dimm[0].locator, "A") && !strcmp(dimm[0].vendor, "B"));
    assert(memory_devices(firmware, sizeof firmware - 1, dimm, 2) == 0);
    firmware[9] = 3;
    assert(memory_devices(firmware, sizeof firmware, dimm, 2) == 0);
    puts("Menu scrolling, selected row visibility and arrow bounds passed.");
    return 0;
}
