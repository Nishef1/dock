#ifndef LITEDOCK_LAUNCHPAD_CATALOG_H
#define LITEDOCK_LAUNCHPAD_CATALOG_H

#include <stdbool.h>
#include <stdint.h>
#include <wchar.h>

enum { LP_ALL, LP_GAMES, LP_WORK, LP_WEB, LP_MEDIA, LP_SYSTEM, LP_OTHER,
       LP_CUSTOM_1, LP_CUSTOM_2, LP_GROUPS };

static inline wchar_t lp_fold(wchar_t c)
{
    return c >= L'A' && c <= L'Z' ? c + (L'a' - L'A') : c;
}

static inline bool lp_contains(const wchar_t *text, const wchar_t *query)
{
    if (!*query) return true;
    for (; *text; ++text) {
        const wchar_t *a = text, *b = query;
        while (*a && *b && lp_fold(*a) == lp_fold(*b)) { ++a; ++b; }
        if (!*b) return true;
    }
    return false;
}

static inline void lp_category_key(const wchar_t *path, char key[17])
{
    uint64_t id = UINT64_C(14695981039346656037);
    static const char digits[] = "0123456789abcdef";
    for (; *path; ++path) {
        wchar_t c = *path == L'/' ? L'\\' : lp_fold(*path);
        id = (id ^ (uint16_t)c) * UINT64_C(1099511628211);
    }
    for (int i = 0; i < 16; ++i) key[i] = digits[(id >> (60 - 4 * i)) & 15];
    key[16] = 0;
}

static inline int lp_category(const wchar_t *name, const wchar_t *path, bool game)
{
    if (game || lp_contains(path, L"steam://run/") ||
        lp_contains(path, L"\\steamapps\\common\\") || lp_contains(name, L"Xbox")) return LP_GAMES;
    if (lp_contains(name, L"Chrome") || lp_contains(name, L"Firefox") || lp_contains(name, L"Microsoft Edge") ||
        lp_contains(name, L"Brave") || lp_contains(name, L"Opera Browser") || lp_contains(name, L"Vivaldi")) return LP_WEB;
    if (lp_contains(name, L"Visual Studio") || lp_contains(name, L"Word") || lp_contains(name, L"Excel") ||
        lp_contains(name, L"PowerPoint") || lp_contains(name, L"OneNote") || lp_contains(name, L"LibreOffice") ||
        lp_contains(name, L"GitHub") || lp_contains(name, L"JetBrains")) return LP_WORK;
    if (lp_contains(name, L"Spotify") || lp_contains(name, L"VLC") || lp_contains(name, L"Music") ||
        lp_contains(name, L"Media Player") || lp_contains(name, L"Photos") || lp_contains(name, L"OBS Studio")) return LP_MEDIA;
    if (lp_contains(name, L"Settings") || lp_contains(name, L"Terminal") || lp_contains(name, L"PowerShell") ||
        lp_contains(name, L"Task Manager") || lp_contains(name, L"File Explorer") || lp_contains(name, L"Registry Editor") ||
        lp_contains(name, L"Control Panel") || lp_contains(name, L"Resource Monitor")) return LP_SYSTEM;
    return LP_OTHER;
}

#endif
