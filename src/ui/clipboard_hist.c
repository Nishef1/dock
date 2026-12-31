#include "clipboard_hist.h"
#include "app/app.h"
#include "popup.h"
#include "ui.h"
#include "core/platform.h"
#include "core/calendar.h"
#include "search/match_model.h"
#include "system/sound_motion.h"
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
    CLIP_WIDTH = 372,
    CLIP_FIELD_H = 30,
    CLIP_TABS_H = 28,
    CLIP_LIST_TOP = 86,
    CLIP_ROW_H = 44,
    CLIP_ROW_TALL_H = 60,
    CLIP_ROW_IMAGE_H = 72,
    CLIP_SECTION_H = 26,
    CLIP_EMPTY_H = 148,
    CLIP_FORM_H = 106,
    CLIP_SIDE = 52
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
    int       wrap;
    BYTE     *dib;
    size_t    dib_size, packed_size;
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
    float    list_h, list_max;
    float    mark_y, mark_h;
    LARGE_INTEGER mark_at;
} C;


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
        swprintf(item->sub, ARRAYSIZE(item->sub), L"RGB %d, %d, %d", (int)lroundf(item->color.r * 255.f),
                 (int)lroundf(item->color.g * 255.f), (int)lroundf(item->color.b * 255.f));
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
        else swprintf(item->sub, ARRAYSIZE(item->sub), item->len == 1 ? L"%d character" : L"%d characters", item->len);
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

enum { PACK_FORMAT = 4 };

typedef LONG (WINAPI *PackSizeFn)(USHORT, PULONG, PULONG);
typedef LONG (WINAPI *PackFn)(USHORT, PUCHAR, ULONG, PUCHAR, ULONG, ULONG, PULONG, PVOID);
typedef LONG (WINAPI *UnpackFn)(USHORT, PUCHAR, ULONG, PUCHAR, ULONG, PULONG, PVOID);

static void *pack_workspace(HMODULE ntdll)
{
    PackSizeFn sizes = (PackSizeFn)(void *)GetProcAddress(ntdll, "RtlGetCompressionWorkSpaceSize");
    ULONG room = 0, fragment = 0;
    return sizes && sizes(PACK_FORMAT, &room, &fragment) >= 0 ? malloc(room) : NULL;
}

static void pack_image(ClipItem *item)
{
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    PackFn pack = (PackFn)(void *)GetProcAddress(ntdll, "RtlCompressBuffer");
    void *workspace = pack ? pack_workspace(ntdll) : NULL;
    BYTE *packed = workspace ? malloc(item->dib_size) : NULL;
    ULONG size = 0;
    if (packed && pack(PACK_FORMAT, item->dib, (ULONG)item->dib_size, packed, (ULONG)item->dib_size, 4096, &size,
                       workspace) >= 0 && size && size < item->dib_size) {
        BYTE *fitted = realloc(packed, size);
        free(item->dib);
        item->dib = fitted ? fitted : packed;
        item->packed_size = size;
        packed = NULL;
    }
    free(packed);
    free(workspace);
}

static BYTE *unpack_image(const ClipItem *item)
{
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    UnpackFn unpack = (UnpackFn)(void *)GetProcAddress(ntdll, "RtlDecompressBufferEx");
    void *workspace = unpack ? pack_workspace(ntdll) : NULL;
    BYTE *raw = workspace ? malloc(item->dib_size) : NULL;
    ULONG size = 0;
    if (raw && (unpack(PACK_FORMAT, raw, (ULONG)item->dib_size, item->dib, (ULONG)item->packed_size, &size,
                       workspace) < 0 || size != item->dib_size)) {
        free(raw);
        raw = NULL;
    }
    free(workspace);
    return raw;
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
        ClipItem probe = {0};
        probe.kind = CLIP_IMAGE;
        probe.dib = dib;
        probe.dib_size = sz;
        probe.at = GetTickCount64();
        if (!build_dib_thumb(dib, sz, &probe.img_w, &probe.img_h, &probe.thumb)) {
            free_item(&probe);
            return;
        }
        pack_image(&probe);
        size_t stored = probe.packed_size ? probe.packed_size : sz;
        for (int i = 0; i < C.count; i++) {
            if (C.items[i].kind == CLIP_IMAGE && C.items[i].dib_size == sz &&
                C.items[i].packed_size == probe.packed_size && !memcmp(C.items[i].dib, probe.dib, stored)) {
                C.items[i].at = probe.at;
                free_item(&probe);
                return;
            }
        }
        swprintf(probe.preview, ARRAYSIZE(probe.preview), L"%d \x00D7 %d", probe.img_w, probe.img_h);
        swprintf(probe.sub, ARRAYSIZE(probe.sub), L"%u KB", (unsigned)(sz / 1024u));
        insert_item(&probe);
        return;
    }
    CloseClipboard();
}

static void format_age(ULONGLONG at, wchar_t out[24])
{
    ULONGLONG now = GetTickCount64();
    ULONGLONG sec = now >= at ? (now - at) / 1000ull : 0;
    if (sec < 60) wcscpy(out, L"Now");
    else if (sec < 3600) swprintf(out, 24, L"%llum", (unsigned long long)(sec / 60));
    else if (sec < 86400) swprintf(out, 24, L"%lluh", (unsigned long long)(sec / 3600));
    else swprintf(out, 24, L"%llud", (unsigned long long)(sec / 86400));
}

static const wchar_t *kind_glyph(int kind)
{
    switch (kind) {
    case CLIP_URL:   return GL_ETHERNET;
    case CLIP_CODE:  return GL_CODE;
    case CLIP_EMAIL: return GL_ENVELOPE;
    case CLIP_PATH:  return GL_FOLDER;
    case CLIP_IMAGE: return GL_IMAGE;
    default:         return GL_DOC;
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
    if (it->kind == CLIP_IMAGE) {
        BYTE *raw = it->packed_size ? unpack_image(it) : NULL;
        if (raw || !it->packed_size) clipboard_set_bytes(hwnd, CF_DIB, raw ? raw : it->dib, it->dib_size);
        free(raw);
    }
    else if (it->text) clipboard_set_text(hwnd, it->text);
}

static void measure_wrap(ClipItem *item, float s)
{
    if (item->wrap) return;
    item->wrap = -1;
    if (item->kind == CLIP_IMAGE || item->has_color) return;
    float room = ((float)CLIP_WIDTH - 2.f * UI_INSET_CARD - 46.f - UI_GAP - (float)CLIP_SIDE) * s;
    int px = (int)lroundf(12.5f * s), len = (int)wcslen(item->preview);
    float full = ui_text_w(item->preview, px, FW_MEDIUM);
    if (full <= room) return;
    int at = (int)((float)len * room / full);
    while (at > 8) {
        int cut = at;
        while (cut > at / 2 && item->preview[cut] != L' ') cut--;
        if (item->preview[cut] == L' ') at = cut;
        wchar_t head[128];
        wcsncpy(head, item->preview, (size_t)at);
        head[at] = 0;
        if (ui_text_w(head, px, FW_MEDIUM) <= room) break;
        at = at * 9 / 10;
    }
    item->wrap = at;
}

static bool starts_section(const int *shown, int k)
{
    return C.filter == FILT_ALL && (!k || C.items[shown[k]].pinned != C.items[shown[k - 1]].pinned);
}

static float entry_height(const int *shown, int k)
{
    const ClipItem *item = &C.items[shown[k]];
    float row = item->kind == CLIP_IMAGE ? CLIP_ROW_IMAGE_H : item->wrap > 0 ? CLIP_ROW_TALL_H : CLIP_ROW_H;
    return row + (starts_section(shown, k) ? (float)CLIP_SECTION_H : 0.f);
}

static int collect_clips(int shown[CLIP_CAP], float s)
{
    int n = 0;
    for (int i = 0; i < C.count; i++) {
        if (!passes_filter(&C.items[i], C.filter) || !matches_query(&C.items[i], C.query)) continue;
        measure_wrap(&C.items[i], s);
        shown[n++] = i;
    }
    return n;
}

static int collect_snippets(int shown[SNIP_CAP])
{
    int n = 0;
    for (int i = 0; i < C.nsnips; i++)
        if (!C.query[0] || search_match_tokens_w(C.snips[i].trigger, C.query) > 0 ||
            search_match_tokens_w(C.snips[i].body, C.query) > 0) shown[n++] = i;
    return n;
}

static void fit_list(float s)
{
    if (C.adding_snip) { C.list_h = CLIP_FORM_H; return; }
    if (C.query[0]) return;
    int shown[CLIP_CAP];
    float total = 0.f;
    if (C.filter == FILT_SNIPPETS) total = (float)(C.nsnips * CLIP_ROW_H);
    else {
        int n = collect_clips(shown, s);
        for (int k = 0; k < n && total + entry_height(shown, k) <= C.list_max; k++) total += entry_height(shown, k);
    }
    C.list_h = total > 0.f ? fminf(total, C.list_max) : (float)CLIP_EMPTY_H;
}

static void reset_view(void)
{
    C.sel = 0;
    C.scroll = 0.f;
    C.mark_h = 0.f;
}

static int first_for_end(const int *shown, int n)
{
    float used = 0.f;
    int k = n;
    while (k > 0 && used + entry_height(shown, k - 1) <= C.list_h + 0.5f) used += entry_height(shown, --k);
    return k < n ? k : n ? n - 1 : 0;
}

static void draw_mark(Ui *u, float x, float y, float w, float h)
{
    float dt = ui_elapsed(&C.mark_at);
    if (C.mark_h <= 0.f || popup_slide_seconds() <= 0.f) {
        C.mark_y = y;
        C.mark_h = h;
    }
    C.mark_y = motion_approach(C.mark_y / u->s, y / u->s, dt, 26.f) * u->s;
    C.mark_h = motion_approach(C.mark_h / u->s, h / u->s, dt, 26.f) * u->s;
    if (fabsf(C.mark_y - y) < 0.5f && fabsf(C.mark_h - h) < 0.5f) {
        C.mark_y = y;
        C.mark_h = h;
    } else u->again = true;
    canvas_rrect(u->c, x, C.mark_y, w, C.mark_h, UI_RADIUS_CARD * u->s, u->th.tile_on, u->th.tile_on, 0.f);
}

static void draw_empty(Ui *u, float x, float y, float w, const wchar_t *glyph, const wchar_t *title, const wchar_t *hint)
{
    float s = u->s, cx = x + w * 0.5f, cy = y + fminf(C.list_h, (float)CLIP_EMPTY_H) * 0.5f * s;
    ui_draw_glyph(u->c, glyph, cx, cy - 26.f * s, (int)lroundf(28.f * s), u->th.text3);
    ui_draw_text(u->c, title, cx, cy + 8.f * s, (int)lroundf(13.f * s), FW_SEMIBOLD, u->th.text, UI_CENTER, w);
    ui_draw_text(u->c, hint, cx, cy + 27.f * s, (int)lroundf(11.f * s), FW_NORMAL, u->th.text2, UI_CENTER, w);
}

static void draw_scrollbar(Ui *u, float x, float y, float before, float shown, float total)
{
    float s = u->s, track = (C.list_h - 8.f) * s, thumb = fmaxf(24.f * s, track * shown / total);
    float at = total > shown ? before / (total - shown) : 0.f;
    canvas_rrect(u->c, x, y + 4.f * s + (track - thumb) * fminf(1.f, at), 3.f * s, thumb, 1.5f * s,
                 u->th.text3, u->th.text3, 0.f);
}

static void draw_badge(Ui *u, const ClipItem *item, float x, float cy, float w, float h)
{
    float s = u->s, y = cy - h * 0.5f, r = UI_RADIUS_CONTROL * s;
    if (item->has_color) {
        canvas_rrect(u->c, x, y, w, h, r, item->color, u->th.text3, fmaxf(1.f, 0.75f * s));
        return;
    }
    canvas_rrect(u->c, x, y, w, h, r, u->th.tile, u->th.tile, 0.f);
    if (item->kind == CLIP_IMAGE && item->thumb.px) {
        float iw = (float)item->thumb.w, ih = (float)item->thumb.h, inset = 3.f * s;
        float k = fminf((w - 2.f * inset) / iw, (h - 2.f * inset) / ih);
        canvas_image(u->c, &item->thumb, x + (w - iw * k) * 0.5f, cy - ih * k * 0.5f, iw * k, 1.f, 1.f);
    } else ui_draw_glyph(u->c, kind_glyph(item->kind), x + w * 0.5f, cy, (int)lroundf(15.f * s), u->th.text);
}

static void draw_snippet_form(Ui *u, float x, float y, float w)
{
    float s = u->s, field = CLIP_FIELD_H * s;
    ui_text_field(u, 501, x, y, w, field, C.new_trig, ARRAYSIZE(C.new_trig), L"Trigger, such as ;email", NULL, false);
    y += field + UI_GAP * s;
    ui_text_field(u, 502, x, y, w, field, C.new_body, ARRAYSIZE(C.new_body),
                  L"Text, with {{date}}, {{jdate}} or {{time}}", NULL, false);
    y += field + UI_GAP * s;
    float bw = (w - UI_GAP * s) * 0.5f;
    bool save = ui_row(u, 503, x, y, bw, field, GL_CHECK, L"Save", NULL, false, C.new_trig[0] && C.new_body[0], false);
    bool cancel = ui_row(u, 504, x + bw + UI_GAP * s, y, bw, field, GL_CLOSE, L"Cancel", NULL, false, true, false);
    if (!save && !cancel) return;
    if (save && C.nsnips < SNIP_CAP) {
        wcscpy(C.snips[C.nsnips].trigger, C.new_trig);
        wcscpy(C.snips[C.nsnips].body, C.new_body);
        C.nsnips++;
        save_snippets();
    }
    C.adding_snip = false;
    C.focused = false;
    u->again = true;
}

static void draw_snippets(Popup *p, Ui *u, float x, float y, float w, int key, bool enter, bool moved)
{
    float s = u->s, row = CLIP_ROW_H * s;
    int shown[SNIP_CAP], n = collect_snippets(shown);
    if (!n) {
        draw_empty(u, x, y, w, GL_CODE, C.nsnips ? L"No Results" : L"No Snippets",
                   C.nsnips ? L"Try another word" : L"Add text you type often with the plus button");
        return;
    }
    int visible = (int)fmaxf(1.f, floorf((C.list_h + 0.5f) / (float)CLIP_ROW_H)), last = n > visible ? n - visible : 0;
    if (C.sel >= n) C.sel = n - 1;
    if (key == VK_DOWN || key == VK_UP) {
        C.sel = (C.sel + (key == VK_DOWN ? 1 : n - 1)) % n;
        C.scroll = fminf(fmaxf(C.scroll, (float)(C.sel - visible + 1)), (float)C.sel);
    }
    C.scroll = fminf(fmaxf(C.scroll - u->wheel, 0.f), (float)last);
    int first = (int)C.scroll, remove = -1;
    float rw = last ? w - UI_GAP * s : w;
    for (int k = 0; k < visible && first + k < n; k++)
        if (moved && ui_inside(u, x, y + (float)k * row, rw, row)) C.sel = first + k;
    if (C.sel >= first && C.sel < first + visible) draw_mark(u, x, y + (float)(C.sel - first) * row, rw, row);
    for (int k = 0; k < visible && first + k < n; k++) {
        int i = shown[first + k];
        float top = y + (float)k * row, cy = top + row * 0.5f;
        bool selected = C.sel == first + k;
        wchar_t text[256];
        expand_snippet_text(C.snips[i].body, text, ARRAYSIZE(text));
        float room = rw - (UI_INSET_CARD + 36.f) * s;
        ui_draw_text(u->c, C.snips[i].trigger, x + UI_INSET_CARD * s, cy - 8.f * s, (int)lroundf(12.5f * s), FW_MEDIUM,
                     u->th.text, UI_LEFT, room);
        ui_draw_text(u->c, text, x + UI_INSET_CARD * s, cy + 9.f * s, (int)lroundf(11.f * s), FW_NORMAL,
                     u->th.text2, UI_LEFT, room);
        if (selected && ui_plain_button(u, 600 + i, x + rw - 18.f * s, cy, 11.f * s, GL_CLOSE, true)) remove = i;
        if ((selected && enter) || ui_hit(u, 700 + i, x, top, selected ? rw - 36.f * s : rw, row)) {
            clipboard_set_text(p->hwnd, text);
            p->done = true;
            return;
        }
    }
    if (last) draw_scrollbar(u, x + w - 3.f * s, y, C.scroll, (float)visible, (float)n);
    if (remove < 0) return;
    popup_crossfade_from_current(p, 0);
    memmove(&C.snips[remove], &C.snips[remove + 1], (size_t)(C.nsnips - remove - 1) * sizeof C.snips[0]);
    C.nsnips--;
    save_snippets();
    u->again = true;
}

static void draw_clip(Ui *u, const ClipItem *item, float x, float y, float w, float h, bool selected)
{
    float s = u->s, cy = y + h * 0.5f, bw = (item->kind == CLIP_IMAGE ? 84.f : 28.f) * s;
    draw_badge(u, item, x + UI_INSET_ROW * s, cy, bw, item->kind == CLIP_IMAGE ? h - 2.f * UI_INSET_ROW * s : bw);
    float tx = x + UI_INSET_ROW * s + bw + 10.f * s, room = x + w - CLIP_SIDE * s - tx;
    float lead = item->wrap > 0 ? 16.f * s : 8.f * s;
    int px = (int)lroundf(12.5f * s);
    if (item->wrap > 0) {
        wchar_t head[128];
        wcsncpy(head, item->preview, (size_t)item->wrap);
        head[item->wrap] = 0;
        const wchar_t *tail = item->preview + item->wrap;
        while (*tail == L' ') tail++;
        ui_draw_text(u->c, head, tx, cy - lead, px, FW_MEDIUM, u->th.text, UI_LEFT, room);
        ui_draw_text(u->c, tail, tx, cy, px, FW_MEDIUM, u->th.text, UI_LEFT, room);
    } else ui_draw_text(u->c, item->preview, tx, cy - lead, px, FW_MEDIUM, u->th.text, UI_LEFT, room);
    ui_draw_text(u->c, item->sub, tx, cy + lead + s, (int)lroundf(11.f * s), FW_NORMAL, u->th.text2, UI_LEFT, room);
    if (selected) return;
    wchar_t age[24];
    format_age(item->at, age);
    ui_draw_text(u->c, age, x + w - UI_INSET_CARD * s, cy, (int)lroundf(11.f * s), FW_NORMAL, u->th.text2, UI_RIGHT, 0.f);
}

static void draw_clips(Popup *p, Ui *u, float x, float y, float w, int key, bool enter, bool moved)
{
    float s = u->s;
    int shown[CLIP_CAP], n = collect_clips(shown, s);
    if (!n) {
        draw_empty(u, x, y, w, L"\xF160", C.query[0] ? L"No Results" : L"Nothing Here Yet",
                   C.query[0] ? L"Try another word" : C.filter == FILT_PINNED ? L"Pin a clip to keep it here"
                                                                            : L"Things you copy appear here");
        return;
    }
    if (C.sel >= n) C.sel = n - 1;
    int current = shown[C.sel];
    if (key == VK_DELETE && (!C.query[0] || (GetKeyState(VK_SHIFT) & 0x8000))) {
        remove_at(current);
        u->again = true;
        return;
    }
    if (key == 'P' && (GetKeyState(VK_CONTROL) & 0x8000)) {
        toggle_pin(current);
        u->again = true;
        return;
    }
    if (enter) {
        apply_item(p->hwnd, &C.items[current]);
        p->done = true;
        return;
    }
    int last = first_for_end(shown, n);
    if (key == VK_DOWN || key == VK_UP) {
        C.sel = (C.sel + (key == VK_DOWN ? 1 : n - 1)) % n;
        C.scroll = fminf(fmaxf(C.scroll, (float)first_for_end(shown, C.sel + 1)), (float)C.sel);
    }
    C.scroll = fminf(fmaxf(C.scroll - u->wheel, 0.f), (float)last);
    int first = (int)C.scroll, end = first;
    float tops[CLIP_CAP], heights[CLIP_CAP], used = 0.f, before = 0.f, total = 0.f;
    float rw = last ? w - UI_GAP * s : w;
    for (int k = 0; k < n; k++) {
        float height = entry_height(shown, k), head = starts_section(shown, k) ? (float)CLIP_SECTION_H : 0.f;
        total += height;
        if (k < first) { before += height; continue; }
        if (end != k || (used + height > C.list_h + 0.5f && k > first)) continue;
        tops[k] = y + (used + head) * s;
        heights[k] = (height - head) * s;
        used += height;
        end = k + 1;
        if (moved && ui_inside(u, x, tops[k], rw, heights[k])) C.sel = k;
    }
    if (C.sel >= first && C.sel < end) draw_mark(u, x, tops[C.sel], rw, heights[C.sel]);
    int pin = -1, remove = -1;
    bool clear = false;
    for (int k = first; k < end; k++) {
        int i = shown[k];
        const ClipItem *item = &C.items[i];
        bool selected = C.sel == k;
        if (starts_section(shown, k)) {
            float cy = tops[k] - (float)CLIP_SECTION_H * 0.5f * s;
            ui_section(u, x + UI_GAP_TIGHT * s, cy, item->pinned ? L"Pinned" : L"Recent");
            if (!item->pinned) clear = ui_link(u, 410, x + w, cy, L"Clear", (int)lroundf(11.f * s), UI_RIGHT);
        }
        draw_clip(u, item, x, tops[k], rw, heights[k], selected);
        float cy = tops[k] + heights[k] * 0.5f;
        if (selected) {
            float px = x + rw - 40.f * s;
            if (item->kind != CLIP_IMAGE && ui_plain_button(u, 200 + i, px, cy, 11.f * s, GL_PIN, true)) pin = i;
            if (item->pinned) ui_draw_glyph(u->c, GL_PIN, px, cy, (int)lroundf(14.f * s), u->th.accent);
            if (ui_plain_button(u, 300 + i, x + rw - 16.f * s, cy, 10.f * s, GL_CLOSE, true)) remove = i;
        }
        if (ui_hit(u, 800 + i, x, tops[k], selected ? rw - CLIP_SIDE * s : rw, heights[k])) {
            apply_item(p->hwnd, item);
            p->done = true;
            return;
        }
    }
    if (last) draw_scrollbar(u, x + w - 3.f * s, y, before, used, total);
    if (pin < 0 && remove < 0 && !clear) return;
    popup_crossfade_from_current(p, 0);
    if (pin >= 0) toggle_pin(pin);
    else if (remove >= 0) remove_at(remove);
    else clear_unpinned();
    C.mark_h = 0.f;
    u->again = true;
}

static void draw_history(Popup *p, Ui *u)
{
    static const wchar_t *const tabs[FILT_COUNT] = { L"All", L"Pinned", L"Links", L"Code", L"Snippets" };
    float s = u->s, x = p->ox + UI_INSET_CARD * s, w = (p->w - 2.f * UI_INSET_CARD) * s;
    float y = p->oy + UI_INSET_CARD * s, field = CLIP_FIELD_H * s;
    if (!C.focused) {
        u->focus = 10;
        C.focused = true;
    }
    int key = u->key;
    u->key = 0;
    if (key == VK_TAB && !C.adding_snip) {
        C.filter = (C.filter + ((GetKeyState(VK_SHIFT) & 0x8000) ? FILT_COUNT - 1 : 1)) % FILT_COUNT;
        reset_view();
    }
    bool snippets = C.filter == FILT_SNIPPETS, enter = key == VK_RETURN;
    if (!C.adding_snip) {
        wchar_t before[ARRAYSIZE(C.query)];
        wcscpy(before, C.query);
        float side = C.query[0] || snippets ? field + UI_GAP_TIGHT * s : 0.f;
        enter |= ui_text_field(u, 10, x, y, w - side, field, C.query, ARRAYSIZE(C.query),
                               snippets ? L"Search Snippets" : L"Search Clipboard", GL_SEARCH, false);
        if (side > 0.f && ui_plain_button(u, 11, x + w - field * 0.5f, y + field * 0.5f, 13.f * s,
                                          C.query[0] ? GL_CLOSE : GL_ADD, C.query[0] || C.nsnips < SNIP_CAP)) {
            if (C.query[0]) C.query[0] = 0;
            else {
                popup_crossfade_from_current(p, 0);
                C.adding_snip = true;
                C.new_trig[0] = C.new_body[0] = 0;
                u->focus = 501;
            }
            u->again = true;
        }
        if (wcscmp(before, C.query)) reset_view();
    } else ui_section(u, x + UI_GAP_TIGHT * s, y + field * 0.5f, L"New Snippet");
    int tab = ui_segmented(u, 420, x, p->oy + 50.f * s, w, CLIP_TABS_H * s, tabs, FILT_COUNT, C.filter);
    if (tab >= 0) {
        popup_crossfade_from_current(p, 0);
        C.filter = tab;
        C.adding_snip = C.focused = false;
        reset_view();
        u->again = true;
    }
    bool moved = fabsf(u->mx - C.mx_last) > 0.5f || fabsf(u->my - C.my_last) > 0.5f;
    C.mx_last = u->mx;
    C.my_last = u->my;
    fit_list(s);
    p->h = CLIP_LIST_TOP + C.list_h + UI_INSET_CARD;
    y = p->oy + CLIP_LIST_TOP * s;
    if (C.adding_snip) draw_snippet_form(u, x, y, w);
    else if (C.filter == FILT_SNIPPETS) draw_snippets(p, u, x, y, w, key, enter, moved);
    else draw_clips(p, u, x, y, w, key, enter, moved);
}

static int open_with_filter(RECT anchor, int filt, const PopupBar *bar)
{
    clipboard_hist_load();
    C.query[0] = 0;
    C.filter = filt;
    C.adding_snip = false;
    C.focused = false;
    C.mx_last = C.my_last = -1e6f;
    for (int i = 0; i < C.count; i++) C.items[i].wrap = 0;
    reset_view();
    RECT work;
    popup_work_area(&anchor, &work);
    float scale = (float)win_dpi(NULL) / 96.f;
    float room = (float)(work.bottom - anchor.bottom) / scale - CLIP_LIST_TOP - UI_INSET_CARD - 24.f;
    C.list_max = fmaxf(3.f * CLIP_ROW_H, fminf(room, clampf(app.cfg.mb_clipboard_rows, 3.f, 15.f) * CLIP_ROW_H));
    fit_list(scale);
    Popup p = {0};
    p.draw = draw_history;
    p.place = POP_BELOW_RIGHT;
    p.anchor = anchor;
    p.w = CLIP_WIDTH;
    p.h = CLIP_LIST_TOP + C.list_h + UI_INSET_CARD;
    p.radius = UI_RADIUS_PANEL;
    p.first_glass = true;
    popup_set_bar(&p, bar);
    popup_run(&p);
    return p.switch_to;
}

int clipboard_hist_open(RECT anchor, const PopupBar *bar) { return open_with_filter(anchor, FILT_ALL, bar); }
void clipboard_hist_open_snippets(RECT anchor) { open_with_filter(anchor, FILT_SNIPPETS, NULL); }
