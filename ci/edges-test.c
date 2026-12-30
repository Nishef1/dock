#include "app/edges_model.h"
#include <stdio.h>

static int failures;

#define CHECK(condition) do { if (!(condition)) { printf("edges:%d failed: %s\n", __LINE__, #condition); failures++; } } while (0)

int main(void)
{
    const RECT monitors[2] = { { 0, 0, 1920, 1080 }, { -1280, 200, 0, 1224 } };
    CHECK(edge_monitor_at(monitors, 2, (POINT){ 10, 10 }) == 0);
    CHECK(edge_monitor_at(monitors, 2, (POINT){ -1, 300 }) == 1);
    CHECK(edge_monitor_at(monitors, 2, (POINT){ -1, 100 }) == -1);

    CHECK(edge_corner_at(monitors[0], (POINT){ 0, 0 }) == 1);
    CHECK(edge_corner_at(monitors[0], (POINT){ 1919, 1 }) == 2);
    CHECK(edge_corner_at(monitors[1], (POINT){ -1280, 1223 }) == 3);
    CHECK(edge_corner_at(monitors[1], (POINT){ -1, 1223 }) == 4);
    CHECK(edge_corner_at(monitors[1], (POINT){ -640, 1223 }) == 0);

    CHECK(edge_calls_dock(monitors[1], monitors[0], HIDE_EDGE_BOTTOM, (POINT){ -640, 1223 }));
    CHECK(!edge_calls_dock(monitors[1], monitors[0], HIDE_EDGE_BOTTOM, (POINT){ -640, 1200 }));
    CHECK(!edge_calls_dock(monitors[1], monitors[0], HIDE_EDGE_BOTTOM, (POINT){ -1280, 1223 }));
    CHECK(!edge_calls_dock(monitors[0], monitors[0], HIDE_EDGE_BOTTOM, (POINT){ 900, 1079 }));
    CHECK(edge_calls_dock(monitors[1], monitors[0], HIDE_EDGE_LEFT, (POINT){ -1280, 700 }));
    CHECK(edge_calls_dock(monitors[1], monitors[0], HIDE_EDGE_RIGHT, (POINT){ -1, 700 }));
    return failures ? 1 : 0;
}
