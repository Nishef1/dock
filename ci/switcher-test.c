#include "ui/switcher_model.h"
#include <stdio.h>

static int failures;

#define CHECK(condition) do { if (!(condition)) { printf("switcher:%d failed\n", __LINE__); failures++; } } while (0)

int main(void)
{
    uintptr_t recent[3] = {0};
    int count = 0;
    switcher_note(recent, &count, 3, 10);
    switcher_note(recent, &count, 3, 20);
    switcher_note(recent, &count, 3, 10);
    CHECK(count == 2 && recent[0] == 10 && recent[1] == 20);
    switcher_note(recent, &count, 3, 30);
    switcher_note(recent, &count, 3, 40);
    CHECK(count == 3 && recent[0] == 40 && recent[1] == 30 && recent[2] == 10);
    switcher_note(recent, &count, 3, 0);
    CHECK(count == 3 && recent[0] == 40);

    uintptr_t stacked[4] = { 1, 10, 2, 40 };
    int order[4];
    CHECK(switcher_order(stacked, 4, recent, count, order, 4) == 4);
    CHECK(order[0] == 3 && order[1] == 1 && order[2] == 0 && order[3] == 2);
    CHECK(switcher_order(stacked, 4, recent, count, order, 2) == 2 && order[0] == 3 && order[1] == 1);
    CHECK(switcher_order(stacked, 0, recent, count, order, 4) == 0);

    CHECK(switcher_matches(L"Visual Studio Code", L"main.c - dock", L""));
    CHECK(switcher_matches(L"Visual Studio Code", L"main.c - dock", L"code"));
    CHECK(switcher_matches(L"Visual Studio Code", L"main.c - dock", L"CODE dock"));
    CHECK(!switcher_matches(L"Visual Studio Code", L"main.c - dock", L"code chrome"));
    CHECK(switcher_matches(L"\x0645\x0631\x0648\x0631\x06AF\x0631", L"", L"\x0631\x0648\x0631"));

    CHECK(switcher_step(0, -1, 5) == 4);
    CHECK(switcher_step(4, 1, 5) == 0);
    CHECK(switcher_step(2, 1, 0) == 0);

    CHECK(switcher_start(3, true, 1) == 1);
    CHECK(switcher_start(3, false, 1) == 0);
    CHECK(switcher_start(3, true, -1) == 2);
    CHECK(switcher_start(1, true, 1) == 0);

    SwitcherSlot slots[5] = { { .w = 300.f }, { .w = 200.f }, { .w = 300.f }, { .w = 100.f }, { .w = 100.f } };
    float widest;
    CHECK(switcher_flow(slots, 5, 600.f, &widest) == 2 && widest == 500.f);
    CHECK(slots[0].row == 0 && slots[1].row == 0 && slots[2].row == 1 && slots[4].row == 1);
    CHECK(slots[0].x == -250.f && slots[1].x == 50.f && slots[2].x == -250.f && slots[4].x == 150.f);
    CHECK(switcher_vertical(slots, 5, 1, 1) == 3);
    CHECK(switcher_vertical(slots, 5, 4, -1) == 1);
    CHECK(switcher_vertical(slots, 5, 0, -1) == 0);
    CHECK(switcher_vertical(slots, 5, 2, 1) == 2);
    CHECK(switcher_flow(slots, 1, 10.f, &widest) == 1 && widest == 300.f);
    CHECK(switcher_flow(slots, 0, 600.f, &widest) == 0 && widest == 0.f);

    CHECK(switcher_same_app(L"", L"c:\\A\\app.exe", L"", L"C:\\a\\APP.exe"));
    CHECK(!switcher_same_app(L"", L"c:\\a.exe", L"", L"c:\\b.exe"));
    CHECK(!switcher_same_app(L"", L"", L"", L""));
    CHECK(switcher_same_app(L"Vendor.App", L"c:\\a.exe", L"vendor.app", L"c:\\b.exe"));
    CHECK(!switcher_same_app(L"Vendor.App", L"c:\\a.exe", L"", L"c:\\a.exe"));
    CHECK(!switcher_same_app(L"", L"c:\\a.exe", L"Vendor.App", L"c:\\a.exe"));
    CHECK(switcher_icon_cell(960.f, 10, 96.f, 48.f) == 96.f);
    CHECK(switcher_icon_cell(960.f, 15, 96.f, 48.f) == 64.f);
    CHECK(switcher_icon_cell(960.f, 40, 96.f, 48.f) == 48.f);

    SwitcherPlacement before = { { 0, 0, 200, 100 }, { 10, 10, 810, 610 }, false, true }, after = before;
    CHECK(!switcher_place_due(&before, &after));
    after.window[0] += 50;
    after.window[2] += 50;
    CHECK(!switcher_place_due(&before, &after));
    after.window[2] += 1;
    CHECK(switcher_window_changed(&before, &after) && switcher_place_due(&before, &after));
    after = before;
    after.box[0] = 4;
    CHECK(!switcher_window_changed(&before, &after) && switcher_place_due(&before, &after));
    after = before;
    after.minimized = true;
    CHECK(switcher_place_due(&before, &after));
    CHECK(switcher_place_due(&(SwitcherPlacement){0}, &before));

    return failures ? 1 : 0;
}
