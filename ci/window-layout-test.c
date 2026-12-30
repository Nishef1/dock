#include "menubar/window_layout.h"
#include <stdio.h>

static int failures;

#define CHECK(condition) do { if (!(condition)) { printf("window-layout:%d failed\n", __LINE__); failures++; } } while (0)

static int same(RECT rc, LONG left, LONG top, LONG right, LONG bottom)
{
    return rc.left == left && rc.top == top && rc.right == right && rc.bottom == bottom;
}

int main(void)
{
    RECT work = { 100, 40, 1101, 1041 };
    RECT current = { 200, 100, 600, 400 };

    CHECK(same(window_layout_rect(LAYOUT_LEFT, work, current), 100, 40, 600, 1041));
    CHECK(same(window_layout_rect(LAYOUT_RIGHT, work, current), 600, 40, 1101, 1041));
    CHECK(same(window_layout_rect(LAYOUT_TOP, work, current), 100, 40, 1101, 540));
    CHECK(same(window_layout_rect(LAYOUT_BOTTOM, work, current), 100, 540, 1101, 1041));
    CHECK(same(window_layout_rect(LAYOUT_TOP_LEFT, work, current), 100, 40, 600, 540));
    CHECK(same(window_layout_rect(LAYOUT_BOTTOM_RIGHT, work, current), 600, 540, 1101, 1041));
    CHECK(same(window_layout_rect(LAYOUT_FILL, work, current), 100, 40, 1101, 1041));
    CHECK(same(window_layout_rect(LAYOUT_CENTER, work, current), 400, 390, 800, 690));
    RECT large = { 0, 0, 3000, 2000 };
    CHECK(same(window_layout_rect(LAYOUT_CENTER, work, large), 100, 40, 1101, 1041));

    RECT cells[ARRANGE_MAX];
    CHECK(window_layout_arrange(ARRANGE_THIRDS, work, 1, cells) == 0);
    CHECK(window_layout_arrange(ARRANGE_THIRDS, work, 5, cells) == 3);
    CHECK(cells[0].right == cells[1].left && cells[1].right == cells[2].left);
    CHECK(cells[0].left == work.left && cells[2].right == work.right);
    CHECK(window_layout_arrange(ARRANGE_SIDE, work, 2, cells) == 2);
    CHECK(same(cells[1], 600, 40, 1101, 1041));
    CHECK(window_layout_arrange(ARRANGE_SIDE, work, 3, cells) == 3);
    CHECK(same(cells[0], 100, 40, 600, 1041));
    CHECK(same(cells[1], 600, 40, 1101, 540));
    CHECK(same(cells[2], 600, 540, 1101, 1041));

    RECT from = { 0, 0, 1000, 800 }, to = { 1000, 0, 3000, 1600 };
    RECT half = { 500, 0, 1000, 800 };
    CHECK(same(window_layout_transfer(half, from, to), 2000, 0, 3000, 1600));
    RECT outside = { 900, 700, 1300, 1100 };
    RECT moved = window_layout_transfer(outside, from, to);
    CHECK(moved.right <= to.right && moved.bottom <= to.bottom && moved.left >= to.left && moved.top >= to.top);
    RECT empty = { 0, 0, 0, 0 };
    CHECK(same(window_layout_transfer(half, empty, to), 1000, 0, 3000, 1600));

    return failures ? 1 : 0;
}
