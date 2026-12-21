#include "calendar.h"

typedef struct IranEntry {
    int date;
    bool holiday;
    const wchar_t *title;
} IranEntry;

static const IranEntry iran_events[] = {
#include "iran_calendar_data.inc"
};

CalOccasion calendar_iranian(CalDate date)
{
    if ((date.year != 1405 && date.year != 1406) || date.month < 1 || date.month > 12 ||
        date.day < 1 || date.day > 31) return (CalOccasion){0};
    int key = date.year * 10000 + date.month * 100 + date.day;
    size_t lo = 0, hi = sizeof iran_events / sizeof *iran_events;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        const IranEntry *entry = &iran_events[mid];
        if (entry->date == key) return (CalOccasion){entry->title, entry->holiday, false};
        if (entry->date < key) lo = mid + 1;
        else hi = mid;
    }
    return (CalOccasion){0};
}

static int weekday_in_month(int year, int month, int weekday, int nth)
{
    int max = gregorian_days(year, month);
    if (nth > 0)
        return 1 + (weekday - gregorian_weekday((CalDate){year, month, 1}) + 7) % 7 + (nth - 1) * 7;
    return max - (gregorian_weekday((CalDate){year, month, max}) - weekday + 7) % 7;
}

static const struct FederalDay {
    int month, day, weekday, nth;
    const wchar_t *title;
} federal[] = {
    {1, 1, 0, 0, L"New Year's Day"},
    {1, 0, 1, 3, L"Birthday of Martin Luther King, Jr."},
    {2, 0, 1, 3, L"Washington's Birthday"},
    {5, 0, 1, -1, L"Memorial Day"},
    {6, 19, 0, 0, L"Juneteenth National Independence Day"},
    {7, 4, 0, 0, L"Independence Day"},
    {9, 0, 1, 1, L"Labor Day"},
    {10, 0, 1, 2, L"Columbus Day"},
    {11, 11, 0, 0, L"Veterans Day"},
    {11, 0, 4, 4, L"Thanksgiving Day"},
    {12, 25, 0, 0, L"Christmas Day"},
};

CalOccasion calendar_us(CalDate date)
{
    if (date.year < 1601 || date.year > 9998 || date.day < 1 ||
        date.day > gregorian_days(date.year, date.month)) return (CalOccasion){0};
    if (date.month == 12 && date.day == 31 && gregorian_weekday(date) == 5)
        return (CalOccasion){federal[0].title, true, true};
    for (size_t i = 0; i < sizeof federal / sizeof *federal; i++) {
        if (federal[i].month != date.month || (i == 4 && date.year < 2021)) continue;
        int original = federal[i].day ? federal[i].day : weekday_in_month(date.year, date.month, federal[i].weekday, federal[i].nth);
        if (date.day == original) return (CalOccasion){federal[i].title, true, false};
        if (federal[i].day) {
            int weekday = gregorian_weekday((CalDate){date.year, date.month, original});
            if ((weekday == 6 && date.day == original - 1) || (weekday == 0 && date.day == original + 1))
                return (CalOccasion){federal[i].title, true, true};
        }
    }
    static const struct CulturalDay {
        int month, day, sunday;
        const wchar_t *title;
    } culture[] = {
        {2, 14, 0, L"Valentine's Day"}, {3, 17, 0, L"St. Patrick's Day"},
        {4, 22, 0, L"Earth Day"}, {5, 0, 2, L"Mother's Day"},
        {6, 0, 3, L"Father's Day"}, {10, 31, 0, L"Halloween"},
        {12, 24, 0, L"Christmas Eve"}, {12, 31, 0, L"New Year's Eve"},
    };
    for (size_t i = 0; i < sizeof culture / sizeof *culture; i++)
        if (date.month == culture[i].month && date.day == (culture[i].sunday
            ? weekday_in_month(date.year, date.month, 0, culture[i].sunday) : culture[i].day))
            return (CalOccasion){culture[i].title, false, false};
    return (CalOccasion){0};
}
