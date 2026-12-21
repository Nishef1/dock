#include "calendar.h"

int gregorian_days(int y, int m)
{
    static const int days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
    if (m < 1 || m > 12) return 0;
    return days[m - 1] + (m == 2 && (y % 400 == 0 || (y % 4 == 0 && y % 100)));
}

int gregorian_weekday(CalDate date)
{
    static const int offset[] = {0,3,2,5,0,3,5,1,4,6,2,4};
    if (date.month < 1 || date.month > 12 || date.year < 1) return 0;
    int y = date.year - (date.month < 3);
    return (y + y / 4 - y / 100 + y / 400 + offset[date.month - 1] + date.day) % 7;
}

CalDate solar_from_gregorian(CalDate date)
{
    static const int offsets[] = {0,31,59,90,120,151,181,212,243,273,304,334};
    int y = date.year, m = date.month, d = date.day;
    if (y < 1600 || y > 2250 || d < 1 || d > gregorian_days(y, m)) return (CalDate){0};
    int leap_year = m > 2 ? y + 1 : y;
    long days = 355666L + 365L * y + (leap_year + 3) / 4 - (leap_year + 99) / 100 +
                (leap_year + 399) / 400 + d + offsets[m - 1];
    long year = -1595 + 33 * (days / 12053);
    days %= 12053;
    year += 4 * (days / 1461);
    days %= 1461;
    if (days > 365) { year += (days - 1) / 365; days = (days - 1) % 365; }
    if (days < 186) return (CalDate){(int)year, 1 + (int)days / 31, 1 + (int)days % 31};
    return (CalDate){(int)year, 7 + (int)(days - 186) / 30, 1 + (int)(days - 186) % 30};
}

static void next_day(CalDate *d)
{
    if (++d->day <= gregorian_days(d->year, d->month)) return;
    d->day = 1;
    if (++d->month > 12) { d->month = 1; d->year++; }
}

CalDate gregorian_next_day(CalDate date)
{
    next_day(&date);
    return date;
}

bool solar_month_start(int year, int month, CalDate *out)
{
    if (!out || year < 1000 || year > 1600 || month < 1 || month > 12) return false;
    CalDate d = {year + 621, 3, 17};
    int offset = month <= 7 ? (month - 1) * 31 : 186 + (month - 7) * 30;
    for (int i = 0; i < offset; i++) next_day(&d);
    for (int i = 0; i < 9; i++, next_day(&d)) {
        CalDate s = solar_from_gregorian(d);
        if (s.year == year && s.month == month && s.day == 1) { *out = d; return true; }
    }
    return false;
}

int solar_month_days(int year, int month)
{
    if (month < 1 || month > 12) return 0;
    if (month < 7) return 31;
    if (month < 12) return 30;
    CalDate end;
    if (!solar_month_start(year, month, &end)) return 29;
    for (int d = 0; d < 29; d++) next_day(&end);
    return solar_from_gregorian(end).month == 12 ? 30 : 29;
}

CalDate gregorian_from_solar(CalDate date)
{
    CalDate result;
    if (date.day < 1 || date.day > solar_month_days(date.year, date.month) ||
        !solar_month_start(date.year, date.month, &result)) return (CalDate){0};
    for (int day = 1; day < date.day; day++) next_day(&result);
    return result;
}

bool calendar_grid_is_persian(int grid, int menubar_calendar)
{
    return grid == 2 || (grid == 0 && menubar_calendar != 0);
}

const wchar_t *solar_month_name(int month)
{
    static const wchar_t *months[] = {
        L"\x0641\x0631\x0648\x0631\x062F\x06CC\x0646", L"\x0627\x0631\x062F\x06CC\x0628\x0647\x0634\x062A", L"\x062E\x0631\x062F\x0627\x062F", L"\x062A\x06CC\x0631", L"\x0645\x0631\x062F\x0627\x062F", L"\x0634\x0647\x0631\x06CC\x0648\x0631",
        L"\x0645\x0647\x0631", L"\x0622\x0628\x0627\x0646", L"\x0622\x0630\x0631", L"\x062F\x06CC", L"\x0628\x0647\x0645\x0646", L"\x0627\x0633\x0641\x0646\x062F"
    };
    return month >= 1 && month <= 12 ? months[month - 1] : L"";
}

void solar_digits(wchar_t *s)
{
    for (; *s; s++) if (*s >= L'0' && *s <= L'9') *s = (wchar_t)(0x06F0 + (*s - L'0'));
}

static const wchar_t *const solar_week[] = {L"\x06CC\x06A9\x0634\x0646\x0628\x0647",L"\x062F\x0648\x0634\x0646\x0628\x0647",L"\x0633\x0647\x200C\x0634\x0646\x0628\x0647",L"\x0686\x0647\x0627\x0631\x0634\x0646\x0628\x0647",L"\x067E\x0646\x062C\x0634\x0646\x0628\x0647",L"\x062C\x0645\x0639\x0647",L"\x0634\x0646\x0628\x0647"};

void solar_label(CalDate d, int wd, int form, bool show_weekday, bool eastern, wchar_t *out, int cap)
{
    if (!out || cap <= 0) return;
    out[0] = 0;
    if (!d.year || d.month < 1 || d.month > 12) return;

    wchar_t date[48];
    if (form == CAL_NUMERIC) swprintf(date, 48, L"%04d/%02d/%02d", d.year, d.month, d.day);
    else if (form == CAL_LONG) swprintf(date, 48, L"%d %ls %d", d.day, solar_month_name(d.month), d.year);
    else swprintf(date, 48, L"%d %ls", d.day, solar_month_name(d.month));
    int n = show_weekday && wd >= 0 && wd < 7
        ? swprintf(out, (size_t)cap, L"%ls\x060C %ls", solar_week[wd], date)
        : swprintf(out, (size_t)cap, L"%ls", date);
    if (n < 0) out[0] = 0;
    if (eastern) solar_digits(out);
}

static const wchar_t *solar_day_name(int day)
{
    static const wchar_t *const days[] = {
        L"\x06CC\x06A9", L"\x062F\x0648", L"\x0633\x0647",
        L"\x0686\x0647\x0627\x0631", L"\x067E\x0646\x062C", L"\x0634\x0634",
        L"\x0647\x0641\x062A", L"\x0647\x0634\x062A", L"\x0646\x0647",
        L"\x062F\x0647", L"\x06CC\x0627\x0632\x062F\x0647", L"\x062F\x0648\x0627\x0632\x062F\x0647",
        L"\x0633\x06CC\x0632\x062F\x0647", L"\x0686\x0647\x0627\x0631\x062F\x0647", L"\x067E\x0627\x0646\x0632\x062F\x0647",
        L"\x0634\x0627\x0646\x0632\x062F\x0647", L"\x0647\x0641\x062F\x0647", L"\x0647\x062C\x062F\x0647",
        L"\x0646\x0648\x0632\x062F\x0647", L"\x0628\x06CC\x0633\x062A", L"\x0628\x06CC\x0633\x062A \x0648 \x06CC\x06A9",
        L"\x0628\x06CC\x0633\x062A \x0648 \x062F\x0648", L"\x0628\x06CC\x0633\x062A \x0648 \x0633\x0647", L"\x0628\x06CC\x0633\x062A \x0648 \x0686\x0647\x0627\x0631",
        L"\x0628\x06CC\x0633\x062A \x0648 \x067E\x0646\x062C", L"\x0628\x06CC\x0633\x062A \x0648 \x0634\x0634", L"\x0628\x06CC\x0633\x062A \x0648 \x0647\x0641\x062A",
        L"\x0628\x06CC\x0633\x062A \x0648 \x0647\x0634\x062A", L"\x0628\x06CC\x0633\x062A \x0648 \x0646\x0647", L"\x0633\x06CC",
        L"\x0633\x06CC \x0648 \x06CC\x06A9"
    };
    return day >= 1 && day <= 31 ? days[day - 1] : L"";
}

void solar_words_label(CalDate date, wchar_t *out, int cap)
{
    if (!out || cap <= 0) return;
    out[0] = 0;
    if (!date.year || date.day < 1 || date.day > 31 || date.month < 1 || date.month > 12) return;
    if (swprintf(out, (size_t)cap, L"%ls %ls", solar_day_name(date.day), solar_month_name(date.month)) < 0)
        out[0] = 0;
}

static bool format_template(const wchar_t *pattern, CalDate d, int weekday, bool persian,
                            bool eastern, bool words, wchar_t *out, int cap)
{
    if (!out || cap <= 0) return false;
    out[0] = 0;
    if (!pattern || !*pattern || d.year <= 0 || d.month < 1 || d.month > 12 || d.day < 1 || d.day > 31)
        return false;
    static const wchar_t *const months[] = {
        L"January", L"February", L"March", L"April", L"May", L"June",
        L"July", L"August", L"September", L"October", L"November", L"December"
    };
    static const wchar_t *const weekdays[] = {
        L"Sunday", L"Monday", L"Tuesday", L"Wednesday", L"Thursday", L"Friday", L"Saturday"
    };
    wchar_t year[12], month[4], day[4];
    swprintf(year, 12, L"%04d", d.year);
    swprintf(month, 4, L"%02d", d.month);
    swprintf(day, 4, L"%02d", d.day);
    const struct { const wchar_t *token, *value; } fields[] = {
        {L"{year}", year}, {L"{month}", month}, {L"{day}", day},
        {L"{month_name}", persian ? solar_month_name(d.month) : months[d.month - 1]},
        {L"{weekday}", weekday >= 0 && weekday < 7 ? (persian ? solar_week[weekday] : weekdays[weekday]) : L""},
        {L"{day_words}", persian && words ? solar_day_name(d.day) : day}
    };
    size_t used = 0;
    for (const wchar_t *p = pattern; *p;) {
        const wchar_t *value = p;
        size_t advance = 1, n = 1;
        if (*p == L'{') for (size_t i = 0; i < sizeof(fields)/sizeof(fields[0]); i++) {
            size_t len = wcslen(fields[i].token);
            if (wcsncmp(p, fields[i].token, len) != 0) continue;
            value = fields[i].value;
            n = wcslen(value);
            advance = len;
            break;
        }
        if (used + n >= (size_t)cap) { out[0] = 0; return false; }
        wmemcpy(out + used, value, n);
        used += n;
        p += advance;
    }
    out[used] = 0;
    if (eastern) solar_digits(out);
    return used != 0;
}

bool calendar_template(const wchar_t *pattern, CalDate d, int weekday, bool persian,
                       bool eastern, wchar_t *out, int cap)
{
    return format_template(pattern, d, weekday, persian, eastern, true, out, cap);
}

void solar_bar_label(const wchar_t *pattern, CalDate d, int weekday, int form,
                     bool show_weekday, bool eastern, wchar_t *out, int cap)
{
    if (!format_template(pattern, d, weekday, true, eastern, false, out, cap))
        solar_label(d, weekday, form, show_weekday, eastern, out, cap);
}
