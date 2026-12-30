#include "dock/bin_model.h"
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
    assert(taskbar_window_action(true, true, false) == TASKBAR_WINDOW_HIDE);
    assert(taskbar_window_action(true, false, false) == TASKBAR_WINDOW_LEAVE);
    assert(taskbar_window_action(false, false, true) == TASKBAR_WINDOW_SHOW);
    assert(taskbar_window_action(false, false, false) == TASKBAR_WINDOW_LEAVE);
    assert(taskbar_window_action(true, false, true) == TASKBAR_WINDOW_LEAVE);
    assert(taskbar_autohide_action(true, false, false) == TASKBAR_ENABLE);
    assert(taskbar_autohide_action(true, false, true) == TASKBAR_LEAVE);
    assert(taskbar_autohide_action(true, true, true) == TASKBAR_LEAVE);
    assert(taskbar_autohide_action(true, true, false) == TASKBAR_ENABLE);
    assert(taskbar_autohide_action(false, true, true) == TASKBAR_RESTORE);
    assert(taskbar_autohide_action(false, true, false) == TASKBAR_LEAVE);
    assert(taskbar_autohide_action(false, false, true) == TASKBAR_LEAVE);
    assert(taskbar_autohide_action(false, false, false) == TASKBAR_LEAVE);
    assert(hover_icon(false, 26.f, 40.f, 52.f, 18.f, 48.f, 80.f));
    assert(!hover_icon(false, 26.f, 67.f, 52.f, 18.f, 48.f, 80.f));
    assert(!hover_icon(false, 26.f, 17.f, 52.f, 18.f, 48.f, 80.f));
    assert(!hover_icon(false, 1.f, 40.f, 52.f, 18.f, 48.f, 80.f));
    assert(hover_icon(true, 26.f, 90.f, 84.f, 18.f, 80.f, 80.f));
    assert(hover_icon(true, 1.f, 10.f, 84.f, 18.f, 80.f, 80.f));
    assert(!hover_icon(true, 26.f, 98.f, 84.f, 18.f, 80.f, 80.f));
    assert(hover_preview_dismiss(true, true, false));
    assert(!hover_preview_dismiss(true, true, true));
    assert(!hover_preview_dismiss(true, false, false));
    assert(!hover_preview_dismiss(false, true, false));
    assert(hover_preview_delay_left(2500, 1000) == 1500);
    assert(hover_preview_delay_left(2500, 2499) == 1);
    assert(hover_preview_delay_left(2500, 2500) == 0);
    assert(hover_preview_delay_left(2500, 2550) == 0);
    HideRect monitor = {-1920, 0, 0, 1080};
    HideRect shelf = {-1250, 960, -670, 1040};
    assert(hide_edge_hit(shelf, monitor, HIDE_EDGE_BOTTOM, -950, 1079, 4));
    assert(hide_edge_hit(shelf, monitor, HIDE_EDGE_BOTTOM, -950, 1039, 4));
    assert(!hide_edge_hit(shelf, monitor, HIDE_EDGE_BOTTOM, -950, 1060, 4));
    assert(!hide_edge_hit(shelf, monitor, HIDE_EDGE_BOTTOM, -650, 1079, 4));
    assert(!hide_edge_hit(shelf, monitor, HIDE_EDGE_BOTTOM, 50, 1079, 4));
    assert(hide_edge_hit((HideRect){-1900,300,-1810,700}, monitor, HIDE_EDGE_LEFT, -1920,500,4));
    assert(hide_edge_hit((HideRect){-120,300,-40,700}, monitor, HIDE_EDGE_RIGHT, -41,500,4));
    BinProbe bin = {0};
    uint32_t generation;
    assert(bin_probe_request(&bin));
    assert(!bin_probe_request(&bin));
    assert(bin_probe_start(&bin, &generation) && generation == 2);
    assert(!bin_probe_request(&bin) && bin.pending);
    assert(!bin_probe_start(&bin, &generation));
    assert(!bin_probe_finish(&bin, generation));
    assert(bin_probe_start(&bin, &generation) && generation == 3);
    assert(bin_probe_finish(&bin, generation));
    assert(bin_probe_request(&bin));
    assert(bin_probe_start(&bin, &generation));
    bin_probe_cancel(&bin);
    assert(!bin_probe_finish(&bin, generation) && !bin.pending);
    return 0;
}
