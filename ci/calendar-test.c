#include "core/calendar.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <wchar.h>

static bool eq(CalDate t, int y, int m, int d)
{
    return t.year == y && t.month == m && t.day == d;
}

int main(void)
{
    assert(calendar_grid_is_persian(0, 2));
    assert(calendar_grid_is_persian(0, 1));
    assert(!calendar_grid_is_persian(0, 0));
    assert(!calendar_grid_is_persian(1, 2));
    assert(calendar_grid_is_persian(2, 0));
    assert(eq(gregorian_from_solar((CalDate){1405,9,30}), 2026,12,21));
    assert(eq(gregorian_from_solar((CalDate){1403,12,30}), 2025,3,20));
    assert(!gregorian_from_solar((CalDate){1404,12,30}).year);
    assert(!gregorian_from_solar((CalDate){1405,13,1}).year);
    assert(eq(solar_from_gregorian((CalDate){2024,3,20}), 1403,1,1));
    assert(eq(solar_from_gregorian((CalDate){2025,3,20}), 1403,12,30));
    assert(eq(solar_from_gregorian((CalDate){2025,3,21}), 1404,1,1));
    assert(eq(solar_from_gregorian((CalDate){2026,12,18}), 1405,9,27));
    assert(solar_month_days(1403, 12) == 30);
    assert(solar_month_days(1404, 12) == 29);
    CalDate start;
    assert(solar_month_start(1405, 9, &start) && eq(start, 2026, 11, 22));
    assert(gregorian_weekday(start) == 0);
    wchar_t date[80];
    solar_label((CalDate){1405,9,27}, 5, CAL_NUMERIC, false, false, date, 80);
    assert(wcscmp(date, L"1405/09/27") == 0);
    solar_label((CalDate){1405,9,27}, 5, CAL_NUMERIC, false, true, date, 80);
    assert(wcscmp(date, L"\x06F1\x06F4\x06F0\x06F5/\x06F0\x06F9/\x06F2\x06F7") == 0);
    solar_label((CalDate){1405,9,28}, 6, CAL_COMPACT, false, false, date, 80);
    assert(wcscmp(date, L"28 \x0622\x0630\x0631") == 0);
    solar_words_label((CalDate){1405,9,27}, date, 80);
    assert(wcscmp(date, L"\x0628\x06CC\x0633\x062A \x0648 \x0647\x0641\x062A \x0622\x0630\x0631") == 0);
    solar_words_label((CalDate){1405,9,28}, date, 80);
    assert(wcscmp(date, L"\x0628\x06CC\x0633\x062A \x0648 \x0647\x0634\x062A \x0622\x0630\x0631") == 0);
    assert(calendar_template(L"{year}/{month}/{day} | {weekday}", (CalDate){2026,12,19}, 6, false, false, date, 80));
    assert(wcscmp(date, L"2026/12/19 | Saturday") == 0);
    assert(calendar_template(L"{month}/{day}", (CalDate){1405,9,28}, 6, true, true, date, 80));
    assert(wcscmp(date, L"\x06F0\x06F9/\x06F2\x06F8") == 0);
    assert(!calendar_template(L"{year}/{month}/{day}", (CalDate){2026,12,19}, 6, false, false, date, 5));
    solar_bar_label(L"{day_words} {month_name}", (CalDate){1405,9,28}, 6,
                    CAL_COMPACT, false, false, date, 80);
    assert(wcscmp(date, L"28 \x0622\x0630\x0631") == 0);
    solar_bar_label(L"{day} {month_name}", (CalDate){1405,9,28}, 6,
                    CAL_COMPACT, false, true, date, 80);
    assert(wcscmp(date, L"\x06F2\x06F8 \x0622\x0630\x0631") == 0);
    solar_bar_label(NULL, (CalDate){1405,9,28}, 6, CAL_COMPACT, false, false, date, 80);
    assert(wcscmp(date, L"28 \x0622\x0630\x0631") == 0);
    puts("Calendar boundaries, grid and date labels passed.");
    assert(calendar_iranian((CalDate){1405,1,1}).holiday);
    assert(calendar_iranian((CalDate){1405,3,14}).holiday);
    assert(calendar_iranian((CalDate){1406,3,24}).holiday);
    assert(calendar_iranian((CalDate){1406,3,3}).title && !calendar_iranian((CalDate){1406,3,3}).holiday);
    assert(!calendar_iranian((CalDate){1407,3,24}).title);
    for (int year = 1405; year <= 1406; year++) {
        int holidays = 0, occasions = 0;
        for (int month = 1; month <= 12; month++) for (int day = 1; day <= solar_month_days(year, month); day++) {
            CalDate civil = gregorian_from_solar((CalDate){year, month, day});
            assert(eq(solar_from_gregorian(civil), year, month, day));
            CalOccasion entry = calendar_iranian((CalDate){year, month, day});
            if (entry.title) occasions++;
            if (entry.holiday) holidays++;
        }
        assert(holidays == (year == 1405 ? 26 : 27) && occasions == (year == 1405 ? 189 : 202));
    }
    assert(wcscmp(calendar_us((CalDate){2026,7,3}).title, L"Independence Day") == 0);
    assert(calendar_us((CalDate){2026,7,3}).observed);
    assert(!calendar_us((CalDate){2026,7,4}).observed);
    assert(calendar_us((CalDate){2027,12,31}).observed);
    assert(wcscmp(calendar_us((CalDate){2027,12,31}).title, L"New Year's Day") == 0);
    assert(wcscmp(calendar_us((CalDate){2027,5,31}).title, L"Memorial Day") == 0);
    assert(!calendar_us((CalDate){2027,10,31}).holiday);
    assert(wcscmp(calendar_us((CalDate){2027,10,31}).title, L"Halloween") == 0);
    return 0;
}
