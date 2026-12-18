/*
 * config.c - dock.ini: a small UTF-8 settings file the user edits by hand.
 *
 *   [dock]   key = value settings
 *   [apps]   one app per line:  path | label | arguments    ("-" = separator)
 *
 * The dock watches the file and reloads it the moment it is saved.
 * Pinning, unpinning and menu toggles edit the file in place and keep the
 * user's comments and ordering.
 */
#include "dock.h"
#include <shlobj.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

static const char kDefaultIni[] =
"; LiteDock settings. Save this file and the dock reloads instantly.\r\n"
"; Sizes are in pixels at 100% display scaling; the dock scales them for your DPI.\r\n"
"\r\n"
"[dock]\r\n"
"icon_size     = 48        ; resting icon size\r\n"
"max_size      = 80        ; icon size under the cursor\r\n"
"magnify       = 1         ; macOS-style magnification wave\r\n"
"magnify_range = 3         ; how many icons the wave spreads over\r\n"
"spacing       = 6\r\n"
"bottom_margin = 6         ; gap between the dock and the screen edge\r\n"
"autohide      = 0\r\n"
"hide_delay    = 350       ; ms before an auto-hidden dock slides away\r\n"
"show_running  = 1         ; also show running apps that are not pinned\r\n"
"reserve_space = 0         ; keep maximised windows above the dock\r\n"
"labels        = 1         ; app name above the hovered icon\r\n"
"bounce        = 1         ; bounce an icon while its app launches\r\n"
"hide_on_fullscreen = 1    ; get out of the way of games and videos\r\n"
"backdrop      = blur      ; none | blur | acrylic\r\n"
"theme         = auto      ; auto | light | dark\r\n"
"\r\n"
"[apps]\r\n"
"; path | label (optional) | arguments (optional)\r\n"
"; Paths may be .exe, .lnk, folders, files, %ENV% paths or shell: locations.\r\n"
"; Store apps: shell:AppsFolder\\<AppUserModelID>  (see README).  \"-\" draws a separator.\r\n"
"%windir%\\explorer.exe | File Explorer\r\n"
"%ProgramFiles(x86)%\\Microsoft\\Edge\\Application\\msedge.exe | Microsoft Edge\r\n"
"%ProgramFiles%\\Google\\Chrome\\Application\\chrome.exe | Google Chrome\r\n"
"shell:AppsFolder\\Microsoft.WindowsTerminal_8wekyb3d8bbwe!App | Terminal\r\n"
"shell:AppsFolder\\Microsoft.WindowsNotepad_8wekyb3d8bbwe!App | Notepad\r\n"
"shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App | Calculator\r\n"
"shell:AppsFolder\\windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel | Settings\r\n"
"-\r\n"
"shell:Downloads | Downloads\r\n"
"shell:RecycleBinFolder | Recycle Bin\r\n";

/* ---------- file I/O ---------- */

static wchar_t *read_text(const wchar_t *file)
{
    HANDLE h = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart > (1 << 22)) { CloseHandle(h); return NULL; }
    DWORD n = (DWORD)sz.QuadPart, got = 0;
    char *buf = (char *)malloc((size_t)n + 1);
    if (!buf) { CloseHandle(h); return NULL; }
    BOOL ok = ReadFile(h, buf, n, &got, NULL);
    CloseHandle(h);
    if (!ok) { free(buf); return NULL; }
    buf[got] = 0;

    char *s = buf;
    int len = (int)got;
    if (len >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) {
        s += 3;
        len -= 3;
    }
    int wn = MultiByteToWideChar(CP_UTF8, 0, s, len, NULL, 0);
    wchar_t *w = (wchar_t *)malloc(((size_t)wn + 1) * sizeof(wchar_t));
    if (w) {
        MultiByteToWideChar(CP_UTF8, 0, s, len, w, wn);
        w[wn] = 0;
    }
    free(buf);
    return w;
}

static bool write_bytes(const wchar_t *file, const char *data, int len)
{
    HANDLE h = CreateFileW(file, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD put = 0;
    BOOL ok = WriteFile(h, data, (DWORD)len, &put, NULL);
    CloseHandle(h);
    return ok && put == (DWORD)len;
}

static bool write_text(const wchar_t *file, const wchar_t *text)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return false;
    char *buf = (char *)malloc((size_t)n);
    if (!buf) return false;
    WideCharToMultiByte(CP_UTF8, 0, text, -1, buf, n, NULL, NULL);
    bool ok = write_bytes(file, buf, n - 1);
    free(buf);
    return ok;
}

bool config_write_default(const wchar_t *file)
{
    return write_bytes(file, kDefaultIni, (int)sizeof kDefaultIni - 1);
}

/* ---------- string helpers ---------- */

static wchar_t *trim(wchar_t *s)
{
    while (*s && iswspace(*s)) s++;
    size_t n = wcslen(s);
    while (n && iswspace(s[n - 1])) s[--n] = 0;
    return s;
}

static bool parse_bool(const wchar_t *v)
{
    return !_wcsicmp(v, L"1") || !_wcsicmp(v, L"true") || !_wcsicmp(v, L"yes") || !_wcsicmp(v, L"on");
}

static float parse_float(const wchar_t *v, float def, float lo, float hi)
{
    wchar_t *end = NULL;
    double d = wcstod(v, &end);
    if (end == v) return def;
    return clampf((float)d, lo, hi);
}

/* split "a | b | c" in place */
static int split_bar(wchar_t *s, wchar_t **parts, int max)
{
    int n = 0;
    parts[n++] = s;
    for (wchar_t *p = s; *p && n < max; p++)
        if (*p == L'|') {
            *p = 0;
            parts[n++] = p + 1;
        }
    for (int i = 0; i < n; i++) parts[i] = trim(parts[i]);
    return n;
}

static bool path_exists(const wchar_t *p)
{
    if (_wcsnicmp(p, L"shell:", 6) == 0 || (p[0] == L':' && p[1] == L':')) {
        PIDLIST_ABSOLUTE pidl = NULL;
        if (FAILED(SHParseDisplayName(p, NULL, &pidl, 0, NULL)) || !pidl) return false;
        CoTaskMemFree(pidl);
        return true;
    }
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

/* ---------- loading ---------- */

void config_defaults(Config *c)
{
    c->icon_size = 48.f;
    c->max_size = 80.f;
    c->spacing = 6.f;
    c->magnify_range = 3.f;
    c->bottom_margin = 6.f;
    c->hide_delay_ms = 350.f;
    c->magnify = true;
    c->autohide = false;
    c->show_running = true;
    c->reserve_space = false;
    c->labels = true;
    c->bounce = true;
    c->hide_on_fullscreen = true;
    c->backdrop = BACKDROP_BLUR;
    c->theme = THEME_AUTO;
}

static void apply_setting(Config *c, const wchar_t *k, const wchar_t *v)
{
    if (!_wcsicmp(k, L"icon_size"))          c->icon_size = parse_float(v, 48.f, 16.f, 256.f);
    else if (!_wcsicmp(k, L"max_size"))      c->max_size = parse_float(v, 80.f, 16.f, 384.f);
    else if (!_wcsicmp(k, L"spacing"))       c->spacing = parse_float(v, 6.f, 0.f, 64.f);
    else if (!_wcsicmp(k, L"magnify_range")) c->magnify_range = parse_float(v, 3.f, 1.f, 12.f);
    else if (!_wcsicmp(k, L"bottom_margin")) c->bottom_margin = parse_float(v, 6.f, 0.f, 200.f);
    else if (!_wcsicmp(k, L"hide_delay"))    c->hide_delay_ms = parse_float(v, 350.f, 0.f, 10000.f);
    else if (!_wcsicmp(k, L"magnify"))       c->magnify = parse_bool(v);
    else if (!_wcsicmp(k, L"autohide"))      c->autohide = parse_bool(v);
    else if (!_wcsicmp(k, L"show_running"))  c->show_running = parse_bool(v);
    else if (!_wcsicmp(k, L"reserve_space")) c->reserve_space = parse_bool(v);
    else if (!_wcsicmp(k, L"labels"))        c->labels = parse_bool(v);
    else if (!_wcsicmp(k, L"bounce"))        c->bounce = parse_bool(v);
    else if (!_wcsicmp(k, L"hide_on_fullscreen")) c->hide_on_fullscreen = parse_bool(v);
    else if (!_wcsicmp(k, L"backdrop")) {
        if (!_wcsicmp(v, L"none") || !_wcsicmp(v, L"0")) c->backdrop = BACKDROP_NONE;
        else if (!_wcsicmp(v, L"acrylic")) c->backdrop = BACKDROP_ACRYLIC;
        else c->backdrop = BACKDROP_BLUR;
    } else if (!_wcsicmp(k, L"theme")) {
        if (!_wcsicmp(v, L"light")) c->theme = THEME_LIGHT;
        else if (!_wcsicmp(v, L"dark")) c->theme = THEME_DARK;
        else c->theme = THEME_AUTO;
    }
}

bool config_load(const wchar_t *file, Config *c, Item *items, int *count, int cap)
{
    config_defaults(c);
    *count = 0;
    wchar_t *text = read_text(file);
    if (!text) return false;

    enum { SEC_NONE, SEC_DOCK, SEC_APPS } sec = SEC_NONE;
    for (wchar_t *line = text, *next; line; line = next) {
        next = wcschr(line, L'\n');
        if (next) *next++ = 0;
        wchar_t *s = trim(line);
        if (!*s || *s == L';' || *s == L'#') continue;
        if (*s == L'[') {
            if (!_wcsnicmp(s, L"[dock]", 6)) sec = SEC_DOCK;
            else if (!_wcsnicmp(s, L"[apps]", 6)) sec = SEC_APPS;
            else sec = SEC_NONE;
            continue;
        }
        if (sec == SEC_DOCK) {
            wchar_t *eq = wcschr(s, L'=');
            if (!eq) continue;
            *eq = 0;
            wchar_t *v = eq + 1;
            for (wchar_t *p = v; *p; p++)        /* strip trailing comment */
                if ((*p == L';' || *p == L'#') && (p == v || iswspace(p[-1]))) { *p = 0; break; }
            apply_setting(c, trim(s), trim(v));
        } else if (sec == SEC_APPS && *count < cap) {
            Item *it = &items[*count];
            memset(it, 0, sizeof *it);
            it->pinned = true;
            it->alive = true;
            it->presence = it->presence_target = 1.f;
            it->bounce_t = -1.f;
            if (!wcscmp(s, L"-") || !wcscmp(s, L"---")) {
                it->kind = ITEM_SEPARATOR;
                (*count)++;
                continue;
            }
            wchar_t *parts[3] = { NULL, NULL, NULL };
            int np = split_bar(s, parts, 3);
            if (!parts[0][0]) continue;
            it->kind = ITEM_APP;
            ExpandEnvironmentStringsW(parts[0], it->path, DOCK_PATH_CAP);
            if (!path_exists(it->path)) continue;          /* not installed here */
            if (np > 1) wcsncpy(it->label, parts[1], 127);
            if (np > 2) wcsncpy(it->args, parts[2], 511);
            (*count)++;
        }
    }
    free(text);

    if (c->max_size < c->icon_size) c->max_size = c->icon_size;

    /* drop separators that ended up first, last or doubled */
    int w = 0;
    for (int i = 0; i < *count; i++) {
        if (items[i].kind == ITEM_SEPARATOR && (w == 0 || items[w - 1].kind == ITEM_SEPARATOR))
            continue;
        if (w != i) items[w] = items[i];
        w++;
    }
    while (w > 0 && items[w - 1].kind == ITEM_SEPARATOR) w--;
    *count = w;
    return true;
}

/* ---------- in-place editing ---------- */

typedef struct Lines {
    wchar_t **v;
    int n, cap;
    wchar_t *buf;
} Lines;

static bool lines_read(const wchar_t *file, Lines *L)
{
    memset(L, 0, sizeof *L);
    L->buf = read_text(file);
    if (!L->buf) return false;
    for (wchar_t *p = L->buf;;) {
        if (L->n == L->cap) {
            int nc = L->cap ? L->cap * 2 : 64;
            wchar_t **nv = (wchar_t **)realloc(L->v, (size_t)nc * sizeof(wchar_t *));
            if (!nv) return false;
            L->v = nv;
            L->cap = nc;
        }
        L->v[L->n++] = p;
        wchar_t *nl = wcschr(p, L'\n');
        if (!nl) break;
        *nl = 0;
        if (nl > p && nl[-1] == L'\r') nl[-1] = 0;
        p = nl + 1;
    }
    if (L->n && !L->v[L->n - 1][0]) L->n--;   /* trailing newline */
    return true;
}

static bool lines_insert(Lines *L, int at, wchar_t *s)
{
    if (L->n == L->cap) {
        int nc = L->cap ? L->cap * 2 : 64;
        wchar_t **nv = (wchar_t **)realloc(L->v, (size_t)nc * sizeof(wchar_t *));
        if (!nv) return false;
        L->v = nv;
        L->cap = nc;
    }
    memmove(&L->v[at + 1], &L->v[at], (size_t)(L->n - at) * sizeof(wchar_t *));
    L->v[at] = s;
    L->n++;
    return true;
}

static bool lines_write(const wchar_t *file, const Lines *L)
{
    size_t total = 1;
    for (int i = 0; i < L->n; i++) total += wcslen(L->v[i]) + 2;
    wchar_t *out = (wchar_t *)malloc(total * sizeof(wchar_t));
    if (!out) return false;
    wchar_t *p = out;
    for (int i = 0; i < L->n; i++) {
        size_t k = wcslen(L->v[i]);
        memcpy(p, L->v[i], k * sizeof(wchar_t));
        p += k;
        *p++ = L'\r';
        *p++ = L'\n';
    }
    *p = 0;
    bool ok = write_text(file, out);
    free(out);
    return ok;
}

static void lines_free(Lines *L)
{
    free(L->v);
    free(L->buf);
    memset(L, 0, sizeof *L);
}

/* returns index of the section header line, or -1; *end = first line after the section */
static int find_section(const Lines *L, const wchar_t *name, int *end)
{
    int start = -1;
    size_t nl = wcslen(name);
    for (int i = 0; i < L->n; i++) {
        const wchar_t *s = L->v[i];
        while (*s && iswspace(*s)) s++;
        if (*s != L'[') continue;
        if (start >= 0) { *end = i; return start; }
        if (!_wcsnicmp(s, name, nl)) start = i;
    }
    *end = L->n;
    return start;
}

/* first field of an [apps] line, expanded, for comparisons */
static bool app_line_path(const wchar_t *line, wchar_t *out, int cap)
{
    wchar_t tmp[DOCK_PATH_CAP];
    wcsncpy(tmp, line, DOCK_PATH_CAP - 1);
    tmp[DOCK_PATH_CAP - 1] = 0;
    wchar_t *bar = wcschr(tmp, L'|');
    if (bar) *bar = 0;
    wchar_t *s = trim(tmp);
    if (!*s || *s == L';' || *s == L'#' || *s == L'[') return false;
    ExpandEnvironmentStringsW(s, out, (DWORD)cap);
    return true;
}

bool config_pin(const wchar_t *file, const wchar_t *path)
{
    Lines L;
    if (!lines_read(file, &L)) return false;
    int end, sec = find_section(&L, L"[apps]", &end);
    bool ok;
    if (sec < 0) {
        static wchar_t hdr[] = L"[apps]";
        lines_insert(&L, L.n, hdr);
        ok = lines_insert(&L, L.n, (wchar_t *)path);
    } else {
        int at = end;
        while (at > sec + 1 && !trim(L.v[at - 1])[0]) at--;   /* before trailing blanks */
        ok = lines_insert(&L, at, (wchar_t *)path);
    }
    ok = ok && lines_write(file, &L);
    lines_free(&L);
    return ok;
}

bool config_unpin(const wchar_t *file, const wchar_t *path)
{
    Lines L;
    if (!lines_read(file, &L)) return false;
    int end, sec = find_section(&L, L"[apps]", &end);
    bool ok = false;
    for (int i = sec + 1; sec >= 0 && i < end; i++) {
        wchar_t p[DOCK_PATH_CAP];
        if (app_line_path(L.v[i], p, DOCK_PATH_CAP) && !_wcsicmp(p, path)) {
            memmove(&L.v[i], &L.v[i + 1], (size_t)(L.n - i - 1) * sizeof(wchar_t *));
            L.n--;
            ok = lines_write(file, &L);
            break;
        }
    }
    lines_free(&L);
    return ok;
}

bool config_set(const wchar_t *file, const wchar_t *key, const wchar_t *value)
{
    Lines L;
    if (!lines_read(file, &L)) return false;
    wchar_t line[256];
    swprintf(line, 256, L"%ls = %ls", key, value);
    size_t kl = wcslen(key);
    int end, sec = find_section(&L, L"[dock]", &end);
    bool ok = false, done = false;
    for (int i = sec + 1; sec >= 0 && i < end; i++) {
        wchar_t *s = L.v[i];
        while (*s && iswspace(*s)) s++;
        if (!_wcsnicmp(s, key, kl) && (s[kl] == L'=' || iswspace(s[kl]))) {
            L.v[i] = line;
            done = true;
            break;
        }
    }
    if (!done) {
        static wchar_t hdr[] = L"[dock]";
        if (sec < 0) {
            lines_insert(&L, 0, hdr);
            lines_insert(&L, 1, line);
        } else {
            lines_insert(&L, sec + 1, line);
        }
    }
    ok = lines_write(file, &L);
    lines_free(&L);
    return ok;
}
