/*
 * launchpad.c - every app on the computer in one full-screen grid, with
 * search and pages, like Launchpad on a Mac.
 *
 * The list comes from shell:AppsFolder (what the Start menu shows, desktop
 * programs and Store apps alike) and from the folders in [launchpad] folders.
 * It is read on a worker thread each time Launchpad opens; the previous list
 * shows until the new one is ready, so opening is instant after the first time.
 * Icons load on the UI thread a few per frame, and stay cached.
 */
#include "launchpad.h"
#include "app/app.h"
#include "core/platform.h"
#include "shell/shell.h"
#include "ui/popup.h"
#include <shlobj.h>
#include <shellapi.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#define LP_MAX 1200

typedef struct LpApp {
    wchar_t name[96];
    wchar_t path[300];      /* what to open: shell:AppsFolder\<id> or a file */
} LpApp;

typedef struct IconSlot {
    wchar_t  path[300];
    IconMips mips;
    bool     ok;
} IconSlot;

static struct {
    CRITICAL_SECTION lock;
    bool    lock_ok;
    LpApp  *list;           /* the list shown, sorted by name */
    int     n;
    volatile LONG busy;
    IconSlot *icons;
    int     nicons, cap_icons;
    /* the open popup */
    wchar_t query[96];
    int     page;
    float   slide, slide_v; /* page animation */
    bool    focus_search, started;
    bool    armed;            /* a button went down inside Launchpad */
    int     filtered[LP_MAX];
    int     nf;
} L;

/* ---------- reading the list ---------- */

static const GUID kBhidEnumItems = { 0x94f60519, 0x2850, 0x4924, { 0xaa, 0x5a, 0xd1, 0x5e, 0x84, 0x86, 0x80, 0x39 } };
static const GUID kIidEnumShellItems = { 0x70629033, 0xe363, 0x4a28, { 0xa5, 0x67, 0x0d, 0xb7, 0x80, 0x06, 0xe6, 0xd7 } };
static const GUID kIidShellItem = { 0x43826d1e, 0xe718, 0x42ee, { 0xbc, 0x55, 0xa1, 0xe2, 0x61, 0xc3, 0x7b, 0xfe } };

static bool ends_with(const wchar_t *s, const wchar_t *tail)
{
    size_t a = wcslen(s), b = wcslen(tail);
    return a >= b && !_wcsicmp(s + a - b, tail);
}

static bool contains_i(const wchar_t *hay, const wchar_t *needle)
{
    if (!needle[0]) return true;
    for (; *hay; hay++) {
        const wchar_t *h = hay, *n = needle;
        while (*h && *n && towlower(*h) == towlower(*n)) { h++; n++; }
        if (!*n) return true;
    }
    return false;
}

/* entries that are not apps: uninstallers, readme files, web links */
static bool skip_entry(const wchar_t *name, const wchar_t *target)
{
    static const wchar_t *bad_ext[] = { L".txt", L".chm", L".pdf", L".htm", L".html", L".url", L".ini", L".log", L".rtf" };
    if (contains_i(name, L"uninstall") || contains_i(target, L"unins0")) return true;
    for (size_t i = 0; i < sizeof bad_ext / sizeof bad_ext[0]; i++)
        if (ends_with(target, bad_ext[i])) return true;
    return false;
}

static void add_app(LpApp *list, int *n, const wchar_t *name, const wchar_t *path)
{
    if (*n >= LP_MAX || !name[0] || !path[0]) return;
    for (int i = 0; i < *n; i++)                       /* the same app twice */
        if (!_wcsicmp(list[i].name, name)) return;
    LpApp *a = &list[(*n)++];
    wcsncpy(a->name, name, 95);
    a->name[95] = 0;
    wcsncpy(a->path, path, 299);
    a->path[299] = 0;
}

static void read_apps_folder(LpApp *list, int *n)
{
    IShellItem *folder = NULL;
    if (FAILED(SHCreateItemFromParsingName(L"shell:AppsFolder", NULL, &kIidShellItem, (void **)&folder)) || !folder) return;
    IEnumShellItems *en = NULL;
    if (SUCCEEDED(IShellItem_BindToHandler(folder, NULL, &kBhidEnumItems, &kIidEnumShellItems, (void **)&en)) && en) {
        IShellItem *it = NULL;
        while (*n < LP_MAX && IEnumShellItems_Next(en, 1, &it, NULL) == S_OK && it) {
            LPWSTR name = NULL, id = NULL;
            IShellItem_GetDisplayName(it, SIGDN_NORMALDISPLAY, &name);
            IShellItem_GetDisplayName(it, SIGDN_PARENTRELATIVEPARSING, &id);
            if (name && id && !skip_entry(name, id)) {
                wchar_t path[300];
                _snwprintf(path, 299, L"shell:AppsFolder\\%ls", id);
                path[299] = 0;
                add_app(list, n, name, path);
            }
            CoTaskMemFree(name);
            CoTaskMemFree(id);
            IShellItem_Release(it);
            it = NULL;
        }
        IEnumShellItems_Release(en);
    }
    IShellItem_Release(folder);
}

static void read_folder(LpApp *list, int *n, const wchar_t *dir, int depth)
{
    if (depth > 3 || *n >= LP_MAX) return;
    wchar_t pat[MAX_PATH];
    _snwprintf(pat, MAX_PATH - 1, L"%ls\\*", dir);
    pat[MAX_PATH - 1] = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(pat, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == L'.') continue;
        if (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) continue;
        wchar_t full[MAX_PATH];
        _snwprintf(full, MAX_PATH - 1, L"%ls\\%ls", dir, fd.cFileName);
        full[MAX_PATH - 1] = 0;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) read_folder(list, n, full, depth + 1);
            continue;
        }
        if (!ends_with(fd.cFileName, L".exe") && !ends_with(fd.cFileName, L".lnk")) continue;
        wchar_t name[96];
        wcsncpy(name, fd.cFileName, 95);
        name[95] = 0;
        wchar_t *dot = wcsrchr(name, L'.');
        if (dot) *dot = 0;
        if (ends_with(fd.cFileName, L".exe")) {
            wchar_t desc[96];
            if (exe_description(full, desc, 96) && desc[0]) wcscpy(name, desc);
        }
        if (!skip_entry(name, full)) add_app(list, n, name, full);
    } while (*n < LP_MAX && FindNextFileW(h, &fd));
    FindClose(h);
}

static int by_name(const void *a, const void *b)
{
    return CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE | SORT_DIGITSASNUMBERS,
                           ((const LpApp *)a)->name, -1, ((const LpApp *)b)->name, -1, NULL, NULL, 0) - 2;
}

static DWORD WINAPI scan_thread(void *arg)
{
    wchar_t *folders = arg;
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    LpApp *list = calloc(LP_MAX, sizeof *list);
    int n = 0;
    if (list) {
        DWORD t0 = GetTickCount();
        read_apps_folder(list, &n);
        int from_shell = n;
        for (wchar_t *ctx = NULL, *tok = wcstok_s(folders, L";|", &ctx); tok; tok = wcstok_s(NULL, L";|", &ctx)) {
            while (*tok == L' ') tok++;
            wchar_t dir[MAX_PATH];
            if (!ExpandEnvironmentStringsW(tok, dir, MAX_PATH)) continue;
            size_t len = wcslen(dir);
            while (len && (dir[len - 1] == L'\\' || dir[len - 1] == L'/' || dir[len - 1] == L' ')) dir[--len] = 0;
            if (len) read_folder(list, &n, dir, 0);
        }
        qsort(list, (size_t)n, sizeof *list, by_name);
        trace("launchpad: %d apps (%d from the Applications folder) in %lu ms", n, from_shell, GetTickCount() - t0);
        EnterCriticalSection(&L.lock);
        LpApp *old = L.list;
        L.list = list;
        L.n = n;
        LeaveCriticalSection(&L.lock);
        free(old);
    }
    free(folders);
    if (SUCCEEDED(co)) CoUninitialize();
    InterlockedExchange(&L.busy, 0);
    popup_invalidate();
    return 0;
}

void launchpad_refresh(void)
{
    if (!L.lock_ok) {
        InitializeCriticalSection(&L.lock);
        L.lock_ok = true;
    }
    if (InterlockedCompareExchange(&L.busy, 1, 0) != 0) return;
    wchar_t *folders = _wcsdup(app.cfg.lp_folders);
    HANDLE t = folders ? CreateThread(NULL, 0, scan_thread, folders, 0, NULL) : NULL;
    if (t) CloseHandle(t);
    else {
        free(folders);
        InterlockedExchange(&L.busy, 0);
    }
}

/* ---------- icons ---------- */

static IconSlot *icon_for(const wchar_t *path, int px, int *budget)
{
    for (int i = 0; i < L.nicons; i++)
        if (!wcscmp(L.icons[i].path, path)) return &L.icons[i];
    if (*budget <= 0) return NULL;
    (*budget)--;
    if (L.nicons == L.cap_icons) {
        int cap = L.cap_icons ? L.cap_icons * 2 : 128;
        IconSlot *grown = realloc(L.icons, (size_t)cap * sizeof *grown);
        if (!grown) return NULL;
        L.icons = grown;
        L.cap_icons = cap;
    }
    IconSlot *s = &L.icons[L.nicons++];
    memset(s, 0, sizeof *s);
    wcsncpy(s->path, path, 299);
    s->ok = icon_load(path, px, &s->mips);
    return s;
}

/* ---------- the popup ---------- */

static void filter(void)
{
    L.nf = 0;
    for (int i = 0; i < L.n && L.nf < LP_MAX; i++)
        if (contains_i(L.list[i].name, L.query)) L.filtered[L.nf++] = i;
}

static void launch(const LpApp *a)
{
    SHELLEXECUTEINFOW sei;
    memset(&sei, 0, sizeof sei);
    sei.cbSize = sizeof sei;
    sei.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_ASYNCOK;
    sei.lpVerb = L"open";
    sei.lpFile = a->path;
    sei.nShow = SW_SHOWNORMAL;
    if (!ShellExecuteExW(&sei)) trace("launchpad: could not open %ls (%lu)", a->path, GetLastError());
}

/* the blurred, darkened screen behind the grid; drawn once per open */
static void body(Popup *p, Canvas *c)
{
    const Image *g = &p->glass.src;
    float dim = app.dark ? 0.50f : 0.62f;
    for (int y = 0; y < c->h; y++) {
        uint32_t *row = c->px + (size_t)y * (size_t)c->w;
        int sy = g->px ? y * g->h / c->h : 0;
        for (int x = 0; x < c->w; x++) {
            uint32_t s = 0xff202024u;
            if (g->px) s = g->px[(size_t)sy * (size_t)g->w + (size_t)(x * g->w / c->w)];
            uint32_t r = (uint32_t)(((s >> 16) & 255u) * dim), gg = (uint32_t)(((s >> 8) & 255u) * dim),
                     bb = (uint32_t)((s & 255u) * dim);
            row[x] = 0xff000000u | (r << 16) | (gg << 8) | bb;
        }
    }
}

static void draw(Popup *p, Ui *u)
{
    Canvas *c = u->c;
    float s = u->s, W = (float)c->w, H = (float)c->h;
    if (!L.started) {
        L.started = true;
        if (L.focus_search) u->focus = 1;
    }
    /* Launchpad opens under the pointer, so the release of the click that opened it
       lands here; only a click that also started here counts */
    if (u->pressed) L.armed = true;
    if (!L.armed) u->released = false;
    Rgba white = { 1.f, 1.f, 1.f, 0.96f }, dim = { 1.f, 1.f, 1.f, 0.55f };

    /* search */
    float fw = 260.f * s, fh = 34.f * s, fx = (W - fw) * 0.5f, fy = 46.f * s;
    UiTheme keep = u->th;
    ui_theme(&u->th, true);                /* always light text on the dark backdrop */
    wchar_t before[96];
    wcscpy(before, L.query);
    bool enter = ui_text_field(u, 1, fx, fy, fw, fh, L.query, 96, L"Search", GL_SEARCH, false);
    if (wcscmp(before, L.query)) L.page = 0;

    EnterCriticalSection(&L.lock);
    filter();

    /* grid */
    float cellw = 136.f * s, cellh = 128.f * s, top = fy + fh + 40.f * s, bottom = H - 70.f * s;
    int cols = (int)fmaxf(1.f, fminf(8.f, floorf((W - 80.f * s) / cellw)));
    int rows = (int)fmaxf(1.f, fminf(5.f, floorf((bottom - top) / cellh)));
    int per = cols * rows;
    int pages = L.nf ? (L.nf + per - 1) / per : 1;
    if (!L.query[0] || pages > 1) {
        if (u->wheel < -0.5f || u->key == VK_RIGHT || u->key == VK_NEXT) L.page++;
        if (u->wheel > 0.5f || u->key == VK_LEFT || u->key == VK_PRIOR) L.page--;
    }
    if (L.page >= pages) L.page = pages - 1;
    if (L.page < 0) L.page = 0;
    if (fabsf(L.slide - (float)L.page) > 0.001f) {
        animate(&L.slide, &L.slide_v, (float)L.page, 1.f / 60.f, 0.28f, false);
        u->again = true;
    }

    float gx = (W - (float)cols * cellw) * 0.5f;
    float isz = roundf(68.f * s);
    int budget = 6, label_px = (int)roundf(12.5f * s);
    int first = (int)floorf(L.slide), last = (int)ceilf(L.slide);
    bool clicked_item = false;
    for (int pg = first; pg <= last && pg < pages; pg++) {
        float shift = ((float)pg - L.slide) * W;
        for (int k = 0; k < per; k++) {
            int idx = pg * per + k;
            if (idx >= L.nf) break;
            const LpApp *a = &L.list[L.filtered[idx]];
            float cx = gx + (float)(k % cols) * cellw + shift, cy = top + (float)(k / cols) * cellh;
            if (cx + cellw < 0.f || cx > W) continue;
            bool hot = ui_inside(u, cx + 8.f * s, cy, cellw - 16.f * s, cellh - 8.f * s) && pg == L.page;
            bool down = hot && u->down;
            float z = down ? 0.92f : 1.f, ix = cx + (cellw - isz * z) * 0.5f, iy = cy + 10.f * s + isz * (1.f - z) * 0.5f;
            IconSlot *slot = icon_for(a->path, (int)isz, &budget);
            if (slot && slot->ok) {
                const Image *im = icon_pick(&slot->mips, isz * z);
                if (im) canvas_image(c, im, ix, iy, isz * z, 1.f, down ? 0.8f : 1.f);
            } else {
                Rgba ph = { 1.f, 1.f, 1.f, 0.10f };
                canvas_rrect(c, ix + 4.f * s, iy + 4.f * s, isz - 8.f * s, isz - 8.f * s, 14.f * s, ph, ph, 0.f);
                if (!slot) u->again = true;
            }
            ui_draw_text(c, a->name, cx + cellw * 0.5f, cy + 10.f * s + isz + 18.f * s, label_px, FW_MEDIUM,
                         white, UI_CENTER, cellw - 14.f * s);
            if (hot && u->released && !u->consumed) {
                u->consumed = true;
                clicked_item = true;
                launch(a);
                p->done = true;
            }
        }
    }
    if (enter && L.nf > 0 && !clicked_item) {
        launch(&L.list[L.filtered[0]]);
        p->done = true;
    }

    /* empty or loading */
    if (L.nf == 0) {
        const wchar_t *msg = L.n == 0 ? L"Finding your apps\x2026" : L"No apps match your search";
        ui_draw_text(c, msg, W * 0.5f, (top + bottom) * 0.5f, (int)roundf(15.f * s), FW_MEDIUM, dim, UI_CENTER, 0.f);
        if (L.n == 0) u->again = true;
    }
    LeaveCriticalSection(&L.lock);

    /* page dots */
    if (pages > 1) {
        float d = 7.f * s, gap = 9.f * s, total = (float)pages * d + (float)(pages - 1) * gap;
        float x = (W - total) * 0.5f, y = H - 42.f * s;
        for (int i = 0; i < pages && i < 40; i++) {
            Rgba col = i == L.page ? white : (Rgba){ 1.f, 1.f, 1.f, 0.35f };
            canvas_rrect(c, x, y, d, d, d * 0.5f, col, col, 0.f);
            if (ui_inside(u, x - 4.f * s, y - 8.f * s, d + 8.f * s, d + 16.f * s) && u->released && !u->consumed) {
                L.page = i;
                u->consumed = true;
            }
            x += d + gap;
        }
    }
    u->th = keep;

    /* a click on the background closes Launchpad, as on a Mac */
    if (u->released && !u->consumed && !ui_inside(u, fx, fy, fw, fh)) p->done = true;
    if (!p->done && budget <= 0) u->again = true;
}

void launchpad_show(bool search)
{
    static bool open;
    if (open) return;
    open = true;
    launchpad_refresh();
    L.query[0] = 0;
    L.page = 0;
    L.slide = 0.f;
    L.slide_v = 0.f;
    L.started = false;
    L.armed = false;
    L.focus_search = true;
    (void)search;          /* the field always takes the keyboard; typing starts a search */
    Popup p;
    memset(&p, 0, sizeof p);
    p.draw = draw;
    p.body_draw = body;
    p.place = POP_FULLSCREEN;
    p.plain = true;
    POINT pt;
    GetCursorPos(&pt);
    p.anchor.left = pt.x;
    p.anchor.top = pt.y;
    p.anchor.right = pt.x + 1;
    p.anchor.bottom = pt.y + 1;
    p.w = p.h = 100.f;
    popup_run(&p);
    open = false;
    app_wake();
}
