#include "launchpad/icon_queue.h"
#undef NDEBUG
#include <assert.h>

int main(void)
{
    assert(lp_icon_start(0, 0, false));
    assert(!lp_icon_start(1, 1, true));
    assert(lp_icon_start(1, 2, true));
    assert(!lp_icon_start(1, 8, false));
    assert(!lp_icon_start(2, 24, true));
    assert(lp_icon_before(10, 80, 9, 4, 10));
    assert(!lp_icon_before(9, 1, 10, 80, 10));
    assert(lp_icon_before(10, 1, 10, 3, 10));
    assert(!lp_icon_before(10, 3, 10, 1, 10));
    return 0;
}
