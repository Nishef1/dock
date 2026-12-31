#ifndef DOCK_SEARCH_MATCH_MODEL_H
#define DOCK_SEARCH_MATCH_MODEL_H

#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

enum { SEARCH_MAX_TOKENS = 6 };

static inline unsigned char search_ascii_lower(unsigned char c)
{
    return c >= 'A' && c <= 'Z' ? (unsigned char)(c + 32) : c;
}

static inline wchar_t search_fold_char(wchar_t c)
{
    if (c >= L'A' && c <= L'Z') return (wchar_t)(c + 32);
    if (c == 0x064A || c == 0x0649 || c == 0x06D2) return 0x06CC;
    if (c == 0x0643) return 0x06A9;
    if (c == 0x0623 || c == 0x0625 || c == 0x0622) return 0x0627;
    if (c == 0x0629) return 0x0647;
    return c < 0x80 ? c : (wchar_t)towlower(c);
}

static inline bool search_is_skip(wchar_t c)
{
    return c == 0x200C || (c >= 0x064B && c <= 0x0652);
}

static inline bool search_is_ascii(const wchar_t *s)
{
    for (; *s; s++)
        if ((unsigned)*s >= 0x80u) return false;
    return true;
}

static inline bool search_word_sep_ascii(unsigned char c)
{
    return !((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'));
}

static inline bool search_word_sep_w(wchar_t c)
{
    return !iswalnum(c) && c != 0x06CC && c != 0x06A9;
}

static inline int search_fold_copy(const wchar_t *src, wchar_t *dst, int cap, bool *word_start, int *orig_len)
{
    int n = 0;
    bool sep = true;
    for (; *src && n < cap - 1; src++) {
        if (search_is_skip(*src)) continue;
        wchar_t f = search_fold_char(*src);
        if (word_start) word_start[n] = sep;
        dst[n++] = f;
        sep = search_word_sep_w(f);
    }
    dst[n] = 0;
    if (orig_len) *orig_len = n;
    return n;
}

static inline int search_split_tokens_w(const wchar_t *query, wchar_t tok[SEARCH_MAX_TOKENS][64], int tlen[SEARCH_MAX_TOKENS])
{
    int nt = 0;
    const wchar_t *p = query;
    while (*p && nt < SEARCH_MAX_TOKENS) {
        while (*p && iswspace(*p)) p++;
        if (!*p) break;
        int k = 0;
        while (*p && !iswspace(*p) && k < 63) {
            if (!search_is_skip(*p)) tok[nt][k++] = search_fold_char(*p);
            p++;
        }
        while (*p && !iswspace(*p)) p++;
        if (k > 0) {
            tok[nt][k] = 0;
            tlen[nt] = k;
            nt++;
        }
    }
    return nt;
}

static inline int search_find_folded_w(const wchar_t *text, int len, const bool *ws, const wchar_t *tok, int tlen, bool *boundary)
{
    bool hit_b = false;
    int first = -1;
    for (int i = 0; i + tlen <= len; i++) {
        if (text[i] != tok[0]) continue;
        int j = 1;
        while (j < tlen && text[i + j] == tok[j]) j++;
        if (j == tlen) {
            if (first < 0) first = i;
            if (!ws || ws[i]) {
                hit_b = true;
                if (boundary) *boundary = true;
                return i;
            }
        }
    }
    if (boundary) *boundary = hit_b;
    return first;
}

static inline bool search_acronym_match_w(const wchar_t *text, int len, const bool *ws, const wchar_t *tok, int tlen)
{
    if (tlen < 2) return false;
    int ti = 0;
    for (int i = 0; i < len && ti < tlen; i++) {
        if (!ws[i]) continue;
        if (text[i] == tok[ti]) ti++;
        else if (ti > 0) ti = text[i] == tok[0] ? 1 : 0;
    }
    return ti == tlen;
}

static inline int search_match_tokens_w(const wchar_t *text, const wchar_t *query)
{
    wchar_t ft[256], fq[128];
    bool ws[256];
    int lt = search_fold_copy(text, ft, 256, ws, NULL);
    int lq = search_fold_copy(query, fq, 128, NULL, NULL);
    while (lq > 0 && iswspace(fq[lq - 1])) fq[--lq] = 0;
    const wchar_t *qstart = fq;
    while (*qstart && iswspace(*qstart)) { qstart++; lq--; }
    if (lq <= 0 || lt <= 0) return 0;
    if (lt == lq && !wcscmp(ft, qstart)) return 5;
    if (lq <= lt && !wcsncmp(ft, qstart, (size_t)lq)) return 4;
    bool bnd = false;
    if (search_find_folded_w(ft, lt, ws, qstart, lq, &bnd) >= 0) return bnd ? 3 : 2;
    wchar_t tok[SEARCH_MAX_TOKENS][64];
    int tlen[SEARCH_MAX_TOKENS];
    int nt = search_split_tokens_w(qstart, tok, tlen);
    if (nt <= 1) return search_acronym_match_w(ft, lt, ws, qstart, lq) ? 3 : 0;
    bool all_bnd = true;
    for (int k = 0; k < nt; k++) {
        bool tb = false;
        if (search_find_folded_w(ft, lt, ws, tok[k], tlen[k], &tb) < 0) {
            if (!search_acronym_match_w(ft, lt, ws, tok[k], tlen[k])) return 0;
            tb = true;
        }
        if (!tb) all_bnd = false;
    }
    return all_bnd ? 3 : 2;
}

static inline int search_ascii_find(const char *hay, int hlen, const char *ndl, int nlen, bool *at_boundary)
{
    if (nlen <= 0 || nlen > hlen) {
        if (at_boundary) *at_boundary = false;
        return -1;
    }
    unsigned char first = search_ascii_lower((unsigned char)ndl[0]);
    int hit = -1;
    bool hit_b = false;
    for (int i = 0; i + nlen <= hlen; i++) {
        if (search_ascii_lower((unsigned char)hay[i]) != first) continue;
        int j = 1;
        while (j < nlen && search_ascii_lower((unsigned char)hay[i + j]) == search_ascii_lower((unsigned char)ndl[j])) j++;
        if (j == nlen) {
            bool b = i == 0 || search_word_sep_ascii((unsigned char)hay[i - 1]);
            if (hit < 0) hit = i;
            if (b) {
                hit_b = true;
                if (at_boundary) *at_boundary = true;
                return i;
            }
        }
    }
    if (at_boundary) *at_boundary = hit_b;
    return hit;
}

static inline int search_stem_len_utf8(const char *name, int len, bool is_dir)
{
    if (is_dir) return len;
    for (int i = len - 1; i > 0 && len - i <= 8; i--)
        if (name[i] == '.') return i;
    return len;
}

static inline int search_ascii_eq_ci(const char *a, int alen, const char *b)
{
    int i = 0;
    while (i < alen && b[i]) {
        if (search_ascii_lower((unsigned char)a[i]) != search_ascii_lower((unsigned char)b[i])) return 0;
        i++;
    }
    return i == alen && b[i] == 0;
}

static inline double search_folder_weight_utf8(const char *folder, int len)
{
    static const char *const high_noise[] = {
        "appdata", "programdata", "winsxs", "cache", "caches", "temp", "tmp",
        "code cache", "gpucache", "cachestorage", "service worker", "crashdumps",
        "site-packages", "__pycache__", "node_modules", ".git", "windowsapps"
    };
    static const char *const mid_noise[] = {
        "build", "dist", "obj", "debug", "release", "_deps", "packages", "logs", ".cache"
    };
    static const char *const user_dirs[] = {
        "desktop", "documents", "downloads", "pictures", "videos", "music", "data", "projects"
    };
    for (size_t i = 0; i < sizeof high_noise / sizeof high_noise[0]; i++)
        if (search_ascii_eq_ci(folder, len, high_noise[i])) return -14.0;
    for (size_t i = 0; i < sizeof mid_noise / sizeof mid_noise[0]; i++)
        if (search_ascii_eq_ci(folder, len, mid_noise[i])) return -6.0;
    for (size_t i = 0; i < sizeof user_dirs / sizeof user_dirs[0]; i++)
        if (search_ascii_eq_ci(folder, len, user_dirs[i])) return 4.0;
    return 0.0;
}

static inline void search_parent_label(const wchar_t *path, wchar_t out[64])
{
    out[0] = 0;
    if (!path || !*path) return;
    size_t len = wcslen(path);
    while (len > 0 && path[len - 1] == L'\\') len--;
    size_t slash1 = len;
    while (slash1 > 0 && path[slash1 - 1] != L'\\') slash1--;
    if (slash1 <= 1) return;
    size_t end = slash1 - 1;
    size_t slash2 = end;
    while (slash2 > 0 && path[slash2 - 1] != L'\\') slash2--;
    size_t plen = end - slash2;
    if (plen == 0) return;
    if (plen >= 64) plen = 63;
    wmemcpy(out, path + slash2, plen);
    out[plen] = 0;
}

#endif
