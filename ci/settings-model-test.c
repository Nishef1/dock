#include "settings/settings_model.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
int main(void)
{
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
    return 0;
}
