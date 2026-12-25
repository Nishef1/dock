#include "launchpad/icon_queue.h"
#include "shell/icon_worker_policy.h"
#include "shell/icon_store.h"
#include "launchpad/catalog.h"
#include "ui/menu_geometry.h"
#include <string.h>
#undef NDEBUG
#include <assert.h>

int main(void)
{
    assert(icon_worker_expected_levels(32) == 2);
    assert(icon_worker_expected_levels(64) == 3);
    assert(icon_worker_expected_levels(128) == 4);
    assert(icon_worker_expected_levels(256) == 5);
    assert(icon_worker_expected_levels(0) == 0);
    assert(icon_worker_expected_levels(512) == 0);
    assert(icon_worker_expected_levels(33) == 0);
    assert(lp_icon_keep_idle(200, 200));
    assert(lp_icon_keep_idle(200, 177));
    assert(!lp_icon_keep_idle(200, 176));
    assert(lp_icon_keep_idle(3, ~0u - 3u));
    assert(!lp_icon_keep_idle(3, ~0u - 21u));
    assert(lp_icon_start(0, 0, false));
    assert(!lp_icon_start(1, 1, true));
    assert(lp_icon_start(1, 2, true));
    assert(!lp_icon_start(1, 8, false));
    assert(!lp_icon_start(2, 24, true));
    assert(lp_icon_before(10, 80, 9, 4, 10));
    assert(!lp_icon_before(9, 1, 10, 80, 10));
    assert(lp_icon_before(10, 1, 10, 3, 10));
    assert(!lp_icon_before(10, 3, 10, 1, 10));
    assert(lp_category(L"Portable title", L"D:\\Games\\Title\\game.exe", true) == LP_GAMES);
    assert(lp_category(L"Installed title", L"steam://run/420", false) == LP_GAMES);
    assert(lp_category(L"Google Chrome", L"chrome.exe", false) == LP_WEB);
    assert(lp_category(L"Visual Studio Code", L"code.exe", false) == LP_WORK);
    assert(lp_category(L"Registry Editor", L"regedit.exe", false) == LP_SYSTEM);
    assert(lp_category(L"Unknown", L"C:\\app.exe", false) == LP_OTHER);
    char one[17], two[17], three[17];
    lp_category_key(L"D:/Games/Test.exe", one);
    lp_category_key(L"d:\\games\\test.exe", two);
    lp_category_key(L"d:\\tools\\test.exe", three);
    assert(!strcmp(one, two) && strcmp(one, three));
    unsigned char record[72] = {0};
    record[4] = 5;
    record[60] = 7;
    LpUsage a = lp_usage_read(record, sizeof record);
    assert(a.launches == 5 && a.last == 7);
    assert(lp_usage_read(record, 16).launches == 0);
    assert(lp_usage_order(a, (LpUsage){4, 8}) < 0);
    assert(lp_usage_order(a, (LpUsage){5, 8}) > 0);
    assert(lp_rot13(lp_rot13(L'M')) == L'M' && lp_rot13(L'-') == L'-');
    LpUsage older = {20, 700}, newer = {2, 900}, never = {0};
    assert(lp_recent_order(newer, older) < 0);
    assert(lp_home_order(true, never, false, newer) < 0);
    assert(lp_home_order(false, newer, false, older) < 0);
    assert(lp_home_order(false, older, false, newer) > 0);
    assert(lp_home_order(false, (LpUsage){20, 900}, false, older) < 0);
    assert(lp_recent_last(older, 1000, true) == 1000);
    assert(lp_recent_last(older, 1000, false) == 0);
    assert(lp_recent_last(older, 600, true) == older.last);
    assert(lp_usage_order(newer, older) > 0);
    assert(lp_rank_match(LP_RECENT, newer));
    assert(!lp_rank_match(LP_RECENT, never));
    assert(lp_rank_match(LP_FREQUENT, older));
    assert(!lp_rank_match(LP_FREQUENT, never));
    assert(!lp_search_visible(true, true, false));
    assert(lp_search_visible(true, true, true));
    assert(!lp_search_visible(true, false, true));
    assert(lp_search_visible(true, false, false));
    assert(lp_search_visible(false, true, false));
    assert(lp_home_order(true, older, false, newer) < 0);
    assert(lp_home_order(true, newer, true, older) < 0);
    assert(lp_grid_fit(590, 91) == 6);
    assert(lp_grid_fit(800, 91) == 8);
    assert(lp_grid_fit(560, 84) == 6);
    assert(lp_grid_fit(12, 84) == 1);
    assert(menu_drag_span(790, 100, 1, 540, 1160) == 990);
    assert(menu_drag_span(790, -100, -1, 540, 1160) == 990);
    assert(menu_drag_span(790, -900, 1, 540, 1160) == 540);
    assert(menu_drag_span(790, 900, 1, 540, 1160) == 1160);
    assert(menu_drag_span(455, 200, 0, 360, 780) == 455);
    static IconStoreEntry store[ICON_STORE_ENTRIES];
    assert(icon_store_find(store, "") == -1);
    for (int i = 0; i < ICON_STORE_ENTRIES; i++) {
        store[i].key[0] = (char)(1 + i / 16);
        store[i].key[1] = (char)(1 + i % 16);
        store[i].saved = 1000u + (unsigned)i;
    }
    store[70].saved = 5;
    assert(icon_store_find(store, store[200].key) == 200);
    assert(icon_store_find(store, "missing") == -1);
    assert(icon_store_slot(store, store[200].key) == 200);
    assert(icon_store_slot(store, "missing") == 70);
    const uint64_t hour = UINT64_C(36000000000);
    assert(!icon_store_stale(hour, 24 * hour));
    assert(icon_store_stale(hour, 26 * hour));
    assert(icon_store_stale(2 * hour, hour));
    return 0;
}
