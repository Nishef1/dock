#ifndef LITEDOCK_CALENDAR_H
#define LITEDOCK_CALENDAR_H

#include <stdbool.h>
#include <wchar.h>

typedef struct CalDate { int year, month, day; } CalDate;
typedef struct CalOccasion { const wchar_t *title; bool holiday, observed; } CalOccasion;
CalOccasion calendar_iranian(CalDate solar);
CalOccasion calendar_us(CalDate gregorian);

enum { CAL_COMPACT, CAL_NUMERIC, CAL_LONG };

CalDate solar_from_gregorian(CalDate date);
CalDate gregorian_from_solar(CalDate date);
bool calendar_grid_is_persian(int grid, int menubar_calendar);
bool solar_month_start(int year, int month, CalDate *out);
int solar_month_days(int year, int month);
int gregorian_days(int year, int month);
int gregorian_weekday(CalDate date);
CalDate gregorian_next_day(CalDate date);
const wchar_t *solar_month_name(int month);
void solar_words_label(CalDate date, wchar_t *out, int cap);
bool calendar_template(const wchar_t *pattern, CalDate date, int weekday, bool persian,
                       bool eastern, wchar_t *out, int cap);
void solar_bar_label(const wchar_t *pattern, CalDate d, int weekday, int form,
                     bool show_weekday, bool eastern, wchar_t *out, int cap);
void solar_digits(wchar_t *text);
void solar_label(CalDate date, int weekday, int form, bool show_weekday, bool eastern, wchar_t *out, int cap);

#endif
