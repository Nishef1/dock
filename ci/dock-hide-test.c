#include "dock/hide_policy.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
int main(void)
{
    HideRect bottom={-900, 1030, -260, 1080};
    HideRect small={-1420,100,-1000,1080}, crossing={-1000,120,-400,1050};
    HideRect touch={-900,500,-260,1030}, edge={-900,500,-260,1032};
    assert(!hide_intersects(bottom,small,2));
    assert(hide_intersects(bottom,crossing,2));
    assert(!hide_intersects(bottom,touch,2));
    assert(hide_intersects(bottom,edge,2));
    assert(!hide_intersects(bottom,edge,3));
    assert(hide_intersects((HideRect){3810,420,3840,1710},(HideRect){2700,300,3840,650},4));
    assert(hide_requested(false,true,false,true));
    assert(!hide_requested(false,true,true,true));
    assert(!hide_requested(false,true,false,false));
    assert(hide_requested(true,false,true,false));
    assert(hide_defer_capture(true, true, false));
    assert(hide_defer_capture(true, false, true));
    assert(!hide_defer_capture(true, false, false));
    assert(!hide_defer_capture(false, true, false));
    assert(!hide_defer_capture(false, false, true));
    assert(taskbar_autohide_action(true, false, false) == TASKBAR_ENABLE);
    assert(taskbar_autohide_action(true, false, true) == TASKBAR_LEAVE);
    assert(taskbar_autohide_action(true, true, true) == TASKBAR_LEAVE);
    assert(taskbar_autohide_action(true, true, false) == TASKBAR_ENABLE);
    assert(taskbar_autohide_action(false, true, true) == TASKBAR_RESTORE);
    assert(taskbar_autohide_action(false, true, false) == TASKBAR_LEAVE);
    assert(taskbar_autohide_action(false, false, true) == TASKBAR_LEAVE);
    assert(taskbar_autohide_action(false, false, false) == TASKBAR_LEAVE);
    assert(hover_preview_delay_left(2500, 1000) == 1500);
    assert(hover_preview_delay_left(2500, 2499) == 1);
    assert(hover_preview_delay_left(2500, 2500) == 0);
    assert(hover_preview_delay_left(2500, 2550) == 0);
    return 0;
}
