#include "clipboard_hist.h"
#include "popup.h"
#include "ui.h"
#include "core/platform.h"
#include "core/calendar.h"
#include "search/match_model.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

enum {
    CLIP_CAP = 40,
    CLIP_MAX_CHARS = 4096,
    CLIP_IMG_CAP = 4,
    CLIP_IMG_MAX_BYTES = 4 * 1024 * 1024,
    SNIP_CAP = 32,
    CLIP_WIDTH = 456,
    CLIP_HEADER_H = 44,
    CLIP_SEARCH_H = 38,
    CLIP_FILTER_H = 32,
    CLIP_ROW_H = 56,
    CLIP_PREVIEW_H = 74,
    CLIP_FOOTER_H = 30
};

enum {
    CLIP_TEXT = 0,
    CLIP_URL,
    CLIP_CODE,
    CLIP_COLOR,
    CLIP_EMAIL,
    CLIP_PATH,
    CLIP_IMAGE
};

enum {
    FILT_ALL = 0,
    FILT_PINNED,
    FILT_LINKS,
    FILT_CODE,
    FILT_SNIPPETS,
    FILT_COUNT
};

typedef struct ClipItem {
    wchar_t  *text;
    wchar_t   preview[128];
    wchar_t   sub[64];
    int       len;
    int       lines;
    int       kind;
    bool      pinned;
    bool      has_color;
    Rgba      color;
    ULONGLONG at;
    BYTE     *dib;
    size_t    dib_size;
    int       img_w, img_h;
    Image     thumb;
} ClipItem;

typedef struct Snippet {
    wchar_t trigger[32];
    wchar_t body[256];
} Snippet;

static struct {
    ClipItem items[CLIP_CAP];
    int      count;
    Snippet  snips[SNIP_CAP];
    int      nsnips;
    bool     loaded;
    wchar_t  query[64];
    int      filter;
    int      sel;
    float    scroll;
    bool     focused;
    bool     adding_snip;
    wchar_t  new_trig[32];
    wchar_t  new_body[256];
    float    mx_last, my_last;
} C;

int clipboard_hist_count(void) { return C.count; }

static int hex_val(wchar_t c)
{
    if (c >= L'0' && c <= L'9') return c - L'0';
    if (c >= L'a' && c <= L'f') return c - L'a' + 10;
    if (c >= L'A' && c <= L'F') return c - L'A' + 10;
    return -1;
}

static bool parse_hex_color(const wchar_t *s, Rgba *out)
{
    while (iswspace(*s)) s++;
    if (*s != L'#') return false;
    s++;
    int n = 0;
    while (s[n] && !iswspace(s[n])) n++;
    if (s[n] != 0) {
        const wchar_t *tail = s + n;
        while (iswspace(*tail)) tail++;
        if (*tail) return false;
    }
    if (n != 3 && n != 4 && n != 6 && n != 8) return false;
    int d[8];
    for (int i = 0; i < n; i++) {
        d[i] = hex_val(s[i]);
        if (d[i] < 0) return false;
    }
    if (n == 3 || n == 4) {
        out->r = (float)(d[0] * 17) / 255.f;
        out->g = (float)(d[1] * 17) / 255.f;
        out->b = (float)(d[2] * 17) / 255.f;
        out->a = n == 4 ? (float)(d[3] * 17) / 255.f : 1.f;
    } else {
        out->r = (float)(d[0] * 16 + d[1]) / 255.f;
        out->g = (float)(d[2] * 16 + d[3]) / 255.f;
        out->b = (float)(d[4] * 16 + d[5]) / 255.f;
        out->a = n == 8 ? (float)(d[6] * 16 + d[7]) / 255.f : 1.f;
    }
    return true;
}

static bool parse_rgb_color(const wchar_t *s, Rgba *out)
{
    while (iswspace(*s)) s++;
    if (_wcsnicmp(s, L"rgb(", 4) && _wcsnicmp(s, L"rgba(", 5)) return false;
    const wchar_t *p = wcschr(s, L'(');
    if (!p) return false;
    float r = 0, g = 0, b = 0, a = 1;
    int got = swscanf(p + 1, L"%f , %f , %f , %f", &r, &g, &b, &a);
    if (got < 3) return false;
    if (r < 0 || r > 255 || g < 0 || g > 255 || b < 0 || b > 255) return false;
    if (got == 4 && (a < 0 || a > 1)) return false;
    out->r = r / 255.f;
    out->g = g / 255.f;
    out->b = b / 255.f;
    out->a = got == 4 ? a : 1.f;
    return true;
}

static bool is_url(const wchar_t *s, wchar_t host[64])
{
    while (iswspace(*s)) s++;
    const wchar_t *p = NULL;
    if (!_wcsnicmp(s, L"https://", 8)) p = s + 8;
    else if (!_wcsnicmp(s, L"http://", 7)) p = s + 7;
    else if (!_wcsnicmp(s, L"www.", 4)) p = s;
    else return false;
    if (!*p || iswspace(*p)) return false;
    for (const wchar_t *q = p; *q; q++)
        if (iswspace(*q)) return false;
    int n = 0;
    while (p[n] && p[n] != L'/' && p[n] != L'?' && p[n] != L'#' && p[n] != L':' && n < 63) {
        host[n] = p[n];
        n++;
    }
    host[n] = 0;
    return n >= 3 && wcschr(host, L'.') != NULL;
}

static bool is_email(const wchar_t *s)
{
    while (iswspace(*s)) s++;
    const wchar_t *at = wcschr(s, L'@');
    if (!at || at == s) return false;
    for (const wchar_t *p = s; *p; p++)
        if (iswspace(*p) && *(p + 1)) return false;
    const wchar_t *dot = wcschr(at + 1, L'.');
    return dot && dot > at + 1 && dot[1] != 0 && !iswspace(dot[1]);
}

static bool is_win_path(const wchar_t *s)
{
    while (iswspace(*s)) s++;
    if (((s[0] >= L'A' && s[0] <= L'Z') || (s[0] >= L'a' && s[0] <= L'z')) && s[1] == L':' && (s[2] == L'\\' || s[2] == L'/'))
        return true;
    return s[0] == L'\\' && s[1] == L'\\';
}

static bool looks_like_code(const wchar_t *s, int lines)
{
    static const wchar_t *const cues[] = {
        L"#include", L"function ", L"const ", L"return ", L"import ", L"class ",
        L"static ", L"public ", L"private ", L"def ", L"SELECT ", L"FROM ",
        L"CREATE ", L"=>", L"::", L"->", L"</", L"/>", L"git ", L"npm ", L"cmake "
    };
    int hits = 0;
    for (size_t i = 0; i < ARRAYSIZE(cues); i++)
        if (wcsstr(s, cues[i])) hits++;
    if (hits >= 1 && (wcschr(s, L'{') || wcschr(s, L'(') || wcschr(s, L';') || wcsstr(s, L"git ") || wcsstr(s, L"npm ") || wcsstr(s, L"cmake ")))
        return true;
    if (lines >= 2 && wcschr(s, L'{') && wcschr(s, L'}')) return true;
    return hits >= 2;
}

static int count_lines(const wchar_t *s)
{
    int lines = 1;
    for (; *s; s++)
        if (*s == L'\n') lines++;
    return lines;
}

static void make_preview(const wchar_t *src, int kind, wchar_t out[128])
{
    if (kind == CLIP_URL) {
        while (iswspace(*src)) src++;
        if (!_wcsnicmp(src, L"https://", 8)) src += 8;
        else if (!_wcsnicmp(src, L"http://", 7)) src += 7;
    }
    int n = 0;
    bool space = true;
    for (; *src && n < 127; src++) {
        wchar_t ch = *src;
        if (ch == L'\r' || ch == L'\n' || ch == L'\t' || ch == L' ') {
            if (!space) {
                out[n++] = L' ';
                space = true;
            }
            continue;
        }
        out[n++] = ch;
        space = false;
    }
    while (n && out[n - 1] == L' ') n--;
    out[n] = 0;
}

static void classify_item(ClipItem *item)
{
    if (item->kind == CLIP_IMAGE) return;
    item->lines = count_lines(item->text);
    item->has_color = false;
    item->sub[0] = 0;
    wchar_t host[64] = L"";
    if (item->len <= 40 && (parse_hex_color(item->text, &item->color) || parse_rgb_color(item->text, &item->color))) {
        item->kind = CLIP_COLOR;
        item->has_color = true;
        wcscpy(item->sub, L"Color");
    } else if (item->lines == 1 && is_url(item->text, host)) {
        item->kind = CLIP_URL;
        wcscpy(item->sub, host);
    } else if (item->lines == 1 && is_email(item->text)) {
        item->kind = CLIP_EMAIL;
        wcscpy(item->sub, L"Email");
    } else if (item->lines == 1 && is_win_path(item->text)) {
        item->kind = CLIP_PATH;
        search_parent_label(item->text, item->sub);
        if (!item->sub[0]) wcscpy(item->sub, L"Path");
    } else if (looks_like_code(item->text, item->lines)) {
        item->kind = CLIP_CODE;
        if (item->lines > 1) swprintf(item->sub, ARRAYSIZE(item->sub), L"Code \x00B7 %d lines", item->lines);
        else wcscpy(item->sub, L"Code");
    } else {
        item->kind = CLIP_TEXT;
        if (item->lines > 1) swprintf(item->sub, ARRAYSIZE(item->sub), L"%d lines", item->lines);
    }
    make_preview(item->text, item->kind, item->preview);
}

static void free_item(ClipItem *item)
{
    free(item->text);
    free(item->dib);
    image_free(&item->thumb);
    memset(item, 0, sizeof *item);
}

static char *wide_to_utf8(const wchar_t *w, int *out_len)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    if (n <= 1) return NULL;
    char *s = malloc((size_t)n);
    if (!s) return NULL;
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    if (out_len) *out_len = n - 1;
    return s;
}

static wchar_t *utf8_to_wide(const char *s, int len)
{
    int n = MultiByteToWideChar(CP_UTF8, 0, s, len, NULL, 0);
    if (n <= 0) return NULL;
    wchar_t *w = malloc(((size_t)n + 1) * sizeof *w);
    if (!w) return NULL;
    MultiByteToWideChar(CP_UTF8, 0, s, len, w, n);
    w[n] = 0;
    return w;
}

static void save_pinned(void)
{
    wchar_t path[PATH_CAP], tmp[PATH_CAP + 8];
    if (!app_data_path(L"pinned_clips.txt", path)) return;
    swprintf(tmp, ARRAYSIZE(tmp), L"%ls.tmp", path);
    FILE *f = _wfopen(tmp, L"wb");
    if (!f) return;
    for (int i = 0; i < C.count; i++) {
        if (!C.items[i].pinned || !C.items[i].text) continue;
        int len = 0;
        char *u8 = wide_to_utf8(C.items[i].text, &len);
        if (!u8) continue;
        fprintf(f, "CLIP1 %d\n", len);
        fwrite(u8, 1, (size_t)len, f);
        fputc('\n', f);
        free(u8);
    }
    fclose(f);
    MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING);
}

static void load_pinned(void)
{
    wchar_t path[PATH_CAP];
    if (!app_data_path(L"pinned_clips.txt", path)) return;
    FILE *f = _wfopen(path, L"rb");
    if (!f) return;
    char head[64];
    while (C.count < CLIP_CAP && fgets(head, (int)sizeof head, f)) {
        int len = 0;
        if (sscanf(head, "CLIP1 %d", &len) != 1 || len <= 0 || len > CLIP_MAX_CHARS * 4) break;
        char *u8 = malloc((size_t)len + 1);
        if (!u8) break;
        size_t got = fread(u8, 1, (size_t)len, f);
        fgetc(f);
        u8[got] = 0;
        if ((int)got == len) {
            wchar_t *w = utf8_to_wide(u8, len);
            if (w && w[0]) {
                ClipItem *it = &C.items[C.count++];
                memset(it, 0, sizeof *it);
                it->text = w;
                it->len = (int)wcslen(w);
                it->pinned = true;
                it->at = GetTickCount64();
                classify_item(it);
            } else free(w);
        }
        free(u8);
    }
    fclose(f);
}

static void save_snippets(void)
{
    wchar_t path[PATH_CAP], tmp[PATH_CAP + 8];
    if (!app_data_path(L"snippets.txt", path)) return;
    swprintf(tmp, ARRAYSIZE(tmp), L"%ls.tmp", path);
    FILE *f = _wfopen(tmp, L"wb");
    if (!f) return;
    for (int i = 0; i < C.nsnips; i++) {
        int tl = 0, bl = 0;
        char *t = wide_to_utf8(C.snips[i].trigger, &tl);
        char *b = wide_to_utf8(C.snips[i].body, &bl);
        if (t && b) {
            fprintf(f, "SNIP1 %d %d\n", tl, bl);
            fwrite(t, 1, (size_t)tl, f);
            fputc('\n', f);
            fwrite(b, 1, (size_t)bl, f);
            fputc('\n', f);
        }
        free(t);
        free(b);
    }
    fclose(f);
    MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING);
}

static void seed_default_snippets(void)
{
    static const struct { const wchar_t *t, *b; } defs[] = {
        { L";date", L"{{date}}" },
        { L";jdate", L"{{jdate}}" },
        { L";time", L"{{time}}" },
        { L";datetime", L"{{datetime}}" },
    };
    for (size_t i = 0; i < ARRAYSIZE(defs) && C.nsnips < SNIP_CAP; i++) {
        wcscpy(C.snips[C.nsnips].trigger, defs[i].t);
        wcscpy(C.snips[C.nsnips].body, defs[i].b);
        C.nsnips++;
    }
}

static void load_snippets(void)
{
    wchar_t path[PATH_CAP];
    if (!app_data_path(L"snippets.txt", path)) return;
    FILE *f = _wfopen(path, L"rb");
    if (!f) {
        seed_default_snippets();
        return;
    }
    char head[64];
    while (C.nsnips < SNIP_CAP && fgets(head, (int)sizeof head, f)) {
        int tl = 0, bl = 0;
        if (sscanf(head, "SNIP1 %d %d", &tl, &bl) != 2 || tl <= 0 || tl > 128 || bl <= 0 || bl > 1024) break;
        char *t = malloc((size_t)tl + 1), *b = malloc((size_t)bl + 1);
        if (!t || !b) { free(t); free(b); break; }
        size_t gt = fread(t, 1, (size_t)tl, f); fgetc(f);
        size_t gb = fread(b, 1, (size_t)bl, f); fgetc(f);
        t[gt] = 0; b[gb] = 0;
        if ((int)gt == tl && (int)gb == bl) {
            wchar_t *wt = utf8_to_wide(t, tl), *wb = utf8_to_wide(b, bl);
            if (wt && wb) {
                wcsncpy(C.snips[C.nsnips].trigger, wt, 31);
                wcsncpy(C.snips[C.nsnips].body, wb, 255);
                C.nsnips++;
            }
            free(wt);
            free(wb);
        }
        free(t);
        free(b);
    }
    fclose(f);
}

void clipboard_hist_load(void)
{
    if (C.loaded) return;
    C.loaded = true;
    load_pinned();
    load_snippets();
}

static void expand_snippet_text(const wchar_t *src, wchar_t *out, int cap)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    CalDate g = { st.wYear, st.wMonth, st.wDay };
    CalDate j = solar_from_gregorian(g);
    wchar_t date_s[32], jdate_s[32], time_s[16], dt_s[48];
    swprintf(date_s, ARRAYSIZE(date_s), L"%04u-%02u-%02u", st.wYear, st.wMonth, st.wDay);
    swprintf(jdate_s, ARRAYSIZE(jdate_s), L"%04d/%02d/%02d", j.year, j.month, j.day);
    swprintf(time_s, ARRAYSIZE(time_s), L"%02u:%02u", st.wHour, st.wMinute);
    swprintf(dt_s, ARRAYSIZE(dt_s), L"%ls %ls", date_s, time_s);

    int o = 0;
    for (const wchar_t *p = src; *p && o < cap - 1;) {
        const wchar_t *rep = NULL;
        size_t adv = 0;
        if (!wcsncmp(p, L"{{date}}", 8)) { rep = date_s; adv = 8; }
        else if (!wcsncmp(p, L"{{jdate}}", 9)) { rep = jdate_s; adv = 9; }
        else if (!wcsncmp(p, L"{{time}}", 8)) { rep = time_s; adv = 8; }
        else if (!wcsncmp(p, L"{{datetime}}", 12)) { rep = dt_s; adv = 12; }
        if (rep) {
            size_t rl = wcslen(rep);
            for (size_t k = 0; k < rl && o < cap - 1; k++) out[o++] = rep[k];
            p += adv;
        } else {
            out[o++] = *p++;
        }
    }
    out[o] = 0;
}

int clipboard_snippets_match(const wchar_t *query, wchar_t (*triggers)[32], wchar_t (*expanded)[256], int cap)
{
    clipboard_hist_load();
    if (!query || !query[0] || cap <= 0) return 0;
    int n = 0;
    for (int i = 0; i < C.nsnips && n < cap; i++) {
        if (search_match_tokens_w(C.snips[i].trigger, query) <= 0 &&
            search_match_tokens_w(C.snips[i].body, query) <= 0) continue;
        wcscpy(triggers[n], C.snips[i].trigger);
        expand_snippet_text(C.snips[i].body, expanded[n], 256);
        n++;
    }
    return n;
}

void clipboard_hist_clear(void)
{
    for (int i = 0; i < C.count; i++) free_item(&C.items[i]);
    C.count = 0;
    C.scroll = 0.f;
    C.sel = 0;
}

static void clear_unpinned(void)
{
    int kept = 0;
    for (int i = 0; i < C.count; i++) {
        if (C.items[i].pinned) {
            if (kept != i) C.items[kept] = C.items[i];
            kept++;
        } else {
            free_item(&C.items[i]);
        }
    }
    C.count = kept;
    C.scroll = 0.f;
    C.sel = 0;
}

static int pinned_count(void)
{
    int n = 0;
    for (int i = 0; i < C.count; i++)
        if (C.items[i].pinned) n++;
    return n;
}

static int image_count(void)
{
    int n = 0;
    for (int i = 0; i < C.count; i++)
        if (C.items[i].kind == CLIP_IMAGE) n++;
    return n;
}

static bool excluded_format(void)
{
    static UINT exclude_fmt, can_upload;
    if (!exclude_fmt) {
        exclude_fmt = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
        can_upload = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    }
    if (exclude_fmt && IsClipboardFormatAvailable(exclude_fmt)) return true;
    if (can_upload && IsClipboardFormatAvailable(can_upload)) {
        HANDLE h = GetClipboardData(can_upload);
        const DWORD *flag = h ? GlobalLock(h) : NULL;
        bool deny = flag && *flag == 0;
        if (flag) GlobalUnlock(h);
        if (deny) return true;
    }
    return false;
}

static void sort_pinned_top(void)
{
    ClipItem tmp[CLIP_CAP];
    int n = 0;
    for (int i = 0; i < C.count; i++)
        if (C.items[i].pinned) tmp[n++] = C.items[i];
    for (int i = 0; i < C.count; i++)
        if (!C.items[i].pinned) tmp[n++] = C.items[i];
    memcpy(C.items, tmp, (size_t)n * sizeof C.items[0]);
}

static bool build_dib_thumb(const BYTE *dib, size_t dib_size, int *out_w, int *out_h, Image *thumb)
{
    if (dib_size < sizeof(BITMAPINFOHEADER)) return false;
    const BITMAPINFOHEADER *bh = (const BITMAPINFOHEADER *)dib;
    if (bh->biWidth <= 0 || bh->biHeight == 0 || (bh->biBitCount != 24 && bh->biBitCount != 32)) return false;
    int sw = bh->biWidth, sh = bh->biHeight < 0 ? -bh->biHeight : bh->biHeight;
    bool top_down = bh->biHeight < 0;
    int bpp = bh->biBitCount / 8;
    int stride = ((sw * bpp) + 3) & ~3;
    size_t hdr = bh->biSize;
    if (bh->biCompression == BI_BITFIELDS && bh->biSize == sizeof(BITMAPINFOHEADER)) hdr += 12;
    if (hdr + (size_t)stride * (size_t)sh > dib_size) return false;
    *out_w = sw;
    *out_h = sh;
    float scale = fminf(96.f / (float)sw, 64.f / (float)sh);
    if (scale > 1.f) scale = 1.f;
    int tw = (int)fmaxf(1.f, roundf((float)sw * scale));
    int th = (int)fmaxf(1.f, roundf((float)sh * scale));
    if (!image_alloc(thumb, tw, th)) return false;
    const BYTE *bits = dib + hdr;
    for (int y = 0; y < th; y++) {
        int sy = y * sh / th;
        int row = top_down ? sy : (sh - 1 - sy);
        const BYTE *src = bits + (size_t)row * (size_t)stride;
        for (int x = 0; x < tw; x++) {
            int sx = x * sw / tw;
            const BYTE *p = src + sx * bpp;
            uint32_t b = p[0], g = p[1], r = p[2];
            thumb->px[(size_t)y * (size_t)tw + (size_t)x] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
    return true;
}

static bool copy_dib_to_clipboard(HWND owner, const BYTE *dib, size_t size)
{
    if (!dib || !size || !OpenClipboard(owner)) return false;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, size);
    if (!mem) { CloseClipboard(); return false; }
    void *dst = GlobalLock(mem);
    if (!dst) { GlobalFree(mem); CloseClipboard(); return false; }
    memcpy(dst, dib, size);
    GlobalUnlock(mem);
    EmptyClipboard();
    if (!SetClipboardData(CF_DIB, mem)) {
        CloseClipboard();
        GlobalFree(mem);
        return false;
    }
    CloseClipboard();
    return true;
}

static void insert_item(ClipItem *item)
{
    if (item->kind == CLIP_IMAGE && image_count() >= CLIP_IMG_CAP) {
        for (int i = C.count - 1; i >= 0; i--) {
            if (C.items[i].kind == CLIP_IMAGE && !C.items[i].pinned) {
                free_item(&C.items[i]);
                memmove(&C.items[i], &C.items[i + 1], (size_t)(C.count - i - 1) * sizeof C.items[0]);
                C.count--;
                break;
            }
        }
    }
    if (C.count == CLIP_CAP) {
        int drop = C.count - 1;
        while (drop >= 0 && C.items[drop].pinned) drop--;
        if (drop < 0) {
            free_item(item);
            return;
        }
        free_item(&C.items[drop]);
        memmove(&C.items[drop], &C.items[drop + 1], (size_t)(C.count - drop - 1) * sizeof C.items[0]);
        C.count--;
    }
    int insert_at = pinned_count();
    if (insert_at < C.count)
        memmove(&C.items[insert_at + 1], &C.items[insert_at], (size_t)(C.count - insert_at) * sizeof C.items[0]);
    C.items[insert_at] = *item;
    C.count++;
}

void clipboard_hist_capture(HWND owner)
{
    clipboard_hist_load();
    if (!OpenClipboard(owner)) return;
    if (excluded_format()) {
        CloseClipboard();
        return;
    }
    if (IsClipboardFormatAvailable(CF_UNICODETEXT)) {
        HANDLE h = GetClipboardData(CF_UNICODETEXT);
        const wchar_t *src = h ? GlobalLock(h) : NULL;
        wchar_t *copy = NULL;
        int len = 0;
        if (src) {
            size_t full = wcsnlen(src, CLIP_MAX_CHARS);
            len = (int)full;
            if (len > 0) {
                copy = malloc(((size_t)len + 1) * sizeof *copy);
                if (copy) {
                    memcpy(copy, src, (size_t)len * sizeof *copy);
                    copy[len] = 0;
                }
            }
            GlobalUnlock(h);
        }
        CloseClipboard();
        if (!copy) return;
        ClipItem probe = {0};
        probe.text = copy;
        probe.len = len;
        probe.at = GetTickCount64();
        classify_item(&probe);
        if (!probe.preview[0]) {
            free(copy);
            return;
        }
        for (int i = 0; i < C.count; i++) {
            if (C.items[i].text && C.items[i].len == len && !wcscmp(C.items[i].text, copy)) {
                bool was_pinned = C.items[i].pinned;
                C.items[i].at = probe.at;
                free(copy);
                if (i > 0) {
                    ClipItem moved = C.items[i];
                    memmove(&C.items[1], &C.items[0], (size_t)i * sizeof C.items[0]);
                    C.items[0] = moved;
                    C.items[0].pinned = was_pinned;
                    sort_pinned_top();
                }
                return;
            }
        }
        insert_item(&probe);
        return;
    }
    if (IsClipboardFormatAvailable(CF_DIB)) {
        HANDLE h = GetClipboardData(CF_DIB);
        SIZE_T sz = h ? GlobalSize(h) : 0;
        const BYTE *src = h && sz > sizeof(BITMAPINFOHEADER) && sz <= CLIP_IMG_MAX_BYTES ? GlobalLock(h) : NULL;
        BYTE *dib = NULL;
        if (src) {
            dib = malloc(sz);
            if (dib) memcpy(dib, src, sz);
            GlobalUnlock(h);
        }
        CloseClipboard();
        if (!dib) return;
        for (int i = 0; i < C.count; i++) {
            if (C.items[i].kind == CLIP_IMAGE && C.items[i].dib_size == sz && !memcmp(C.items[i].dib, dib, sz)) {
                C.items[i].at = GetTickCount64();
                free(dib);
                return;
            }
        }
        ClipItem probe = {0};
        probe.kind = CLIP_IMAGE;
        probe.dib = dib;
        probe.dib_size = sz;
        probe.at = GetTickCount64();
        if (!build_dib_thumb(dib, sz, &probe.img_w, &probe.img_h, &probe.thumb)) {
            free_item(&probe);
            return;
        }
        swprintf(probe.preview, ARRAYSIZE(probe.preview), L"Image %d \x00D7 %d", probe.img_w, probe.img_h);
        swprintf(probe.sub, ARRAYSIZE(probe.sub), L"Image \x00B7 %u KB", (unsigned)(sz / 1024u));
        insert_item(&probe);
        return;
    }
    CloseClipboard();
}

static void format_age(ULONGLONG at, wchar_t out[24])
{
    ULONGLONG now = GetTickCount64();
    ULONGLONG sec = now >= at ? (now - at) / 1000ull : 0;
    if (sec < 10) wcscpy(out, L"Just now");
    else if (sec < 60) swprintf(out, 24, L"%llus ago", (unsigned long long)sec);
    else if (sec < 3600) swprintf(out, 24, L"%llum ago", (unsigned long long)(sec / 60));
    else if (sec < 86400) swprintf(out, 24, L"%lluh ago", (unsigned long long)(sec / 3600));
    else swprintf(out, 24, L"%llud ago", (unsigned long long)(sec / 86400));
}

static const wchar_t *kind_glyph(int kind)
{
    switch (kind) {
    case CLIP_URL:   return GL_SEARCH;
    case CLIP_CODE:  return GL_CODE;
    case CLIP_EMAIL: return GL_ENVELOPE;
    case CLIP_PATH:  return GL_FOLDER;
    case CLIP_IMAGE: return GL_IMAGE;
    default:         return GL_DOC;
    }
}

static Rgba kind_tint(const UiTheme *th, int kind)
{
    switch (kind) {
    case CLIP_URL:   return (Rgba){0.20f, 0.56f, 0.96f, 0.18f};
    case CLIP_CODE:  return (Rgba){0.55f, 0.36f, 0.94f, 0.18f};
    case CLIP_EMAIL: return (Rgba){0.18f, 0.70f, 0.52f, 0.18f};
    case CLIP_PATH:  return (Rgba){0.92f, 0.62f, 0.16f, 0.18f};
    case CLIP_IMAGE: return (Rgba){0.94f, 0.38f, 0.56f, 0.18f};
    default:         return th->tile_on;
    }
}

static Rgba kind_fg(const UiTheme *th, int kind)
{
    switch (kind) {
    case CLIP_URL:   return th->dark ? (Rgba){0.45f, 0.75f, 1.00f, 1.f} : (Rgba){0.08f, 0.40f, 0.85f, 1.f};
    case CLIP_CODE:  return th->dark ? (Rgba){0.74f, 0.60f, 1.00f, 1.f} : (Rgba){0.42f, 0.22f, 0.82f, 1.f};
    case CLIP_EMAIL: return th->dark ? (Rgba){0.40f, 0.88f, 0.70f, 1.f} : (Rgba){0.08f, 0.52f, 0.38f, 1.f};
    case CLIP_PATH:  return th->dark ? (Rgba){1.00f, 0.78f, 0.38f, 1.f} : (Rgba){0.74f, 0.44f, 0.04f, 1.f};
    case CLIP_IMAGE: return th->dark ? (Rgba){1.00f, 0.56f, 0.70f, 1.f} : (Rgba){0.78f, 0.18f, 0.38f, 1.f};
    default:         return th->text2;
    }
}

static bool passes_filter(const ClipItem *item, int filt)
{
    if (filt == FILT_PINNED) return item->pinned;
    if (filt == FILT_LINKS) return item->kind == CLIP_URL || item->kind == CLIP_EMAIL;
    if (filt == FILT_CODE) return item->kind == CLIP_CODE || item->kind == CLIP_COLOR || item->kind == CLIP_PATH || item->kind == CLIP_IMAGE;
    return true;
}

static bool matches_query(const ClipItem *item, const wchar_t *query)
{
    if (!query[0]) return true;
    if (search_match_tokens_w(item->preview, query) > 0) return true;
    if (item->sub[0] && search_match_tokens_w(item->sub, query) > 0) return true;
    if (!item->text) return false;
    if (item->len <= 256) return search_match_tokens_w(item->text, query) > 0;
    wchar_t head[256];
    wcsncpy(head, item->text, 255);
    head[255] = 0;
    return search_match_tokens_w(head, query) > 0;
}

static void remove_at(int idx)
{
    if (idx < 0 || idx >= C.count) return;
    bool was_pinned = C.items[idx].pinned;
    free_item(&C.items[idx]);
    memmove(&C.items[idx], &C.items[idx + 1], (size_t)(C.count - idx - 1) * sizeof C.items[0]);
    C.count--;
    if (was_pinned) save_pinned();
}

static void toggle_pin(int idx)
{
    if (idx < 0 || idx >= C.count || C.items[idx].kind == CLIP_IMAGE) return;
    C.items[idx].pinned = !C.items[idx].pinned;
    sort_pinned_top();
    save_pinned();
}

static void apply_item(HWND hwnd, const ClipItem *it)
{
    if (it->kind == CLIP_IMAGE) copy_dib_to_clipboard(hwnd, it->dib, it->dib_size);
    else if (it->text) clipboard_set_text(hwnd, it->text);
}

static void draw_wrap_preview(Ui *u, const wchar_t *text, float x, float y, float w, int lines, int px, Rgba col)
{
    float s = u->s, line_h = 16.f * s;
    const wchar_t *p = text;
    for (int l = 0; l < lines && *p; l++) {
        while (*p == L'\r' || *p == L'\n') p++;
        if (!*p) break;
        wchar_t buf[160];
        int n = 0;
        while (p[n] && p[n] != L'\r' && p[n] != L'\n' && n < 159) {
            buf[n] = p[n] == L'\t' ? L' ' : p[n];
            n++;
        }
        buf[n] = 0;
        p += n;
        ui_draw_text(u->c, buf, x, y + (float)l * line_h, px, FW_NORMAL, col, UI_LEFT, w);
    }
}

static void draw_badge(Ui *u, const ClipItem *item, float x, float cy, float size)
{
    float s = u->s;
    float r = 8.f * s;
    if (item->has_color) {
        Rgba rim = u->th.dark ? (Rgba){1.f, 1.f, 1.f, 0.25f} : (Rgba){0.f, 0.f, 0.f, 0.16f};
        canvas_rrect(u->c, x, cy - size * 0.5f, size, size, r, item->color, rim, s);
    } else if (item->kind == CLIP_IMAGE && item->thumb.px) {
        float sc = fminf(size / (float)item->thumb.w, size / (float)item->thumb.h);
        float iw = (float)item->thumb.w * sc, ih = (float)item->thumb.h * sc;
        canvas_image(u->c, &item->thumb, x + (size - iw) * 0.5f, cy - ih * 0.5f, iw, 1.f, 1.f);
    } else {
        Rgba bg = kind_tint(&u->th, item->kind);
        canvas_rrect(u->c, x, cy - size * 0.5f, size, size, r, bg, bg, 0.f);
        ui_draw_glyph(u->c, kind_glyph(item->kind), x + size * 0.5f, cy, (int)lroundf(14.f * s), kind_fg(&u->th, item->kind));
    }
}

static void draw_snippets(Popup *p, Ui *u, float x, float y, float w, float footer_top)
{
    float s = u->s;
    if (C.adding_snip) {
        ui_draw_text(u->c, L"New Snippet", x, y + 12.f * s, (int)lroundf(12.f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, w);
        y += 28.f * s;
        ui_text_field(u, 501, x, y, w, 30.f * s, C.new_trig, ARRAYSIZE(C.new_trig), L"Trigger (e.g. ;email)", NULL, false);
        y += 38.f * s;
        ui_text_field(u, 502, x, y, w, 30.f * s, C.new_body, ARRAYSIZE(C.new_body), L"Text ({{date}}, {{jdate}}, {{time}})", NULL, false);
        y += 40.f * s;
        float bw = (w - 8.f * s) * 0.5f;
        if (ui_row(u, 503, x, y, bw, 30.f * s, NULL, L"Save", NULL, false, C.new_trig[0] && C.new_body[0], true)) {
            if (C.nsnips < SNIP_CAP) {
                wcscpy(C.snips[C.nsnips].trigger, C.new_trig);
                wcscpy(C.snips[C.nsnips].body, C.new_body);
                C.nsnips++;
                save_snippets();
            }
            C.adding_snip = false;
            C.new_trig[0] = C.new_body[0] = 0;
            u->again = true;
            return;
        }
        if (ui_row(u, 504, x + bw + 8.f * s, y, bw, 30.f * s, NULL, L"Cancel", NULL, false, true, false)) {
            C.adding_snip = false;
            u->again = true;
            return;
        }
        return;
    }
    int matched[SNIP_CAP], nmatch = 0;
    for (int i = 0; i < C.nsnips; i++) {
        if (!C.query[0] || search_match_tokens_w(C.snips[i].trigger, C.query) > 0 ||
            search_match_tokens_w(C.snips[i].body, C.query) > 0) matched[nmatch++] = i;
    }
    float list_h = footer_top - y - 40.f * s;
    float row_h = 46.f * s;
    int visible = (int)fmaxf(1.f, floorf(list_h / row_h));
    for (int k = 0; k < visible && k < nmatch; k++) {
        int idx = matched[k];
        float ry = y + (float)k * row_h;
        bool inside = ui_inside(u, x, ry + 2.f * s, w, row_h - 4.f * s);
        if (inside) canvas_rrect(u->c, x, ry + 2.f * s, w, row_h - 4.f * s, 9.f * s, u->th.hover, u->th.hover, 0.f);
        wchar_t exp[256];
        expand_snippet_text(C.snips[idx].body, exp, ARRAYSIZE(exp));
        ui_draw_text(u->c, C.snips[idx].trigger, x + 10.f * s, ry + row_h * 0.5f - 7.f * s,
                     (int)lroundf(12.5f * s), FW_SEMIBOLD, u->th.accent, UI_LEFT, w - 46.f * s);
        ui_draw_text(u->c, exp, x + 10.f * s, ry + row_h * 0.5f + 9.f * s,
                     (int)lroundf(11.f * s), FW_NORMAL, u->th.text2, UI_LEFT, w - 46.f * s);
        bool hit_del = inside && ui_plain_button(u, 600 + idx, x + w - 16.f * s, ry + row_h * 0.5f, 11.f * s, GL_CLOSE, true);
        if (hit_del) {
            memmove(&C.snips[idx], &C.snips[idx + 1], (size_t)(C.nsnips - idx - 1) * sizeof C.snips[0]);
            C.nsnips--;
            save_snippets();
            u->again = true;
            return;
        }
        if (inside && u->released && !u->consumed && !hit_del && u->active == 0) {
            u->consumed = true;
            clipboard_set_text(p->hwnd, exp);
            p->done = true;
            return;
        }
    }
    if (ui_row(u, 500, x, footer_top - 34.f * s, w, 28.f * s, GL_ADD, L"Add Snippet", NULL, false, C.nsnips < SNIP_CAP, false)) {
        C.adding_snip = true;
        C.new_trig[0] = C.new_body[0] = 0;
        u->focus = 501;
        u->again = true;
    }
}

static void draw_history(Popup *p, Ui *u)
{
    float s = u->s, pad = 12.f * s;
    float x = p->ox + pad, w = p->w * s - 2.f * pad;
    float y = p->oy;

    float hcy = y + CLIP_HEADER_H * 0.5f * s;
    Rgba pill_bg = u->th.dark ? (Rgba){u->th.accent.r, u->th.accent.g, u->th.accent.b, 0.22f}
                              : (Rgba){u->th.accent.r, u->th.accent.g, u->th.accent.b, 0.14f};
    canvas_rrect(u->c, x, hcy - 13.f * s, 26.f * s, 26.f * s, 8.f * s, pill_bg, pill_bg, 0.f);
    ui_draw_glyph(u->c, L"\xF160", x + 13.f * s, hcy, (int)lroundf(14.f * s), u->th.accent);
    ui_draw_text(u->c, L"Clipboard", x + 34.f * s, hcy, (int)lroundf(14.f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, 140.f * s);
    int pins = pinned_count();
    wchar_t badge[48];
    if (pins) swprintf(badge, ARRAYSIZE(badge), L"%d  \x00B7  %d pinned", C.count, pins);
    else swprintf(badge, ARRAYSIZE(badge), L"%d", C.count);
    if (C.count && C.filter != FILT_SNIPPETS) {
        float bx = x + 34.f * s + ui_text_w(L"Clipboard", (int)lroundf(14.f * s), FW_SEMIBOLD) + 8.f * s;
        int bpx = (int)lroundf(10.5f * s);
        float bw = ui_text_w(badge, bpx, FW_MEDIUM) + 12.f * s;
        canvas_rrect(u->c, bx, hcy - 9.f * s, bw, 18.f * s, 9.f * s, u->th.tile_on, u->th.tile_on, 0.f);
        ui_draw_text(u->c, badge, bx + bw * 0.5f, hcy, bpx, FW_MEDIUM, u->th.text2, UI_CENTER, bw);
    }
    int unpinned = C.count - pins;
    if (C.filter != FILT_SNIPPETS && unpinned > 0) {
        const wchar_t *clr = pins ? L"Clear Unpinned" : L"Clear All";
        if (ui_link(u, 410, x + w, hcy, clr, (int)lroundf(11.f * s), UI_RIGHT)) {
            clear_unpinned();
            u->again = true;
            return;
        }
    }
    y += CLIP_HEADER_H * s;

    if (!C.focused) {
        u->focus = 10;
        C.focused = true;
    }
    float sw_w = C.query[0] ? w - 26.f * s : w;
    bool enter = false;
    if (!C.adding_snip)
        enter = ui_text_field(u, 10, x, y, sw_w, 32.f * s, C.query, ARRAYSIZE(C.query),
                              C.filter == FILT_SNIPPETS ? L"Search snippets…" : L"Search clips, URLs, code, images…", GL_SEARCH, false);
    if (!C.adding_snip && C.query[0] && ui_round_button(u, 11, x + w - 12.f * s, y + 16.f * s, 11.f * s, GL_CLOSE, false, true)) {
        C.query[0] = 0;
        C.sel = 0;
        C.scroll = 0.f;
        u->again = true;
        return;
    }
    y += CLIP_SEARCH_H * s;

    static const wchar_t *const filt_names[FILT_COUNT] = { L"All", L"Pinned", L"Links", L"Code", L"Snippets" };
    float chip_gap = 5.f * s;
    float chip_w = (w - (float)(FILT_COUNT - 1) * chip_gap) / (float)FILT_COUNT;
    for (int f = 0; f < FILT_COUNT; f++) {
        float cx = x + (float)f * (chip_w + chip_gap);
        bool on = C.filter == f;
        Rgba bg = on ? u->th.select : u->th.tile;
        Rgba rim = on ? u->th.select : u->th.sep;
        Rgba fg = on ? u->th.on_select : u->th.text2;
        if (ui_inside(u, cx, y, chip_w, 24.f * s) && !on) bg = u->th.hover;
        canvas_rrect(u->c, cx, y, chip_w, 24.f * s, 12.f * s, bg, rim, on ? 0.f : 0.75f * s);
        ui_draw_text(u->c, filt_names[f], cx + chip_w * 0.5f, y + 12.f * s, (int)lroundf(10.5f * s),
                     on ? FW_SEMIBOLD : FW_MEDIUM, fg, UI_CENTER, chip_w - 6.f * s);
        if (ui_inside(u, cx, y, chip_w, 24.f * s) && u->released && !u->consumed) {
            u->consumed = true;
            C.filter = f;
            C.adding_snip = false;
            C.sel = 0;
            C.scroll = 0.f;
            u->again = true;
            return;
        }
    }
    y += CLIP_FILTER_H * s;
    ui_separator(u, x, y, w);
    y += 4.f * s;

    float footer_top = p->oy + p->h * s - CLIP_FOOTER_H * s;
    if (u->key == VK_TAB && !C.adding_snip) {
        int step = (GetKeyState(VK_SHIFT) & 0x8000) ? FILT_COUNT - 1 : 1;
        C.filter = (C.filter + step) % FILT_COUNT;
        C.sel = 0;
        C.scroll = 0.f;
        u->key = 0;
        u->again = true;
        return;
    }
    if (C.filter == FILT_SNIPPETS) {
        draw_snippets(p, u, x, y, w, footer_top);
        ui_separator(u, x, footer_top, w);
        ui_draw_text(u->c, L"Click snippet to copy  \x00B7  Vars: {{date}} {{jdate}} {{time}}",
                     x, footer_top + CLIP_FOOTER_H * 0.5f * s, (int)lroundf(10.f * s), FW_NORMAL, u->th.text3, UI_LEFT, w - 34.f * s);
        ui_draw_text(u->c, L"Esc", x + w, footer_top + CLIP_FOOTER_H * 0.5f * s, (int)lroundf(10.f * s), FW_MEDIUM, u->th.text3, UI_RIGHT, 30.f * s);
        return;
    }

    int matched[CLIP_CAP], nmatch = 0;
    for (int i = 0; i < C.count; i++)
        if (passes_filter(&C.items[i], C.filter) && matches_query(&C.items[i], C.query))
            matched[nmatch++] = i;

    if (C.sel >= nmatch) C.sel = nmatch ? nmatch - 1 : 0;
    if (C.sel < 0) C.sel = 0;

    if (u->key == VK_DOWN && nmatch) { C.sel = (C.sel + 1) % nmatch; u->key = 0; }
    else if (u->key == VK_UP && nmatch) { C.sel = (C.sel - 1 + nmatch) % nmatch; u->key = 0; }
    else if (u->key == VK_RETURN) { enter = true; u->key = 0; }
    else if (u->key == VK_DELETE && nmatch && (!C.query[0] || (GetKeyState(VK_SHIFT) & 0x8000))) {
        remove_at(matched[C.sel]);
        u->key = 0;
        u->again = true;
        return;
    } else if ((GetKeyState(VK_CONTROL) & 0x8000) && u->key == 'P' && nmatch) {
        toggle_pin(matched[C.sel]);
        u->key = 0;
        u->again = true;
        return;
    }

    if (enter && nmatch) {
        apply_item(p->hwnd, &C.items[matched[C.sel]]);
        p->done = true;
        return;
    }

    float preview_top = nmatch ? footer_top - CLIP_PREVIEW_H * s : footer_top;
    float list_h = preview_top - y - 4.f * s;
    float row_h = CLIP_ROW_H * s;
    int visible = (int)fmaxf(1.f, floorf(list_h / row_h));
    int max_scroll = nmatch > visible ? nmatch - visible : 0;

    if (u->wheel != 0.f && max_scroll > 0) {
        C.scroll -= u->wheel;
        if (C.scroll < 0.f) C.scroll = 0.f;
        if (C.scroll > (float)max_scroll) C.scroll = (float)max_scroll;
        u->wheel = 0.f;
    }
    if (C.sel < (int)C.scroll) C.scroll = (float)C.sel;
    if (C.sel >= (int)C.scroll + visible) C.scroll = (float)(C.sel - visible + 1);
    if (C.scroll > (float)max_scroll) C.scroll = (float)max_scroll;

    bool moved = fabsf(u->mx - C.mx_last) > 0.5f || fabsf(u->my - C.my_last) > 0.5f;
    C.mx_last = u->mx;
    C.my_last = u->my;

    if (!nmatch) {
        float mid_y = y + list_h * 0.45f;
        ui_draw_glyph(u->c, L"\xF160", x + w * 0.5f, mid_y - 16.f * s, (int)lroundf(30.f * s), u->th.text3);
        const wchar_t *empty_msg = C.count ? L"No matching clips" : L"Your clipboard history is empty";
        const wchar_t *hint_msg = C.count ? L"Try another filter or search term" : L"Copy text, images, links, code, or colors to save them here";
        ui_draw_text(u->c, empty_msg, x + w * 0.5f, mid_y + 18.f * s, (int)lroundf(13.f * s), FW_SEMIBOLD, u->th.text2, UI_CENTER, w);
        ui_draw_text(u->c, hint_msg, x + w * 0.5f, mid_y + 38.f * s, (int)lroundf(11.f * s), FW_NORMAL, u->th.text3, UI_CENTER, w);
    } else {
        float scroll_room = max_scroll > 0 ? 8.f * s : 0.f;
        float rw = w - scroll_room;
        int first = (int)C.scroll;
        for (int k = 0; k < visible && first + k < nmatch; k++) {
            int idx = matched[first + k];
            ClipItem *item = &C.items[idx];
            float ry = y + (float)k * row_h;
            bool inside = ui_inside(u, x, ry + 2.f * s, rw, row_h - 4.f * s);
            if (inside && moved) C.sel = first + k;
            bool selected = C.sel == first + k;
            if (selected || inside) {
                Rgba bg = selected ? u->th.tile_on : u->th.hover;
                Rgba rim = selected ? (Rgba){u->th.accent.r, u->th.accent.g, u->th.accent.b, 0.55f} : bg;
                canvas_rrect(u->c, x, ry + 2.f * s, rw, row_h - 4.f * s, 10.f * s, bg, rim, selected ? 1.2f * s : 0.f);
            }
            float bsz = 30.f * s;
            draw_badge(u, item, x + 8.f * s, ry + row_h * 0.5f, bsz);

            bool can_pin = item->kind != CLIP_IMAGE;
            bool show_actions = selected || inside || item->pinned;
            float right_pad = (selected || inside) ? (can_pin ? 54.f * s : 32.f * s) : item->pinned ? 30.f * s : 12.f * s;
            float tx = x + 8.f * s + bsz + 10.f * s;
            float tw = rw - (tx - x) - right_pad;

            ui_draw_text(u->c, item->preview, tx, ry + row_h * 0.5f - 8.f * s, (int)lroundf(12.5f * s),
                         selected ? FW_SEMIBOLD : FW_MEDIUM, u->th.text, UI_LEFT, tw);

            wchar_t age[24], meta[96];
            format_age(item->at, age);
            if (item->sub[0]) swprintf(meta, ARRAYSIZE(meta), L"%ls  \x00B7  %ls", age, item->sub);
            else swprintf(meta, ARRAYSIZE(meta), L"%ls  \x00B7  %d chars", age, item->len);
            if (idx == 0 && !item->pinned) {
                float dot_r = 3.f * s;
                canvas_rrect(u->c, tx, ry + row_h * 0.5f + 10.f * s - dot_r, dot_r * 2.f, dot_r * 2.f, dot_r,
                             u->th.accent, u->th.accent, 0.f);
                ui_draw_text(u->c, meta, tx + 10.f * s, ry + row_h * 0.5f + 10.f * s, (int)lroundf(10.5f * s),
                             FW_NORMAL, u->th.text3, UI_LEFT, tw - 10.f * s);
            } else {
                ui_draw_text(u->c, meta, tx, ry + row_h * 0.5f + 10.f * s, (int)lroundf(10.5f * s),
                             FW_NORMAL, u->th.text3, UI_LEFT, tw);
            }

            bool hit_pin = false, hit_del = false;
            if (show_actions) {
                if (can_pin) {
                    float px_pin = (selected || inside) ? x + rw - 38.f * s : x + rw - 16.f * s;
                    hit_pin = ui_plain_button(u, 200 + idx, px_pin, ry + row_h * 0.5f, 11.f * s, GL_PIN, true);
                    if (item->pinned)
                        ui_draw_glyph(u->c, GL_PIN, px_pin, ry + row_h * 0.5f, (int)lroundf(11.f * s), u->th.accent);
                }
                if (selected || inside)
                    hit_del = ui_plain_button(u, 300 + idx, x + rw - 16.f * s, ry + row_h * 0.5f, 11.f * s, GL_CLOSE, true);
            }
            if (hit_pin) { toggle_pin(idx); u->again = true; return; }
            if (hit_del) { remove_at(idx); u->again = true; return; }
            if (inside && u->released && !u->consumed && !hit_pin && !hit_del && u->active == 0) {
                u->consumed = true;
                apply_item(p->hwnd, item);
                p->done = true;
                return;
            }
        }
        if (max_scroll > 0) {
            float track_x = x + w - 3.f * s;
            float track_h = list_h - 6.f * s;
            float thumb_h = fmaxf(20.f * s, track_h * ((float)visible / (float)nmatch));
            float thumb_y = y + 3.f * s + (track_h - thumb_h) * (C.scroll / (float)max_scroll);
            canvas_rrect(u->c, track_x, thumb_y, 3.f * s, thumb_h, 1.5f * s, u->th.text3, u->th.text3, 0.f);
        }

        const ClipItem *cur = &C.items[matched[C.sel]];
        Rgba card_bg = u->th.dark ? (Rgba){0.f, 0.f, 0.f, 0.22f} : (Rgba){1.f, 1.f, 1.f, 0.42f};
        canvas_rrect(u->c, x, preview_top + 4.f * s, w, CLIP_PREVIEW_H * s - 8.f * s, 10.f * s,
                     card_bg, u->th.sep, 0.8f * s);
        float ptx = x + 12.f * s, ptw = w - 24.f * s;
        if (cur->kind == CLIP_IMAGE && cur->thumb.px) {
            float sc = fminf(92.f * s / (float)cur->thumb.w, 54.f * s / (float)cur->thumb.h);
            float iw = (float)cur->thumb.w * sc, ih = (float)cur->thumb.h * sc;
            canvas_image(u->c, &cur->thumb, ptx, preview_top + CLIP_PREVIEW_H * 0.5f * s - ih * 0.5f, iw, 1.f, 1.f);
            ui_draw_text(u->c, cur->preview, ptx + iw + 12.f * s, preview_top + CLIP_PREVIEW_H * 0.5f * s - 8.f * s,
                         (int)lroundf(13.f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, ptw - iw - 12.f * s);
            ui_draw_text(u->c, cur->sub, ptx + iw + 12.f * s, preview_top + CLIP_PREVIEW_H * 0.5f * s + 10.f * s,
                         (int)lroundf(11.f * s), FW_NORMAL, u->th.text2, UI_LEFT, ptw - iw - 12.f * s);
        } else if (cur->has_color) {
            draw_badge(u, cur, ptx, preview_top + CLIP_PREVIEW_H * 0.5f * s, 38.f * s);
            ui_draw_text(u->c, cur->preview, ptx + 50.f * s, preview_top + CLIP_PREVIEW_H * 0.5f * s - 8.f * s,
                         (int)lroundf(14.f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, ptw - 50.f * s);
            wchar_t rgb[64];
            swprintf(rgb, ARRAYSIZE(rgb), L"RGB (%d, %d, %d)",
                     (int)lroundf(cur->color.r * 255.f),
                     (int)lroundf(cur->color.g * 255.f),
                     (int)lroundf(cur->color.b * 255.f));
            ui_draw_text(u->c, rgb, ptx + 50.f * s, preview_top + CLIP_PREVIEW_H * 0.5f * s + 10.f * s,
                         (int)lroundf(11.f * s), FW_NORMAL, u->th.text2, UI_LEFT, ptw - 50.f * s);
        } else {
            draw_wrap_preview(u, cur->text, ptx, preview_top + 22.f * s, ptw, 2, (int)lroundf(11.5f * s), u->th.text);
            wchar_t stats[64];
            swprintf(stats, ARRAYSIZE(stats), cur->lines > 1 ? L"%d chars  \x00B7  %d lines" : L"%d chars", cur->len, cur->lines);
            ui_draw_text(u->c, stats, ptx, preview_top + CLIP_PREVIEW_H * s - 16.f * s, (int)lroundf(10.f * s),
                         FW_NORMAL, u->th.text3, UI_LEFT, ptw);
        }
    }

    ui_separator(u, x, footer_top, w);
    ui_draw_text(u->c, L"Enter Copy  \x00B7  \x2191\x2193 Select  \x00B7  Ctrl+P Pin  \x00B7  Del Remove  \x00B7  Tab Filter",
                 x, footer_top + CLIP_FOOTER_H * 0.5f * s, (int)lroundf(10.f * s), FW_NORMAL, u->th.text3, UI_LEFT, w - 34.f * s);
    ui_draw_text(u->c, L"Esc", x + w, footer_top + CLIP_FOOTER_H * 0.5f * s, (int)lroundf(10.f * s), FW_MEDIUM, u->th.text3, UI_RIGHT, 30.f * s);
}

static int open_with_filter(RECT anchor, int filt, const PopupBar *bar)
{
    clipboard_hist_load();
    C.query[0] = 0;
    C.filter = filt;
    C.adding_snip = false;
    C.sel = 0;
    C.scroll = 0.f;
    C.focused = false;
    C.mx_last = C.my_last = -1e6f;
    int shown = C.count > 5 ? 5 : C.count < 3 ? 3 : C.count;
    float preview_h = C.count ? CLIP_PREVIEW_H : 0.f;
    Popup p = {0};
    p.draw = draw_history;
    p.place = POP_BELOW_RIGHT;
    p.anchor = anchor;
    p.w = CLIP_WIDTH;
    p.h = CLIP_HEADER_H + CLIP_SEARCH_H + CLIP_FILTER_H + 8.f + (float)shown * CLIP_ROW_H + preview_h + CLIP_FOOTER_H;
    p.radius = UI_RADIUS_PANEL;
    p.first_glass = true;
    popup_set_bar(&p, bar);
    popup_run(&p);
    return p.switch_to;
}

int clipboard_hist_open(RECT anchor, const PopupBar *bar) { return open_with_filter(anchor, FILT_ALL, bar); }
void clipboard_hist_open_snippets(RECT anchor) { open_with_filter(anchor, FILT_SNIPPETS, NULL); }
