#ifndef DOCK_LAUNCHPAD_CATALOG_H
#define DOCK_LAUNCHPAD_CATALOG_H

#include <stdbool.h>
#include <stdint.h>
#include <wchar.h>

enum { LP_ALL, LP_GAMES, LP_WORK, LP_WEB, LP_MEDIA, LP_SYSTEM, LP_OTHER,
       LP_CUSTOM_1, LP_CUSTOM_2, LP_GROUPS, LP_RECENT = LP_GROUPS, LP_FREQUENT, LP_PINNED, LP_VIEWS };

static inline int lp_grid_fit(float space, float cell)
{
    return space >= cell && cell > 0.f ? (int)(space / cell) : 1;
}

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


typedef struct LpUsage { uint32_t launches; uint64_t last; } LpUsage;

static inline wchar_t lp_rot13(wchar_t c)
{
    if (c >= L'A' && c <= L'Z') return L'A' + (c - L'A' + 13) % 26;
    if (c >= L'a' && c <= L'z') return L'a' + (c - L'a' + 13) % 26;
    return c;
}

static inline LpUsage lp_usage_read(const unsigned char *record, unsigned bytes)
{
    LpUsage usage = {0};
    if (bytes < 68) return usage;
    for (unsigned i = 0; i < 4; ++i) usage.launches |= (uint32_t)record[4 + i] << (8 * i);
    for (unsigned i = 0; i < 8; ++i) usage.last |= (uint64_t)record[60 + i] << (8 * i);
    return usage;
}

static inline int lp_usage_order(LpUsage a, LpUsage b)
{
    if (a.launches != b.launches) return a.launches > b.launches ? -1 : 1;
    return a.last == b.last ? 0 : a.last > b.last ? -1 : 1;
}

static inline int lp_recent_order(LpUsage a, LpUsage b)
{
    return a.last == b.last ? lp_usage_order(a, b) : a.last > b.last ? -1 : 1;
}

static inline uint64_t lp_recent_last(LpUsage usage, uint64_t launched, bool tracking)
{
    if (!tracking) return 0;
    return launched > usage.last ? launched : usage.last;
}

static inline int lp_home_order(bool ap, LpUsage a, bool bp, LpUsage b)
{
    if (ap != bp) return bp - ap;
    return lp_recent_order(a, b);
}

static inline bool lp_search_visible(bool home, bool show_removed, bool hidden)
{
    return home ? hidden == show_removed : show_removed || !hidden;
}

static inline bool lp_ends_with(const wchar_t *text, const wchar_t *tail)
{
    size_t n = wcslen(text), m = wcslen(tail);
    return n >= m && !_wcsicmp(text + n - m, tail);
}

static inline bool lp_starts_with(const wchar_t *text, const wchar_t *head)
{
    return !_wcsnicmp(text, head, wcslen(head));
}

static inline bool lp_skip_app(const wchar_t *name, const wchar_t *target)
{
    static const wchar_t *const bad_ext[] = { L".txt", L".chm", L".pdf", L".htm", L".html", L".url", L".ini", L".log", L".rtf" };
    if (!_wcsicmp(name, L"uninstall") || lp_starts_with(name, L"uninstall ") ||
        lp_starts_with(name, L"uninstall-") || lp_starts_with(name, L"uninstall_") ||
        lp_ends_with(name, L" uninstall")) return true;
    if (lp_contains(target, L"unins0") || lp_ends_with(target, L"\\uninstall.exe") ||
        lp_ends_with(target, L"\\uninst.exe") || lp_starts_with(target, L"http://") ||
        lp_starts_with(target, L"https://")) return true;
    for (size_t i = 0; i < sizeof bad_ext / sizeof bad_ext[0]; i++)
        if (lp_ends_with(target, bad_ext[i])) return true;
    return false;
}

static inline bool lp_rank_match(int view, LpUsage usage)
{
    return view == LP_RECENT ? usage.last != 0 : view == LP_FREQUENT ? usage.launches != 0 : true;
}

#endif
