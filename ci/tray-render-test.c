#include "system/tray_pixels.h"
#include "system/tray_input.h"
#include "system/badge_memory.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>

static void test_badge_memory(void)
{
    static BadgeMemory memory;
    TrayBitmap none = {0}, tick = {2, {1, 2, 3, 4}}, cross = {2, {4, 3, 2, 1}};
    assert(!badge_recall(NULL, 1, 10) && !badge_knows_app(NULL, 1));
    assert(badge_learn(&memory, 1, 10, &tick) && !badge_learn(&memory, 1, 10, &tick));
    assert(badge_learn(&memory, 1, 11, &none));
    assert(badge_recall(&memory, 1, 10) && tray_bitmap_equal(badge_recall(&memory, 1, 10), &tick));
    assert(!badge_recall(&memory, 1, 11) && !badge_recall(&memory, 1, 12) && !badge_recall(&memory, 2, 10));
    assert(badge_memory_valid(&memory, badge_memory_bytes(2)) && !badge_memory_valid(&memory, badge_memory_bytes(1)));
    assert(badge_learn(&memory, 1, 10, &cross) && !badge_recall(&memory, 1, 10));
    assert(!badge_learn(&memory, 1, 10, &tick) && !badge_recall(&memory, 1, 10));
    for (uint64_t state = 0; state < BADGE_RECORDS; state++) assert(badge_learn(&memory, 3, state, &tick));
    assert(memory.count == BADGE_RECORDS && !badge_knows_app(&memory, 1) && badge_recall(&memory, 3, 0));
}

int main(void)
{
    test_badge_memory();
    uint32_t px[TRAY_PX * TRAY_PX];
    assert(tray_pointer_stayed(-1918, 1024, -1920, 1024, 30));
    assert(!tray_pointer_stayed(-1890, 1024, -1920, 1024, 30));
    assert(!tray_pointer_stayed(-1920, 1024, -1920, 1024, 1101));
    assert(tray_context_matches(7, 7, true));
    assert(!tray_context_matches(7, 7, false));
    assert(!tray_context_matches(7, 8, true));
    assert(!tray_context_matches(0, 0, true));
    const TrayArtworkKey reappeared[] = {
        {24, L"NVIDIA", {100, 10, 125, 34}},
        {34, L"Sound", {126, 10, 149, 34}}
    };
    TrayArtworkKey old[] = {
        {12, L"NVIDIA", {100, 10, 125, 34}},
        {34, L"Sound", {126, 10, 149, 34}},
        {47, L"Backup", {150, 10, 174, 34}}
    };
    assert(tray_artwork_previous(reappeared, 2, 0, old, 3) == 0);
    assert(tray_artwork_previous(reappeared, 2, 1, old, 3) == 1);
    old[0].bounds[0]++;
    assert(tray_artwork_previous(reappeared, 2, 0, old, 3) == -1);
    old[0].bounds[0]--;
    old[2].name = L"NVIDIA";
    assert(tray_artwork_previous(reappeared, 2, 0, old, 3) == -1);
    old[0].id = reappeared[0].id;
    assert(tray_artwork_previous(reappeared, 2, 0, old, 3) == 0);
    old[0].name = L"Different program";
    assert(tray_artwork_previous(reappeared, 2, 0, old, 3) == -1);
    const TrayArtworkKey unnamed[] = {{1, L"Windows tray app", {100, 10, 125, 34}}};
    const TrayArtworkKey previous_unnamed[] = {{2, L"Windows tray app", {100, 10, 125, 34}}};
    assert(tray_artwork_previous(unnamed, 1, 0, previous_unnamed, 1) == -1);
    assert(tray_context_retry(false, false, true));
    assert(!tray_context_retry(true, false, true));
    assert(!tray_context_retry(false, true, true));
    assert(!tray_context_retry(false, false, false));
    assert(tray_absolute_axis(-960, -1920, 3840) == 16392);
    assert(tray_absolute_axis(1600, -1920, 5760) < 65536);
    assert(tray_axis_matches(-1025, -1008, -1024, -1008));
    assert(!tray_axis_matches(-1029, -1008, -1024, -1008));
    assert(!tray_axis_matches(200, 200, 192, 224));
    for (int i = 0; i < TRAY_PX * TRAY_PX; i++) px[i] = 0;
    for (int y = 11; y <= 27; y++)
        for (int x = 12; x <= 23; x++) px[y * 40 + x] = 0xff3456abu;
    int size = tray_trim(px, 40);
    assert(TRAY_PX >= 40 && size == 20);
    unsigned count = 0;
    for (int i = 0; i < size * size; i++) count += px[i] == 0xff3456abu;
    assert(count == 12u * 17u);
    assert(tray_tip_prefix(L"NVIDIA Settings", L"NVIDIA"));
    assert(!tray_tip_prefix(L"NVIDIAX", L"NVIDIA"));
    assert(!tray_tip_prefix(L"NVIDIA", L""));
    assert(tray_on_bar(TRAY_AUTO, false, 0, 1));
    assert(!tray_on_bar(TRAY_AUTO, true, 0, 1));
    assert(!tray_on_bar(TRAY_AUTO, false, 1, 1));
    assert(tray_on_bar(TRAY_BAR, true, 1, 1));
    assert(!tray_on_bar(TRAY_PANEL, false, 0, 1));
    assert(!tray_shell_replaced(50, 21, 50, 21));
    assert(!tray_shell_replaced(50, 21, 0, 0));
    assert(!tray_shell_replaced(50, 21, 60, 0));
    assert(tray_shell_replaced(50, 21, 50, 22));
    assert(tray_shell_replaced(50, 21, 60, 21));
    assert(tray_same_shell(50, 21, 50, 21));
    assert(!tray_same_shell(50, 21, 50, 22));
    assert(!tray_same_shell(0, 0, 0, 0));
    TrayShrink shrink = {0};
    assert(!tray_accept_snapshot(&shrink, false, 5, 0, 0));
    assert(!tray_accept_snapshot(&shrink, true, 5, 4, 1));
    assert(!tray_accept_snapshot(&shrink, true, 5, 4, 2));
    assert(tray_accept_snapshot(&shrink, true, 5, 4, 2));
    assert(!tray_accept_snapshot(&shrink, true, 5, 4, 2));
    assert(!tray_accept_snapshot(&shrink, false, 5, 0, 0));
    assert(!tray_accept_snapshot(&shrink, true, 5, 4, 2));
    assert(tray_accept_snapshot(&shrink, true, 5, 5, 3));
    assert(!tray_accept_snapshot(&shrink, true, 1, 0, 0));
    assert(tray_accept_snapshot(&shrink, true, 1, 0, 0));
    assert(tray_pixels_lightness(px, size) < 128);
    for (int i = 0; i < TRAY_PX * TRAY_PX; i++) px[i] = 0xffffffffu;
    assert(tray_pixels_lightness(px, TRAY_PX) == 255);
    puts("Tray matching, trimming and snapshot rules hold.");
    return 0;
}
