#ifndef DOCK_CALCULATOR_H
#define DOCK_CALCULATOR_H

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum { CALC_TEXT = 160, CALC_DEPTH = 40 };

typedef struct CalcAnswer {
    wchar_t shown[64];
    wchar_t raw[40];
    bool conversion;
} CalcAnswer;

typedef struct CalcParser {
    const wchar_t *at;
    int depth, operations;
    bool failed;
} CalcParser;

typedef enum CalcDimension { CALC_LENGTH, CALC_MASS, CALC_DATA, CALC_TEMPERATURE } CalcDimension;

typedef struct CalcUnit {
    const wchar_t *name, *symbol;
    CalcDimension dimension;
    double scale, offset;
} CalcUnit;

static inline void calc_normalize(const wchar_t *text, wchar_t out[CALC_TEXT])
{
    int n = 0;
    for (; *text && n < CALC_TEXT - 1; text++) {
        wchar_t c = *text;
        if (c >= 0x06F0 && c <= 0x06F9) c = (wchar_t)(L'0' + (c - 0x06F0));
        else if (c >= 0x0660 && c <= 0x0669) c = (wchar_t)(L'0' + (c - 0x0660));
        else if (c == 0x066B) c = L'.';
        else if (c == 0x066C) continue;
        else if (c == 0x00D7) c = L'*';
        else if (c == 0x00F7) c = L'/';
        else if (c == 0x2212) c = L'-';
        else if (c == 0x066A) c = L'%';
        else if (c >= L'A' && c <= L'Z') c = (wchar_t)(c - L'A' + L'a');
        if (c == L',' && n && out[n - 1] >= L'0' && out[n - 1] <= L'9' && text[1] >= L'0') continue;
        out[n++] = c;
    }
    while (n && (out[n - 1] == L' ' || out[n - 1] == L'=')) n--;
    out[n] = 0;
}

static inline void calc_space(CalcParser *p)
{
    while (*p->at == L' ') p->at++;
}

static inline bool calc_take(CalcParser *p, wchar_t c)
{
    calc_space(p);
    if (*p->at != c) return false;
    p->at++;
    return true;
}

static inline bool calc_number(CalcParser *p, double *value)
{
    calc_space(p);
    char digits[48];
    int n = 0, dots = 0;
    while (((*p->at >= L'0' && *p->at <= L'9') || *p->at == L'.') && n < (int)sizeof digits - 1) {
        dots += *p->at == L'.';
        digits[n++] = (char)*p->at++;
    }
    digits[n] = 0;
    if (!n || dots > 1 || (n == 1 && dots)) return false;
    *value = strtod(digits, NULL);
    return true;
}

static inline bool calc_modulus_follows(const wchar_t *after)
{
    while (*after == L' ') after++;
    return (*after >= L'0' && *after <= L'9') || *after == L'.' || *after == L'(';
}

static inline double calc_sum(CalcParser *p);
static inline double calc_signed(CalcParser *p);

static inline double calc_primary(CalcParser *p)
{
    if (calc_take(p, L'(')) {
        double value = calc_sum(p);
        if (!calc_take(p, L')') && *p->at) p->failed = true;
        return value;
    }
    double value = 0.0;
    if (!calc_number(p, &value)) p->failed = true;
    return value;
}

static inline double calc_power(CalcParser *p)
{
    double value = calc_primary(p);
    calc_space(p);
    while (!p->failed && *p->at == L'%' && !calc_modulus_follows(p->at + 1)) {
        p->at++;
        p->operations++;
        value /= 100.0;
        calc_space(p);
    }
    if (!p->failed && calc_take(p, L'^')) {
        p->operations++;
        value = pow(value, calc_signed(p));
    }
    return value;
}

static inline double calc_signed(CalcParser *p)
{
    if (p->failed || ++p->depth > CALC_DEPTH) {
        p->failed = true;
        return 0.0;
    }
    double value = calc_take(p, L'-') ? -calc_signed(p) : calc_take(p, L'+') ? calc_signed(p) : calc_power(p);
    p->depth--;
    return value;
}

static inline double calc_product(CalcParser *p)
{
    double value = calc_signed(p);
    while (!p->failed) {
        if (calc_take(p, L'*')) value *= calc_signed(p);
        else if (calc_take(p, L'/')) value /= calc_signed(p);
        else if (calc_take(p, L'%')) value = fmod(value, calc_signed(p));
        else break;
        p->operations++;
    }
    return value;
}

static inline double calc_sum(CalcParser *p)
{
    double value = calc_product(p);
    while (!p->failed) {
        if (calc_take(p, L'+')) value += calc_product(p);
        else if (calc_take(p, L'-')) value -= calc_product(p);
        else break;
        p->operations++;
    }
    return value;
}

static inline void calc_format(double value, wchar_t *out, size_t cap)
{
    if (value == 0.0) value = 0.0;
    double rounded = fabs(value) < 1e15 ? round(value) : value;
    if (fabs(value - rounded) < 1e-9 * fmax(1.0, fabs(value))) value = rounded;
    if (value == floor(value) && fabs(value) < 1e15) swprintf(out, cap, L"%.0f", value);
    else swprintf(out, cap, L"%.10g", value);
}

static inline const CalcUnit *calc_unit(CalcParser *p)
{
    static const CalcUnit units[] = {
        { L"mm", L"mm", CALC_LENGTH, 0.001, 0 }, { L"cm", L"cm", CALC_LENGTH, 0.01, 0 },
        { L"m", L"m", CALC_LENGTH, 1, 0 }, { L"meter", L"m", CALC_LENGTH, 1, 0 },
        { L"meters", L"m", CALC_LENGTH, 1, 0 }, { L"km", L"km", CALC_LENGTH, 1000, 0 },
        { L"in", L"in", CALC_LENGTH, 0.0254, 0 }, { L"inch", L"in", CALC_LENGTH, 0.0254, 0 },
        { L"inches", L"in", CALC_LENGTH, 0.0254, 0 }, { L"ft", L"ft", CALC_LENGTH, 0.3048, 0 },
        { L"foot", L"ft", CALC_LENGTH, 0.3048, 0 }, { L"feet", L"ft", CALC_LENGTH, 0.3048, 0 },
        { L"yd", L"yd", CALC_LENGTH, 0.9144, 0 }, { L"mi", L"mi", CALC_LENGTH, 1609.344, 0 },
        { L"mile", L"mi", CALC_LENGTH, 1609.344, 0 }, { L"miles", L"mi", CALC_LENGTH, 1609.344, 0 },
        { L"mg", L"mg", CALC_MASS, 0.001, 0 }, { L"g", L"g", CALC_MASS, 1, 0 },
        { L"gram", L"g", CALC_MASS, 1, 0 }, { L"grams", L"g", CALC_MASS, 1, 0 },
        { L"kg", L"kg", CALC_MASS, 1000, 0 }, { L"t", L"t", CALC_MASS, 1000000, 0 },
        { L"oz", L"oz", CALC_MASS, 28.349523125, 0 }, { L"lb", L"lb", CALC_MASS, 453.59237, 0 },
        { L"lbs", L"lb", CALC_MASS, 453.59237, 0 }, { L"pound", L"lb", CALC_MASS, 453.59237, 0 },
        { L"pounds", L"lb", CALC_MASS, 453.59237, 0 },
        { L"bit", L"bit", CALC_DATA, 0.125, 0 }, { L"bits", L"bit", CALC_DATA, 0.125, 0 },
        { L"b", L"B", CALC_DATA, 1, 0 }, { L"byte", L"B", CALC_DATA, 1, 0 }, { L"bytes", L"B", CALC_DATA, 1, 0 },
        { L"kb", L"KB", CALC_DATA, 1e3, 0 }, { L"mb", L"MB", CALC_DATA, 1e6, 0 },
        { L"gb", L"GB", CALC_DATA, 1e9, 0 }, { L"tb", L"TB", CALC_DATA, 1e12, 0 },
        { L"kib", L"KiB", CALC_DATA, 1024.0, 0 }, { L"mib", L"MiB", CALC_DATA, 1048576.0, 0 },
        { L"gib", L"GiB", CALC_DATA, 1073741824.0, 0 }, { L"tib", L"TiB", CALC_DATA, 1099511627776.0, 0 },
        { L"c", L"\x00B0""C", CALC_TEMPERATURE, 1, 273.15 },
        { L"\x00B0""c", L"\x00B0""C", CALC_TEMPERATURE, 1, 273.15 },
        { L"celsius", L"\x00B0""C", CALC_TEMPERATURE, 1, 273.15 },
        { L"f", L"\x00B0""F", CALC_TEMPERATURE, 5.0 / 9.0, 459.67 },
        { L"\x00B0""f", L"\x00B0""F", CALC_TEMPERATURE, 5.0 / 9.0, 459.67 },
        { L"fahrenheit", L"\x00B0""F", CALC_TEMPERATURE, 5.0 / 9.0, 459.67 },
        { L"k", L"K", CALC_TEMPERATURE, 1, 0 }, { L"kelvin", L"K", CALC_TEMPERATURE, 1, 0 },
    };
    calc_space(p);
    size_t length = 0;
    while (p->at[length] && p->at[length] != L' ') length++;
    for (size_t i = 0; i < sizeof units / sizeof units[0]; i++)
        if (wcslen(units[i].name) == length && !wcsncmp(units[i].name, p->at, length)) {
            p->at += length;
            return &units[i];
        }
    return NULL;
}

static inline bool calc_word(CalcParser *p, const wchar_t *word)
{
    calc_space(p);
    size_t length = wcslen(word);
    if (wcsncmp(p->at, word, length) || p->at[length] != L' ') return false;
    p->at += length;
    return true;
}

static inline bool calc_convert(const wchar_t *text, CalcAnswer *answer)
{
    CalcParser p = { text, 0, 0, false };
    double sign = calc_take(&p, L'-') ? -1.0 : 1.0, value = 0.0;
    if (!calc_number(&p, &value)) return false;
    const CalcUnit *from = calc_unit(&p);
    if (!from || !(calc_word(&p, L"to") || calc_word(&p, L"in") || calc_word(&p, L"as") || calc_word(&p, L"->")))
        return false;
    const CalcUnit *to = calc_unit(&p);
    calc_space(&p);
    if (!to || *p.at || from->dimension != to->dimension) return false;
    double base = (sign * value + from->offset) * from->scale;
    calc_format(base / to->scale - to->offset, answer->raw, sizeof answer->raw / sizeof answer->raw[0]);
    swprintf(answer->shown, sizeof answer->shown / sizeof answer->shown[0], L"%ls %ls", answer->raw, to->symbol);
    answer->conversion = true;
    return true;
}

static inline bool calculator_answer(const wchar_t *query, CalcAnswer *answer)
{
    wchar_t text[CALC_TEXT];
    calc_normalize(query, text);
    memset(answer, 0, sizeof *answer);
    if (calc_convert(text, answer)) return true;
    CalcParser p = { text, 0, 0, false };
    double value = calc_sum(&p);
    calc_space(&p);
    if (p.failed || *p.at || !p.operations || !isfinite(value)) return false;
    calc_format(value, answer->raw, sizeof answer->raw / sizeof answer->raw[0]);
    wcscpy(answer->shown, answer->raw);
    return true;
}

#endif
