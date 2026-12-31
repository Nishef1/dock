#include "ui/menu_geometry.h"
#include "ui/hover_region.h"
#include "search/spotlight_layout.h"
#include "shell/workspace_policy.h"
#include "render/appearance.h"
#include "render/glass_geometry.h"
#include "system/memory_devices.h"
#include "system/cpu_model.h"
#include <string.h>
#include <stdbool.h>
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>

static void test_hover_region(void)
{
    static const HoverRegion targets[] = {
        {0, 0, 40, 200}, {50, 0, 90, 40}, {90, 0, 130, 40}, {50, 50, 90, 90}, {90, 50, 130, 90}, {100, 60, 110, 70}};
    enum { TARGETS = sizeof targets / sizeof *targets };
    for (int my = -5; my < 210; my += 9)
        for (int mx = -5; mx < 140; mx += 7) {
            HoverRegion steady = HOVER_EVERYWHERE;
            for (int i = 0; i < TARGETS; i++) {
                const HoverRegion *t = &targets[i];
                bool inside = hover_test(&steady, (float)mx, (float)my, t->left, t->top, t->right, t->bottom);
                assert(inside == hover_contains(t, (float)mx, (float)my));
            }
            assert(hover_contains(&steady, (float)mx, (float)my));
            for (int y = -5; y < 210; y += 3)
                for (int x = -5; x < 140; x++) {
                    if (!hover_contains(&steady, (float)x, (float)y)) continue;
                    for (int i = 0; i < TARGETS; i++)
                        assert(hover_contains(&targets[i], (float)x, (float)y) ==
                               hover_contains(&targets[i], (float)mx, (float)my));
                }
        }
    HoverRegion nowhere = HOVER_NOWHERE;
    assert(!hover_contains(&nowhere, 0.f, 0.f));
}

int main(void)
{
    test_hover_region();
    assert(spotlight_windows_options(false, L"C:\\Apps\\Telegram.lnk"));
    assert(spotlight_windows_options(false, L"shell:AppsFolder\\WindowsTerminal"));
    assert(!spotlight_windows_options(false, L"steam://run/420"));
    assert(!spotlight_windows_options(true, L"ms-settings:sound"));
    assert(!spotlight_windows_options(false, L""));
    assert(spotlight_same_target(L"C:\\Apps\\Telegram.exe", L"C:\\Apps\\Telegram.exe"));
    assert(!spotlight_same_target(L"C:\\Apps\\Telegram.exe", L"C:\\Apps\\Terminal.exe"));
    assert(!spotlight_same_target(L"", L"C:\\Apps\\Telegram.exe"));
    assert(spotlight_width(1920.f, 790.f) == 790.f);
    assert(spotlight_width(640.f, 790.f) == 608.f);
    assert(spotlight_width(320.f, 790.f) == 288.f);
    assert(spotlight_width(250.f, 790.f) <= 250.f);
    assert(!spotlight_filters(false, 0));
    assert(spotlight_filters(true, 0));
    assert(spotlight_filters(false, 2));
    assert(spotlight_home_height(3) - spotlight_home_height(2) == SP_TILE_DIP);
    assert(spotlight_row_cap(180.f) < spotlight_row_cap(600.f));
    assert(spotlight_home_columns(600.f) == 5);
    assert(spotlight_home_columns(288.f) == 2);
    assert(spotlight_home_columns(680.f) == 5);
    assert(spotlight_home_columns(790.f) == 6);
    assert(spotlight_home_columns(1160.f) == 9);
    assert(spotlight_home_rows(455.f, 6, 32) == 3);
    assert(spotlight_home_rows(595.f, 6, 32) == 4);
    assert(spotlight_home_rows(780.f, 9, 32) == 3);
    assert(spotlight_home_rows(100.f, 5, 32) == 1);
    assert(spotlight_grid_move(1, 8, 5, 0, 1) == 6);
    assert(spotlight_grid_move(4, 8, 5, 0, 1) == 7);
    assert(spotlight_grid_move(7, 8, 5, 0, 1) == 7);
    assert(spotlight_grid_move(6, 8, 5, 0, -1) == 1);
    assert(spotlight_grid_move(4, 8, 5, 1, 0) == 5);
    assert(spotlight_result_name_width(250.f, false) > spotlight_result_name_width(250.f, true));
    assert(!appearance_dark(THEME_LIGHT, true));
    assert(appearance_dark(THEME_DARK, false));
    assert(appearance_dark(THEME_AUTO, true));
    assert(!appearance_dark(THEME_AUTO, false));
    assert(appearance_surface_style(STYLE_GLASS, true) == STYLE_GLASS);
    assert(appearance_surface_style(STYLE_CLEAR, false) == STYLE_SOLID);
    assert(appearance_surface_style(STYLE_ACRYLIC, false) == STYLE_SOLID);
    assert(appearance_popup_style(true, STYLE_SOLID, STYLE_GLASS) == STYLE_GLASS);
    assert(appearance_popup_style(true, STYLE_GLASS, STYLE_SOLID) == STYLE_SOLID);
    assert(appearance_popup_style(true, STYLE_SOLID, STYLE_CLEAR) == STYLE_GLASS);
    assert(appearance_popup_style(false, STYLE_FROSTED, STYLE_CLEAR) == STYLE_FROSTED);
    assert(appearance_blur(SURFACE_DOCK, STYLE_GLASS, 0.f) == 0.f);
    assert(appearance_blur(SURFACE_MENUBAR, STYLE_GLASS, 0.f) == 0.f);
    assert(appearance_blur(SURFACE_POPUP, STYLE_GLASS, 0.f) >= 16.f);
    GlassParams clear = appearance_glass(SURFACE_POPUP, STYLE_GLASS, false, 1.f, 0.f, 60.f, 85.f);
    assert(clear.tint > 0.15f && clear.tint < 0.30f && clear.refraction > 0.f && clear.rim > 0.f);
    GlassParams clear_dark = appearance_glass(SURFACE_POPUP, STYLE_GLASS, true, 1.f, 0.f, 60.f, 85.f);
    assert(clear_dark.tint >= clear.tint && clear_dark.tint < 0.35f);
    assert(appearance_glass(SURFACE_DOCK, STYLE_GLASS, false, 1.f, 0.f, 60.f, 85.f).tint == 0.f);
    assert(appearance_glass(SURFACE_MENUBAR, STYLE_GLASS, false, 1.f, 0.f, 60.f, 85.f).tint == 0.f);
    assert(spotlight_action_move(-1, 6, 1, 0) == 0);
    assert(spotlight_action_move(0, 6, 1, 0) == 1);
    assert(spotlight_action_move(1, 6, 0, 1) == 3);
    assert(spotlight_action_move(3, 6, -1, 0) == 2);
    assert(spotlight_action_move(2, 6, -1, 0) == -1);
    assert(spotlight_action_move(5, 2, 0, 1) == -1);
    GlassParams liquid = appearance_glass(SURFACE_POPUP, STYLE_GLASS, false, 1.f, 40.f, 80.f, 75.f);
    GlassParams frosted = appearance_glass(SURFACE_POPUP, STYLE_FROSTED, false, 1.f, 40.f, 80.f, 75.f);
    GlassParams doubled = appearance_glass(SURFACE_POPUP, STYLE_GLASS, false, 2.f, 40.f, 80.f, 75.f);
    assert(liquid.tint < frosted.tint && liquid.refraction > frosted.refraction);
    GlassParams shelf = appearance_glass(SURFACE_DOCK, STYLE_GLASS, false, 1.f, 40.f, 80.f, 75.f);
    GlassParams bar = appearance_glass(SURFACE_MENUBAR, STYLE_GLASS, false, 1.f, 40.f, 80.f, 75.f);
    assert(liquid.saturation > frosted.saturation && liquid.saturation == shelf.saturation);
    assert(liquid.highlight == bar.highlight && bar.highlight == shelf.highlight);
    assert(shelf.tint < liquid.tint && bar.tint == liquid.tint);
    GlassParams dark = appearance_glass(SURFACE_POPUP, STYLE_GLASS, true, 1.f, 14.f, 80.f, 85.f);
    float dark_tint = appearance_readable_tint(&dark, dark.tint, 1.f, 0.09f);
    float light_tint = appearance_readable_tint(&liquid, liquid.tint, 0.f, 1.f);
    assert(1.f + (0.09f - 1.f) * dark_tint <= 0.401f);
    assert(light_tint >= 0.60f);
    assert(appearance_readable_tint(&dark, dark.tint, 0.35f, 0.09f) == dark.tint);
    assert(appearance_readable_tint(&liquid, liquid.tint, 0.72f, 1.f) == liquid.tint);
    assert(appearance_readable_tint(&frosted, frosted.tint, 0.f, 1.f) == frosted.tint);
    assert(doubled.refraction == 2.f * liquid.refraction && doubled.tint == liquid.tint);
    assert(appearance_glass(SURFACE_POPUP, STYLE_ACRYLIC, true, 1.f, 40.f, 80.f, 75.f).refraction == 0.f);
    assert(appearance_glass(SURFACE_POPUP, STYLE_BLUR, false, 1.f, 40.f, 80.f, 75.f).refraction == 0.f);
    assert(appearance_blur(SURFACE_POPUP, STYLE_FROSTED, 6.f) >
           appearance_blur(SURFACE_POPUP, STYLE_GLASS, 6.f));
    assert(glass_texel_scale(120, 240) == 0.5f);
    assert(glass_texel_position(210.f, -30.f, 0.5f) == 90.f);
    assert(glass_texel_position(210.f, -30.f, 1.f) == 180.f);
    assert(glass_texel_position(240.f, 0.f, glass_texel_scale(121, 241)) > 120.f);
    assert(glass_texel_position(240.f, 0.f, glass_texel_scale(121, 241)) < 121.f);
    assert(glass_texel_scale(120, 0) == 0.f);
    GlassBounds panel = glass_body_bounds(-60, 100, 360, 300, 30, 30);
    assert(panel.left == -30 && panel.top == 130 && panel.right == 270 && panel.bottom == 370);
    GlassBounds expanded = glass_body_bounds(-60, 100, 410, 353, 45, 45);
    assert(expanded.left == -15 && expanded.top == 145 && expanded.right == 305 && expanded.bottom == 408);
    float usage = cpu_process_pct(5000000, 10000000, 1000, 16);
    assert(usage > 3.12f && usage < 3.13f);
    assert(cpu_process_pct(20, 10, 1000, 16) < 0.f);
    assert(cpu_process_pct(10, 15, 0, 16) < 0.f);
    assert(workspace_first(2, 1, 8) == 0);
    assert(workspace_first(12, 11, 8) == 4);
    assert(workspace_action(2, 0, 1) == WORKSPACE_NEXT);
    assert(workspace_action(2, 1, 0) == WORKSPACE_PREVIOUS);
    assert(workspace_action(2, 1, 1) == WORKSPACE_KEEP);
    assert(workspace_action(0, -1, 0) == WORKSPACE_OVERVIEW);
    assert(workspace_action(4, 0, 3) == WORKSPACE_NEXT);
    assert(workspace_action(4, 3, 0) == WORKSPACE_PREVIOUS);
    assert(menu_visible_offset(100, 26, 0, 80, 200) == 46);
    assert(menu_visible_offset(15, 26, 46, 80, 200) == 15);
    assert(menu_visible_offset(190, 26, 0, 80, 200) == 120);
    assert(menu_scroll_limit(80, 50) == 0);
    assert(menu_tail_center(2, 200, 26) == 26);
    assert(menu_tail_center(199, 200, 26) == 174);
    assert(menu_tail_center(15, 30, 26) == 15);
    assert(menu_tail_width(8, 8, 7) == 0);
    assert(menu_tail_width(4, 8, 8) == 4);
    MenuBarBands center = menu_bar_bands(1024.f, 8.f, 0.f, 200.f, 0.f);
    assert(center.start[1] == 412.f && center.left_end == 404.f && center.right_start == 620.f);
    MenuBarBands left = menu_bar_bands(1024.f, 8.f, 200.f, 0.f, 0.f);
    assert(left.start[0] == 8.f && left.left_start == 216.f && left.right_start == 216.f);
    MenuBarBands right = menu_bar_bands(1024.f, 8.f, 0.f, 0.f, 200.f);
    assert(right.start[2] == 816.f && right.right_end == 808.f && right.left_end == 808.f);
    MenuBarBands empty = menu_bar_bands(1024.f, 8.f, 0.f, 0.f, 0.f);
    assert(empty.left_end == 1016.f && empty.right_start == 8.f);
    MenuBarBands narrow = menu_bar_bands(180.f, 8.f, 0.f, 160.f, 0.f);
    assert(narrow.start[1] == 10.f && narrow.left_end == 8.f && narrow.right_start == 172.f);
    MenuBarBands combined = menu_bar_bands(1024.f, 8.f, 110.f, 200.f, 0.f);
    assert(combined.start[0] == 8.f && combined.start[1] == 412.f);
    assert(combined.left_start == 126.f && combined.left_end == 404.f);
    MenuBarBands shared_center = menu_bar_bands(1024.f, 8.f, 0.f, 310.f, 0.f);
    assert(shared_center.start[1] == 357.f && shared_center.right_start == 675.f);
    assert(menu_bar_media_bands(&shared_center, 1024.f, 8.f, 120.f, 200.f));
    assert(shared_center.start[1] == 284.f && shared_center.left_end == 276.f);
    assert(shared_center.right_start == 620.f);
    MenuBarBands constrained = menu_bar_bands(250.f, 8.f, 70.f, 130.f, 30.f);
    assert(constrained.start[0] + 70.f <= constrained.start[1]);
    assert(constrained.start[1] + 130.f <= constrained.start[2]);
    assert(!menu_bar_media_bands(&constrained, 250.f, 8.f, 130.f, 110.f));
    assert(menu_bar_separation(8.f, true, 0.f, 40.f) == 8.f);
    assert(menu_bar_separation(12.f, true, 0.f, 40.f) == 12.f);
    assert(menu_bar_separation(8.f, false, 0.f, 40.f) == 0.f);
    assert(menu_bar_separation(8.f, false, 3.f, 40.f) == 3.f);
    assert(menu_bar_separation(8.f, true, 3.f, 3.f) == 3.f);
    assert(menu_bar_separation(8.f, true, 3.f, 2.f) == 2.f);
    assert(menu_bar_separation(8.f, true, 3.f, -1.f) == 0.f);
    assert(menu_bar_gap_scale(150.f, 100.f, 20.f) == 1.f);
    assert(menu_bar_gap_scale(110.f, 100.f, 20.f) == .5f);
    assert(menu_bar_gap_scale(90.f, 100.f, 20.f) == 0.f);
    assert(menu_bar_gap_scale(90.f, 100.f, 0.f) == 1.f);
    assert(menu_bar_item_gap(8.f, 26.f, BAR_FAMILY_STATS, BAR_FAMILY_STATS, 4.f, 4.f, 0.f, 99.f) == 6.f);
    assert(menu_bar_item_gap(8.f, 26.f, BAR_FAMILY_ICONS, BAR_FAMILY_ICONS, 11.f, 11.f, 0.f, 99.f) == 0.f);
    assert(menu_bar_item_gap(8.f, 26.f, BAR_FAMILY_TRAY, BAR_FAMILY_TRAY, 4.f, 4.f, 2.f, 99.f) == 6.f);
    assert(menu_bar_item_gap(8.f, 26.f, BAR_FAMILY_STATS, BAR_FAMILY_ICONS, 4.f, 11.f, 0.f, 99.f) == 18.5f);
    assert(menu_bar_item_gap(8.f, 26.f, BAR_FAMILY_NONE, BAR_FAMILY_NONE, 8.f, 8.f, 0.f, 99.f) == 18.f);
    assert(menu_bar_item_gap(8.f, 26.f, BAR_FAMILY_STATS, BAR_FAMILY_STATS, 4.f, 4.f, 0.f, 3.f) == 3.f);
    assert(menu_bar_item_gap(8.f, 26.f, BAR_FAMILY_STATS, BAR_FAMILY_STATS, 20.f, 20.f, 0.f, 99.f) == 0.f);
    assert(menu_bar_item_gap(8.f, 12.f, BAR_FAMILY_TRAY, BAR_FAMILY_STATS, 4.f, 4.f, 0.f, 99.f) == 8.f);
    assert(menu_bar_control_width(14.f, 8.f, 1.f) == 24.f);
    assert(menu_bar_control_width(28.f, 16.f, 2.f) == 48.f);
    assert(menu_bar_control_width(30.f, 10.f, 1.f) == 40.f);
    assert(menu_bar_pair_width(31.f, 44.f, 6.f) == 81.f);
    assert(menu_bar_pair_width(31.f, 0.f, 6.f) == 31.f);
    assert(menu_bar_pair_width(0.f, 44.f, 6.f) == 44.f);
    uint8_t firmware[48] = {0};
    firmware[4] = 40;
    firmware[8] = 17; firmware[9] = 34;
    firmware[21] = 32;
    firmware[24] = 1;
    firmware[31] = 2;
    firmware[40] = 0x80; firmware[41] = 0x0c;
    memcpy(firmware + 42, "A\0B\0\0", 6);
    MemoryDevice dimm[2];
    assert(memory_devices(firmware, sizeof firmware, dimm, 2) == 1);
    assert(dimm[0].bytes == (UINT64_C(8) << 30) && dimm[0].speed == 3200);
    assert(!strcmp(dimm[0].locator, "A") && !strcmp(dimm[0].vendor, "B"));
    assert(memory_devices(firmware, sizeof firmware - 1, dimm, 2) == 0);
    firmware[9] = 3;
    assert(memory_devices(firmware, sizeof firmware, dimm, 2) == 0);
    puts("Menu scrolling, selected row visibility and arrow bounds passed.");
    return 0;
}
