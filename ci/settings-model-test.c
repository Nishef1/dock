#include "settings/settings_model.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
int main(void)
{
    float slider = 0.f;
    assert(!settings_slider_pointer(false, true, false, 80.f, 20.f, 100.f, .20f, &slider) && slider == .20f);
    assert(!settings_slider_pointer(true, true, false, 80.f, 20.f, 100.f, .20f, &slider) && slider == .60f);
    assert(!settings_slider_pointer(true, true, false, 0.f, 20.f, 100.f, .20f, &slider) && slider == 0.f);
    assert(settings_slider_pointer(true, false, true, 180.f, 20.f, 100.f, .20f, &slider) && slider == 1.f);
    assert(!settings_slider_pointer(false, false, true, 180.f, 20.f, 100.f, .20f, &slider) && slider == .20f);

    assert(settings_match(L"TRAY spacing", L"Space between tray icons", L"Menu bar", "tray_gap"));
    assert(settings_match(L"menu  gap", L"Space between tray icons", L"Menu bar", "tray_gap"));
    assert(settings_match(L"\u0641\u0627\u0635\u0644\u0647 \u062f\u0627\u06a9", L"Space between Dock icons", L"Appearance", "spacing"));
    assert(!settings_match(L"tray wifi", L"Space between tray icons", L"Menu bar", "tray_gap"));
    assert(!settings_query_active(L" \t "));
    assert(settings_next_focus(-1, 4, 1) == 0);
    assert(settings_next_focus(-1, 4, -1) == 3);
    assert(settings_next_focus(0, 4, -1) == 3);
    assert(settings_next_focus(3, 4, 1) == 0);
    assert(settings_next_focus(0, 0, 1) == -1);
    assert(settings_compact(560.f, 490.f));
    assert(settings_compact(780.f, 390.f));
    assert(!settings_compact(780.f, 580.f));
    assert(settings_section("menubar", "tray_apps", false) == 2);
    assert(settings_section("menubar", "tray_gap", false) == 2);
    assert(settings_section("menubar", "drive_notices", false) == 3);
    assert(settings_section("menubar", "show_volume", false) == 1);
    assert(settings_section("menubar", "status_order", false) == 1);
    assert(settings_section("menubar", "ai_usage_claude", false) == 1);
    assert(settings_section("menubar", "ai_usage_sound", false) == 1);
    assert(settings_section("menubar", "persian_template", true) == 0);
    assert(settings_section("menubar", "weather_lon", true) == 1);
    assert(settings_section("menubar", "second_calendar", true) == 0);
    assert(settings_section("menubar", "future_setting", false) == 0);
    assert(settings_section("other", "tray_gap", false) == 0);
    return 0;
}
