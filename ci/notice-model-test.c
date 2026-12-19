#include "ui/notice_model.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
int main(void)
{
    const NoticePose start = notice_pose(0.f, false);
    const NoticePose half = notice_pose(0.5f, false);
    const NoticePose final = notice_pose(1.f, false);
    assert(start.opacity == 0.f && start.shift == 1.f);
    assert(half.opacity > .5f && half.shift < .5f);
    assert(final.opacity == 1.f && final.shift == 0.f);
    const NoticePose close = notice_pose(1.f, true);
    assert(close.opacity == 0.f && close.shift == 1.f);
    assert(notice_pose(-5.f, false).opacity == 0.f);
    assert(notice_pose(8.f, true).opacity == 0.f);
    assert(notice_new_volumes(0x10u, 0x30u, false) == 0x20u);
    assert(notice_new_volumes(0, 0x30u, true) == 0);
    assert(notice_new_volumes(0, UINT32_MAX, false) == UINT32_C(0x03ffffff));
    return 0;
}
