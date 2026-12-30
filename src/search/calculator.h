#ifndef DOCK_CALCULATOR_H
#define DOCK_CALCULATOR_H

#include <math.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum { CALC_TEXT = 160, CALC_DEPTH = 40 };

typedef struct CalcAnswer {
    wchar_t shown[80];
    wchar_t raw[64];
    bool conversion;
} CalcAnswer;

typedef struct CalcParser {
    const wchar_t *at;
    int depth, operations;
    bool failed, percent;
} CalcParser;

typedef enum CalcDimension { CALC_LENGTH, CALC_MASS, CALC_DATA, CALC_TEMPERATURE, CALC_TIME } CalcDimension;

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

static inline bool calc_letter(wchar_t c) { return c >= L'a' && c <= L'z'; }

static inline int calc_digit(wchar_t c, int base)
{
    int digit = c >= L'0' && c <= L'9' ? c - L'0' : c >= L'a' && c <= L'f' ? c - L'a' + 10 : base;
    return digit < base ? digit : -1;
}

static inline bool calc_prefixed(CalcParser *p, double *value)
{
    int base = p->at[0] != L'0' ? 0 : p->at[1] == L'x' ? 16 : p->at[1] == L'b' ? 2 : p->at[1] == L'o' ? 8 : 0;
    if (!base || calc_digit(p->at[2], base) < 0) return false;
    *value = 0.0;
    int digit;
    for (p->at += 2; (digit = calc_digit(*p->at, base)) >= 0; p->at++) *value = *value * base + digit;
    return true;
}

static inline bool calc_number(CalcParser *p, double *value)
{
    calc_space(p);
    if (calc_prefixed(p, value)) return true;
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

static inline bool calc_name(CalcParser *p, const wchar_t *name)
{
    calc_space(p);
    size_t length = wcslen(name);
    if (wcsncmp(p->at, name, length) || calc_letter(p->at[length])) return false;
    p->at += length;
    return true;
}

static inline bool calc_modulus_follows(const wchar_t *after)
{
    while (*after == L' ') after++;
    if (calc_letter(*after)) return wcsncmp(after, L"of", 2) != 0;
    return (*after >= L'0' && *after <= L'9') || *after == L'.' || *after == L'(';
}

static inline double calc_sum(CalcParser *p);
static inline double calc_signed(CalcParser *p);

static inline double calc_log10(double value) { return log10(value); }

static inline double calc_primary(CalcParser *p)
{
    static const struct { const wchar_t *name; double (*apply)(double); } functions[] = {
        { L"sqrt", sqrt }, { L"abs", fabs }, { L"round", round }, { L"sin", sin }, { L"cos", cos },
        { L"tan", tan }, { L"log", calc_log10 }, { L"ln", log },
    };
    for (size_t i = 0; i < sizeof functions / sizeof functions[0]; i++) {
        if (!calc_name(p, functions[i].name)) continue;
        calc_space(p);
        if (*p->at != L'(') p->failed = true;
        if (p->failed) return 0.0;
        p->operations++;
        return functions[i].apply(calc_primary(p));
    }
    if (calc_name(p, L"pi")) {
        p->operations++;
        return 3.14159265358979323846;
    }
    if (calc_name(p, L"e")) return 2.71828182845904523536;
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
    bool percent = false;
    calc_space(p);
    while (!p->failed && *p->at == L'%' && !calc_modulus_follows(p->at + 1)) {
        p->at++;
        p->operations++;
        value /= 100.0;
        percent = true;
        calc_space(p);
    }
    if (!p->failed && calc_take(p, L'^')) {
        p->operations++;
        value = pow(value, calc_signed(p));
        percent = false;
    }
    p->percent = percent;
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
        else if (p->percent && calc_name(p, L"of")) value *= calc_signed(p);
        else break;
        p->operations++;
        p->percent = false;
    }
    return value;
}

static inline double calc_sum(CalcParser *p)
{
    double value = calc_product(p);
    while (!p->failed) {
        double sign = calc_take(p, L'+') ? 1.0 : calc_take(p, L'-') ? -1.0 : 0.0;
        if (sign == 0.0) break;
        bool share = p->percent;
        double term = calc_product(p);
        value += sign * (p->percent && !share ? value * term : term);
        p->percent = p->percent && share;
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
        { L"ms", L"ms", CALC_TIME, 0.001, 0 }, { L"s", L"s", CALC_TIME, 1, 0 },
        { L"sec", L"s", CALC_TIME, 1, 0 }, { L"second", L"s", CALC_TIME, 1, 0 },
        { L"seconds", L"s", CALC_TIME, 1, 0 }, { L"min", L"min", CALC_TIME, 60, 0 },
        { L"mins", L"min", CALC_TIME, 60, 0 }, { L"minute", L"min", CALC_TIME, 60, 0 },
        { L"minutes", L"min", CALC_TIME, 60, 0 }, { L"h", L"hr", CALC_TIME, 3600, 0 },
        { L"hr", L"hr", CALC_TIME, 3600, 0 }, { L"hrs", L"hr", CALC_TIME, 3600, 0 },
        { L"hour", L"hr", CALC_TIME, 3600, 0 }, { L"hours", L"hr", CALC_TIME, 3600, 0 },
        { L"day", L"days", CALC_TIME, 86400, 0 }, { L"days", L"days", CALC_TIME, 86400, 0 },
        { L"week", L"weeks", CALC_TIME, 604800, 0 }, { L"weeks", L"weeks", CALC_TIME, 604800, 0 },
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

static inline bool calc_target(CalcParser *p)
{
    return calc_word(p, L"to") || calc_word(p, L"in") || calc_word(p, L"as") || calc_word(p, L"->");
}

static inline bool calc_rebase(const wchar_t *text, CalcAnswer *answer)
{
    static const struct { const wchar_t *name, *prefix; int base; } bases[] = {
        { L"dec", L"", 10 }, { L"decimal", L"", 10 }, { L"hex", L"0x", 16 }, { L"bin", L"0b", 2 },
        { L"binary", L"0b", 2 }, { L"oct", L"0o", 8 }, { L"octal", L"0o", 8 },
    };
    CalcParser p = { .at = text };
    bool negative = calc_take(&p, L'-');
    double value = 0.0;
    if (!calc_number(&p, &value) || !calc_target(&p) || value != floor(value) || value > 9007199254740992.0)
        return false;
    for (size_t i = 0; i < sizeof bases / sizeof bases[0]; i++) {
        if (!calc_name(&p, bases[i].name)) continue;
        calc_space(&p);
        if (*p.at) return false;
        wchar_t digits[60];
        int at = 59;
        digits[at] = 0;
        unsigned long long left = (unsigned long long)value;
        do digits[--at] = L"0123456789ABCDEF"[left % (unsigned)bases[i].base];
        while (left /= (unsigned)bases[i].base);
        swprintf(answer->raw, sizeof answer->raw / sizeof answer->raw[0], L"%ls%ls%ls",
                 negative && value > 0.0 ? L"-" : L"", bases[i].prefix, digits + at);
        wcscpy(answer->shown, answer->raw);
        answer->conversion = true;
        return true;
    }
    return false;
}

static inline bool calc_convert(const wchar_t *text, CalcAnswer *answer)
{
    CalcParser p = { .at = text };
    double sign = calc_take(&p, L'-') ? -1.0 : 1.0, value = 0.0;
    if (!calc_number(&p, &value)) return false;
    const CalcUnit *from = calc_unit(&p);
    if (!from || !calc_target(&p)) return false;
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
    if (calc_convert(text, answer) || calc_rebase(text, answer)) return true;
    CalcParser p = { .at = text };
    double value = calc_sum(&p);
    calc_space(&p);
    if (p.failed || *p.at || !p.operations || !isfinite(value)) return false;
    calc_format(value, answer->raw, sizeof answer->raw / sizeof answer->raw[0]);
    wcscpy(answer->shown, answer->raw);
    return true;
}

#endif
