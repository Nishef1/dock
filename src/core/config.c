/*
 * config.c - dock.ini: the settings schema, loading (with inih) and
 * in-place editing that keeps the user's comments and ordering.
 *
 *   [dock]     key = value
 *   [menubar]  key = value
 *   [apps]     app = path | label | arguments      separator =
 */
#include "config.h"
#include <ini.h>
#include <ctype.h>
#include <math.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#define OFF(f) offsetof(Config, f)

const wchar_t *const kGroupTitles[GROUP_COUNT] = {
    L"Appearance", L"Glass", L"Magnification", L"Animation", L"Behaviour", L"Menu bar"
};

const Setting kSettings[] = {
    /* section    key                 alias            type       offset                   def   lo    hi    step unit */
    { "dock", "style",              "backdrop",      SET_ENUM,  OFF(style),              0,    0,    4,    1,  "",
      "glass|frosted|blur|acrylic|solid", L"Liquid Glass|Frosted glass|Windows blur|Windows acrylic|Solid",
      L"Style", GROUP_LOOK },
    { "dock", "theme",              NULL,            SET_ENUM,  OFF(theme),              0,    0,    2,    1,  "",
      "auto|light|dark", L"Follow Windows|Light|Dark", L"Theme", GROUP_LOOK },
    { "dock", "position",           NULL,            SET_ENUM,  OFF(position),           0,    0,    2,    1,  "",
      "bottom|left|right", L"Bottom|Left|Right", L"Position on screen", GROUP_LOOK },
    { "dock", "icon_size",          NULL,            SET_FLOAT, OFF(icon_size),          50,   24,   128,  1,  "px", NULL, NULL, L"Icon size", GROUP_LOOK },
    { "dock", "spacing",            NULL,            SET_FLOAT, OFF(spacing),            6,    0,    32,   1,  "px", NULL, NULL, L"Space between icons", GROUP_LOOK },
    { "dock", "margin",             "bottom_margin", SET_FLOAT, OFF(margin),             6,    0,    64,   1,  "px", NULL, NULL, L"Distance from the screen edge", GROUP_LOOK },
    { "dock", "roundness",          NULL,            SET_FLOAT, OFF(roundness),          62,   0,    100,  1,  "%",  NULL, NULL, L"Corner roundness", GROUP_LOOK },
    { "dock", "shadow",             NULL,            SET_FLOAT, OFF(shadow),             55,   0,    100,  1,  "%",  NULL, NULL, L"Dock shadow", GROUP_LOOK },
    { "dock", "icon_shadow",        NULL,            SET_BOOL,  OFF(icon_shadow),        1,    0,    1,    1,  "",   NULL, NULL, L"Icon shadows", GROUP_LOOK },
    { "dock", "labels",             NULL,            SET_BOOL,  OFF(labels),             1,    0,    1,    1,  "",   NULL, NULL, L"App name above the hovered icon", GROUP_LOOK },
    { "dock", "indicators",         NULL,            SET_BOOL,  OFF(indicators),         1,    0,    1,    1,  "",   NULL, NULL, L"Dots under open apps", GROUP_LOOK },

    { "dock", "tint",               NULL,            SET_FLOAT, OFF(tint),               22,   0,    100,  1,  "%",  NULL, NULL, L"Tint (how milky)", GROUP_GLASS },
    { "dock", "blur",               NULL,            SET_FLOAT, OFF(blur),               6,    0,    40,   1,  "px", NULL, NULL, L"Blur", GROUP_GLASS },
    { "dock", "refraction",         NULL,            SET_FLOAT, OFF(refraction),         65,   0,    100,  1,  "%",  NULL, NULL, L"Refraction at the edges", GROUP_GLASS },
    { "dock", "highlight",          NULL,            SET_FLOAT, OFF(highlight),          75,   0,    100,  1,  "%",  NULL, NULL, L"Specular highlights", GROUP_GLASS },
    { "dock", "glass_refresh",      NULL,            SET_FLOAT, OFF(glass_refresh),      400,  0,    3000, 50, "ms", NULL, NULL, L"Refresh what is behind the glass every", GROUP_GLASS },

    { "dock", "magnify",            NULL,            SET_BOOL,  OFF(magnify),            1,    0,    1,    1,  "",   NULL, NULL, L"Magnification", GROUP_MAGNIFY },
    { "dock", "max_size",           NULL,            SET_FLOAT, OFF(max_size),           86,   24,   256,  1,  "px", NULL, NULL, L"Magnified icon size", GROUP_MAGNIFY },
    { "dock", "magnify_range",      NULL,            SET_FLOAT, OFF(magnify_range),      3,    1,    8,    0.5f, "",  NULL, NULL, L"Wave width (icons)", GROUP_MAGNIFY },
    { "dock", "magnify_curve",      NULL,            SET_ENUM,  OFF(magnify_curve),      0,    0,    2,    1,  "",
      "cosine|gaussian|linear", L"Smooth (macOS)|Gaussian|Linear", L"Wave shape", GROUP_MAGNIFY },
    { "dock", "magnify_speed",      NULL,            SET_FLOAT, OFF(magnify_speed),      220,  40,  1000, 10,  "ms", NULL, NULL, L"Magnification speed", GROUP_MAGNIFY },
    { "dock", "easing",             NULL,            SET_ENUM,  OFF(easing),             0,    0,    1,    1,  "",
      "smooth|spring", L"Smooth|Spring (slight overshoot)", L"Motion", GROUP_MAGNIFY },

    { "dock", "bounce",             NULL,            SET_BOOL,  OFF(bounce),             1,    0,    1,    1,  "",   NULL, NULL, L"Bounce while an app opens", GROUP_ANIM },
    { "dock", "bounce_height",      NULL,            SET_FLOAT, OFF(bounce_height),      50,   0,    150,  5,  "%",  NULL, NULL, L"Bounce height", GROUP_ANIM },
    { "dock", "bounce_duration",    NULL,            SET_FLOAT, OFF(bounce_duration),    900,  200,  3000, 50, "ms", NULL, NULL, L"Bounce duration", GROUP_ANIM },
    { "dock", "bounce_count",       NULL,            SET_FLOAT, OFF(bounce_count),       2,    1,    5,    1,  "",   NULL, NULL, L"Bounces", GROUP_ANIM },
    { "dock", "fade_speed",         NULL,            SET_FLOAT, OFF(fade_speed),         320,  40,  1500, 10,  "ms", NULL, NULL, L"Icons appear and leave in", GROUP_ANIM },
    { "dock", "hide_speed",         NULL,            SET_FLOAT, OFF(hide_speed),         320,  40,  1500, 10,  "ms", NULL, NULL, L"Auto-hide slides in", GROUP_ANIM },

    { "dock", "autohide",           NULL,            SET_BOOL,  OFF(autohide),           0,    0,    1,    1,  "",   NULL, NULL, L"Automatically hide and show the dock", GROUP_BEHAVIOUR },
    { "dock", "hide_delay",         NULL,            SET_FLOAT, OFF(hide_delay),         350,  0,    5000, 50, "ms", NULL, NULL, L"Hide after", GROUP_BEHAVIOUR },
    { "dock", "show_running",       NULL,            SET_BOOL,  OFF(show_running),       1,    0,    1,    1,  "",   NULL, NULL, L"Show open apps that are not pinned", GROUP_BEHAVIOUR },
    { "dock", "show_recent",        NULL,            SET_FLOAT, OFF(show_recent),        3,    0,    8,    1,  "",   NULL, NULL, L"Recent apps to keep", GROUP_BEHAVIOUR },
    { "dock", "reserve_space",      NULL,            SET_BOOL,  OFF(reserve_space),      0,    0,    1,    1,  "",   NULL, NULL, L"Keep maximised windows clear of the dock", GROUP_BEHAVIOUR },
    { "dock", "hide_on_fullscreen", NULL,            SET_BOOL,  OFF(hide_on_fullscreen), 1,    0,    1,    1,  "",   NULL, NULL, L"Hide for full-screen apps and games", GROUP_BEHAVIOUR },

    { "menubar", "enabled",         NULL,            SET_BOOL,  OFF(mb_enabled),         1,    0,    1,    1,  "",   NULL, NULL, L"Show the menu bar", GROUP_MENUBAR },
    { "menubar", "height",          NULL,            SET_FLOAT, OFF(mb_height),          28,   20,   48,   1,  "px", NULL, NULL, L"Height", GROUP_MENUBAR },
    { "menubar", "style",           NULL,            SET_ENUM,  OFF(mb_style),           0,    0,    4,    1,  "",
      "glass|frosted|blur|acrylic|solid", L"Liquid Glass|Frosted glass|Windows blur|Windows acrylic|Solid",
      L"Style", GROUP_MENUBAR },
    { "menubar", "app_menus",       NULL,            SET_BOOL,  OFF(mb_app_menus),       1,    0,    1,    1,  "",   NULL, NULL, L"Show the active app's menus", GROUP_MENUBAR },
    { "menubar", "show_date",       NULL,            SET_BOOL,  OFF(mb_date),            1,    0,    1,    1,  "",   NULL, NULL, L"Show the date", GROUP_MENUBAR },
    { "menubar", "show_seconds",    NULL,            SET_BOOL,  OFF(mb_seconds),         0,    0,    1,    1,  "",   NULL, NULL, L"Show seconds", GROUP_MENUBAR },
    { "menubar", "show_battery",    NULL,            SET_BOOL,  OFF(mb_battery),         1,    0,    1,    1,  "",   NULL, NULL, L"Show battery", GROUP_MENUBAR },
};
const int kSettingCount = (int)(sizeof kSettings / sizeof kSettings[0]);

/* ---------- schema access ---------- */

float setting_get(const Config *c, const Setting *s)
{
    const char *p = (const char *)c + s->offset;
    switch (s->type) {
    case SET_FLOAT: return *(const float *)p;
    case SET_BOOL:  return *(const bool *)p ? 1.f : 0.f;
    default:        return (float)*(const int *)p;
    }
}

void setting_put(Config *c, const Setting *s, float v)
{
    char *p = (char *)c + s->offset;
    v = clampf(v, s->lo, s->hi);
    switch (s->type) {
    case SET_FLOAT: *(float *)p = v; break;
    case SET_BOOL:  *(bool *)p = v >= 0.5f; break;
    default:        *(int *)p = (int)(v + 0.5f); break;
    }
}

/* n-th '|' separated field of a list */
static bool list_item(const char *list, int n, char *out, int cap)
{
    for (int i = 0; list && i < n; i++) {
        list = strchr(list, '|');
        if (list) list++;
    }
    if (!list) return false;
    int k = 0;
    while (list[k] && list[k] != '|' && k < cap - 1) { out[k] = list[k]; k++; }
    out[k] = 0;
    return k > 0;
}

void setting_format(const Config *c, const Setting *s, wchar_t *out, int cap)
{
    float v = setting_get(c, s);
    if (s->type == SET_BOOL) {
        swprintf(out, (size_t)cap, L"%d", v >= 0.5f ? 1 : 0);
    } else if (s->type == SET_ENUM) {
        char name[32];
        if (!list_item(s->names, (int)v, name, 32)) strcpy(name, "0");
        swprintf(out, (size_t)cap, L"%hs", name);
    } else if (fabsf(v - roundf(v)) < 0.001f) {
        swprintf(out, (size_t)cap, L"%d", (int)roundf(v));
    } else {
        swprintf(out, (size_t)cap, L"%.2g", (double)v);
    }
}

static void setting_parse(Config *c, const Setting *s, const char *v)
{
    while (*v == ' ' || *v == '\t') v++;
    if (s->type == SET_BOOL) {
        bool b = !_stricmp(v, "1") || !_stricmp(v, "true") || !_stricmp(v, "yes") || !_stricmp(v, "on");
        setting_put(c, s, b ? 1.f : 0.f);
    } else if (s->type == SET_ENUM) {
        char name[32];
        for (int i = 0; list_item(s->names, i, name, 32); i++)
            if (!_stricmp(name, v)) { setting_put(c, s, (float)i); return; }
        if (s->offset == OFF(style) && !_stricmp(v, "none")) setting_put(c, s, STYLE_SOLID);
    } else {
        char *end = NULL;
        double d = strtod(v, &end);
        if (end != v) setting_put(c, s, (float)d);
    }
}

void config_defaults(Config *c)
{
    memset(c, 0, sizeof *c);
    for (int i = 0; i < kSettingCount; i++) setting_put(c, &kSettings[i], kSettings[i].def);
}

/* ---------- file I/O ---------- */

static char *read_bytes(const wchar_t *file, int *len_out)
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
    if (len_out) *len_out = (int)got;
    return buf;
}

static wchar_t *read_text(const wchar_t *file)
{
    int got = 0;
    char *buf = read_bytes(file, &got);
    if (!buf) return NULL;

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


/* ---------- default file ---------- */

static const wchar_t *const kDefaultApps[] = {
    L"%windir%\\explorer.exe | File Explorer",
    L"%ProgramFiles(x86)%\\Microsoft\\Edge\\Application\\msedge.exe | Microsoft Edge",
    L"%ProgramFiles%\\Google\\Chrome\\Application\\chrome.exe | Google Chrome",
    L"shell:AppsFolder\\Microsoft.WindowsTerminal_8wekyb3d8bbwe!App | Terminal",
    L"shell:AppsFolder\\Microsoft.WindowsNotepad_8wekyb3d8bbwe!App | Notepad",
    L"shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App | Calculator",
    L"shell:AppsFolder\\windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel | Settings",
    NULL,   /* separator */
    L"shell:Downloads | Downloads",
    L"shell:RecycleBinFolder | Recycle Bin",
};

bool config_write_default(const wchar_t *file)
{
    Config c;
    config_defaults(&c);
    size_t cap = 16384, n = 0;
    wchar_t *t = (wchar_t *)malloc(cap * sizeof(wchar_t));
    if (!t) return false;
#define PUT(...) do { n += (size_t)swprintf(t + n, cap - n, __VA_ARGS__); } while (0)
    PUT(L"; LiteDock settings. Right-click the dock > Dock Settings to change them with a\r\n");
    PUT(L"; live preview, or edit this file: the dock reloads the moment it is saved.\r\n");
    PUT(L"; Sizes are in pixels at 100%% display scaling; times are in milliseconds.\r\n");
    const char *sec = "";
    for (int i = 0; i < kSettingCount; i++) {
        const Setting *s = &kSettings[i];
        if (strcmp(sec, s->section)) {
            sec = s->section;
            PUT(L"\r\n[%hs]\r\n", sec);
        }
        wchar_t v[64];
        setting_format(&c, s, v, 64);
        if (s->type == SET_ENUM) PUT(L"%-18hs = %-8ls ; %hs\r\n", s->key, v, s->names);
        else                     PUT(L"%-18hs = %ls\r\n", s->key, v);
    }
    PUT(L"\r\n[apps]\r\n");
    PUT(L"; app = path | label (optional) | arguments (optional)\r\n");
    PUT(L"; Paths may be .exe, .lnk, folders, files, %%ENV%% paths or shell: locations.\r\n");
    PUT(L"; Store apps: shell:AppsFolder\\<AppUserModelID>, see Get-StartApps in PowerShell.\r\n");
    for (size_t i = 0; i < sizeof kDefaultApps / sizeof kDefaultApps[0]; i++) {
        if (kDefaultApps[i]) PUT(L"app = %ls\r\n", kDefaultApps[i]);
        else PUT(L"separator =\r\n");
    }
#undef PUT
    bool ok = write_text(file, t);
    free(t);
    return ok;
}

/* ---------- helpers ---------- */

static wchar_t *trim(wchar_t *s)
{
    while (*s && iswspace(*s)) s++;
    size_t n = wcslen(s);
    while (n && iswspace(s[n - 1])) s[--n] = 0;
    return s;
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

/*
 * The value of an [apps] line. Current files use "app = ...", "separator =".
 * Files from LiteDock 1.x had bare "path | label" lines; inih splits those at
 * the first ':' (or not at all), so glue them back together.
 */
static bool app_line_value(const char *name, const char *value, char *out, size_t cap, bool *sep)
{
    *sep = false;
    if (!_stricmp(name, "app")) {
        if (!value) return false;
        snprintf(out, cap, "%s", value);
        return true;
    }
    if (!_stricmp(name, "separator") || !strcmp(name, "-") || !strcmp(name, "---")) {
        *sep = true;
        return true;
    }
    if (value) snprintf(out, cap, "%s:%s", name, value);
    else snprintf(out, cap, "%s", name);
    return true;
}

/* ---------- loading ---------- */

typedef struct LoadCtx {
    Config   *c;
    AppEntry *apps;
    int      *n;
    int       cap;
    int       entry;
} LoadCtx;

static int on_ini(void *user, const char *section, const char *name, const char *value)
{
    LoadCtx *L = (LoadCtx *)user;
    if (!_stricmp(section, "apps")) {
        char line[PATH_CAP * 2];
        bool sep;
        if (!app_line_value(name, value, line, sizeof line, &sep)) return 1;
        int entry = L->entry++;
        if (*L->n >= L->cap) return 1;
        AppEntry *a = &L->apps[*L->n];
        memset(a, 0, sizeof *a);
        a->entry = entry;
        if (sep) {
            a->separator = true;
            (*L->n)++;
            return 1;
        }
        wchar_t w[PATH_CAP * 2];
        if (!MultiByteToWideChar(CP_UTF8, 0, line, -1, w, PATH_CAP * 2)) return 1;
        wchar_t *parts[3] = { NULL, NULL, NULL };
        int np = split_bar(w, parts, 3);
        if (!parts[0][0]) return 1;
        ExpandEnvironmentStringsW(parts[0], a->path, PATH_CAP);
        if (!path_exists(a->path)) return 1;              /* not installed here */
        if (np > 1) wcsncpy(a->label, parts[1], 127);
        if (np > 2) wcsncpy(a->args, parts[2], 511);
        (*L->n)++;
        return 1;
    }
    if (!value) return 1;
    for (int i = 0; i < kSettingCount; i++) {
        const Setting *s = &kSettings[i];
        if (_stricmp(section, s->section)) continue;
        if (!_stricmp(name, s->key) || (s->alias && !_stricmp(name, s->alias))) {
            setting_parse(L->c, s, value);
            break;
        }
    }
    return 1;
}

bool config_load(const wchar_t *file, Config *c, AppEntry *apps, int *napps, int cap)
{
    config_defaults(c);
    *napps = 0;
    char *text = read_bytes(file, NULL);
    if (!text) return false;
    LoadCtx L = { c, apps, napps, cap, 0 };
    ini_parse_string(text, on_ini, &L);
    free(text);
    if (c->max_size < c->icon_size) c->max_size = c->icon_size;

    /* drop separators that ended up first, last or doubled */
    int w = 0;
    for (int i = 0; i < *napps; i++) {
        if (apps[i].separator && (w == 0 || apps[w - 1].separator)) continue;
        if (w != i) apps[w] = apps[i];
        w++;
    }
    while (w > 0 && apps[w - 1].separator) w--;
    *napps = w;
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

/* is this line an entry of [apps]? fills the expanded path when it is an app */
static bool app_entry_line(const wchar_t *line, wchar_t *path, int cap, bool *sep)
{
    wchar_t tmp[PATH_CAP];
    wcsncpy(tmp, line, PATH_CAP - 1);
    tmp[PATH_CAP - 1] = 0;
    wchar_t *s = trim(tmp);
    *sep = false;
    if (!*s || *s == L';' || *s == L'#' || *s == L'[') return false;
    if (!_wcsnicmp(s, L"separator", 9) || !wcscmp(s, L"-") || !wcscmp(s, L"---")) {
        *sep = true;
        return true;
    }
    if (!_wcsnicmp(s, L"app", 3)) {
        wchar_t *q = trim(s + 3);
        if (*q == L'=' || *q == L':') s = trim(q + 1);
    }
    wchar_t *bar = wcschr(s, L'|');
    if (bar) *bar = 0;
    s = trim(s);
    if (path) ExpandEnvironmentStringsW(s, path, (DWORD)cap);
    return true;
}

static void section_name(const char *sec, wchar_t *out, int cap)
{
    swprintf(out, (size_t)cap, L"[%hs]", sec);
}

bool config_pin(const wchar_t *file, const wchar_t *path)
{
    Lines L;
    if (!lines_read(file, &L)) return false;
    wchar_t line[PATH_CAP + 16];
    swprintf(line, PATH_CAP + 16, L"app = %ls", path);
    int end, sec = find_section(&L, L"[apps]", &end);
    bool ok;
    if (sec < 0) {
        static wchar_t hdr[] = L"[apps]";
        lines_insert(&L, L.n, hdr);
        ok = lines_insert(&L, L.n, line);
    } else {
        int at = end;
        while (at > sec + 1 && !trim(L.v[at - 1])[0]) at--;   /* before trailing blanks */
        ok = lines_insert(&L, at, line);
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
        wchar_t p[PATH_CAP];
        bool sep;
        if (app_entry_line(L.v[i], p, PATH_CAP, &sep) && !sep && !_wcsicmp(p, path)) {
            memmove(&L.v[i], &L.v[i + 1], (size_t)(L.n - i - 1) * sizeof(wchar_t *));
            L.n--;
            ok = lines_write(file, &L);
            break;
        }
    }
    lines_free(&L);
    return ok;
}

static int cmp_int(const void *a, const void *b)
{
    return *(const int *)a - *(const int *)b;
}

bool config_reorder(const wchar_t *file, const int *entries, int n)
{
    if (n <= 0) return true;
    Lines L;
    if (!lines_read(file, &L)) return false;
    int end, sec = find_section(&L, L"[apps]", &end);
    bool ok = false;
    int *line_of = (int *)malloc(sizeof(int) * (size_t)(L.n + 1));
    int *slots = (int *)malloc(sizeof(int) * (size_t)n);
    wchar_t **orig = (wchar_t **)malloc(sizeof(wchar_t *) * (size_t)(L.n + 1));
    if (sec >= 0 && line_of && slots && orig) {
        int ne = 0;
        for (int i = sec + 1; i < end; i++) {
            bool sep;
            if (app_entry_line(L.v[i], NULL, 0, &sep)) line_of[ne++] = i;
        }
        memcpy(orig, L.v, sizeof(wchar_t *) * (size_t)L.n);
        bool valid = true;
        for (int i = 0; i < n; i++) {
            if (entries[i] < 0 || entries[i] >= ne) valid = false;
            slots[i] = entries[i];
        }
        if (valid) {
            qsort(slots, (size_t)n, sizeof(int), cmp_int);
            for (int i = 0; i < n; i++) L.v[line_of[slots[i]]] = orig[line_of[entries[i]]];
            ok = lines_write(file, &L);
        }
    }
    free(line_of);
    free(slots);
    free(orig);
    lines_free(&L);
    return ok;
}

/* set many keys of one section with a single rewrite */
static bool set_keys(Lines *L, const char *section, const char *const *keys, wchar_t *const *values, int n)
{
    wchar_t hdr[64];
    section_name(section, hdr, 64);
    int end, sec = find_section(L, hdr, &end);
    if (sec < 0) {
        wchar_t *h = _wcsdup(hdr);
        static wchar_t blank[] = L"";
        if (!h) return false;
        /* settings sections go before [apps] */
        int at = L->n, aend;
        int apps = find_section(L, L"[apps]", &aend);
        if (apps >= 0) at = apps;
        lines_insert(L, at, h);
        lines_insert(L, at + 1, blank);
        sec = at;
        end = at + 1;
    }
    for (int k = 0; k < n; k++) {
        size_t kl = strlen(keys[k]);
        bool done = false;
        for (int i = sec + 1; i < end; i++) {
            const wchar_t *s = L->v[i];
            while (*s && iswspace(*s)) s++;
            bool match = true;
            for (size_t j = 0; j < kl && match; j++)
                if (towlower(s[j]) != (wchar_t)tolower((unsigned char)keys[k][j])) match = false;
            if (match && (s[kl] == L'=' || iswspace(s[kl]))) {
                L->v[i] = values[k];
                done = true;
                break;
            }
        }
        if (!done) {
            int at = end;
            while (at > sec + 1 && !trim(L->v[at - 1])[0]) at--;
            lines_insert(L, at, values[k]);
            end++;
        }
    }
    return true;
}

bool config_set(const wchar_t *file, const char *section, const char *key, const wchar_t *value)
{
    Lines L;
    if (!lines_read(file, &L)) return false;
    wchar_t line[512];
    swprintf(line, 512, L"%hs = %ls", key, value);
    wchar_t *vals[1] = { line };
    const char *keys[1] = { key };
    bool ok = set_keys(&L, section, keys, vals, 1) && lines_write(file, &L);
    lines_free(&L);
    return ok;
}

bool config_save(const wchar_t *file, const Config *c)
{
    Lines L;
    if (!lines_read(file, &L)) return false;
    static wchar_t lines_buf[64][128];
    const char *keys[64];
    wchar_t *vals[64];
    bool ok = true;
    const char *sections[2] = { "dock", "menubar" };
    for (int si = 0; si < 2 && ok; si++) {
        int n = 0;
        for (int i = 0; i < kSettingCount && n < 64; i++) {
            const Setting *s = &kSettings[i];
            if (strcmp(s->section, sections[si])) continue;
            wchar_t v[64];
            setting_format(c, s, v, 64);
            swprintf(lines_buf[n], 128, L"%-18hs = %ls", s->key, v);
            keys[n] = s->key;
            vals[n] = lines_buf[n];
            n++;
        }
        /* an old alias line (e.g. bottom_margin) would shadow the new key: rename it */
        ok = set_keys(&L, sections[si], keys, vals, n);
    }
    ok = ok && lines_write(file, &L);
    lines_free(&L);
    return ok;
}
