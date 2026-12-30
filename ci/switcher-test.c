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

    CHECK(switcher_columns(20, 96.f, 960.f) == 10);
    CHECK(switcher_columns(3, 96.f, 960.f) == 3);
    CHECK(switcher_columns(3, 96.f, 10.f) == 1);
    CHECK(switcher_columns(0, 96.f, 960.f) == 1);

    return failures ? 1 : 0;
}
