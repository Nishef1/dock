#ifndef DOCK_SETTINGS_MODEL_H
#define DOCK_SETTINGS_MODEL_H
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>
#include <ctype.h>

static inline bool settings_query_active(const wchar_t *q)
{
    for (; *q; q++) if (!iswspace((wint_t)*q)) return true;
    return false;
}

static inline bool settings_word(const wchar_t *text, const wchar_t *q, size_t n)
{
    for (; *text; text++) {
        size_t i = 0;
        while (i < n && text[i] && towlower((wint_t)text[i]) == towlower((wint_t)q[i])) i++;
        if (i == n) return true;
    }
    return false;
}

static inline bool settings_match(const wchar_t *q, const wchar_t *label, const wchar_t *group, const char *key)
{
    wchar_t normal_key[96];
    size_t k = 0;
    for (; key[k] && k + 1 < 96; k++)
        normal_key[k] = key[k] == '_' ? L' ' : (wchar_t)tolower((unsigned char)key[k]);
    normal_key[k] = 0;
    while (*q) {
        while (*q && iswspace((wint_t)*q)) q++;
        const wchar_t *word = q;
        while (*q && !iswspace((wint_t)*q)) q++;
        size_t n = (size_t)(q - word);
        if (!n || settings_word(label, word, n) || settings_word(group, word, n) ||
            settings_word(normal_key, word, n)) continue;
        if (((n == 7 && settings_word(L"spacing", word, n)) ||
             (n == 3 && settings_word(L"gap", word, n)) ||
             (n == 5 && settings_word(L"space", word, n)) ||
             (n == 5 && settings_word(L"\u0641\u0627\u0635\u0644\u0647", word, n))) &&
            (settings_word(label, L"spac", 4) || settings_word(normal_key, L"gap", 3))) continue;
        if ((n == 3 && settings_word(L"\u062f\u0627\u06a9", word, n)) && settings_word(label, L"dock", 4)) continue;
        if ((n == 3 && settings_word(L"\u062a\u0631\u06cc", word, n)) && settings_word(label, L"tray", 4)) continue;
        return false;
    }
    return true;
}

static inline int settings_section(const char *ini_section, const char *key, bool weather_page)
{
    if (strcmp(ini_section, "menubar") != 0) return 0;
    if (weather_page) return strncmp(key, "weather", 7) == 0 ? 1 : 0;
    if (strncmp(key, "tray_", 4) == 0) return 2;
    if (strcmp(key, "drive_notices") == 0 || strncmp(key, "notice_", 7) == 0) return 3;
    if (strncmp(key, "show_", 5) == 0 || strncmp(key, "app_", 4) == 0 ||
        strncmp(key, "ai_usage_", 9) == 0 ||
        strcmp(key, "volume_feedback") == 0 || strcmp(key, "status_order") == 0 ||
        strcmp(key, "now_playing") == 0) return 1;
    return 0;
}

static inline int settings_next_focus(int current, int count, int direction)
{
    if (count <= 0) return -1;
    if (current < 0 || current >= count) return direction < 0 ? count - 1 : 0;
    return (current + count + direction) % count;
}

static inline bool settings_compact(float width, float height)
{
    return width < 700.f || height < 550.f;
}
static inline bool settings_slider_pointer(bool captured, bool held, bool released,
                                           float pointer, float start, float travel,
                                           float saved, float *value)
{
    *value = saved;
    if (!captured || (!held && !released) || travel <= 0.f) return false;
    float t = (pointer - start) / travel;
    *value = t < 0.f ? 0.f : t > 1.f ? 1.f : t;
    return released;
}
#endif
