#include "spotlight.h"
#include "index.h"
#include "app/app.h"
#include "core/platform.h"
#include "launchpad/launchpad.h"
#include "ui/popup.h"
#include "ui/menu.h"
#include <shellapi.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#define MAX_APPS  4
#define MAX_FILES 8
#define W_DIP     680.f
#define FIELD_DIP 58.f
#define ROW_DIP   36.f
#define MAX_RECENT 6

enum { SP_MODE_ALL, SP_MODE_APPS, SP_MODE_FILES, SP_MODE_ACTIONS };
static wchar_t recent[MAX_RECENT][128];
static int recent_count;

typedef struct Row {
    bool    app, dir, action, pinned, hidden;
    wchar_t name[128];
    wchar_t path[300], artwork[MAX_PATH];
} Row;

static struct {
    bool     open, show_hidden, context_pending;
    POINT    context_at;
    Row      context_row;
    Popup   *p;
    wchar_t  query[128];
    wchar_t  asked[128];
    Row      rows[MAX_APPS + MAX_FILES];
    int      nrows, napps;
    int      sel, mode;
    bool     files_current;
    float    hover_y;
    int      max_rows;
} S;

static Rgba col4(float r, float g, float b, float a) { Rgba c = { r, g, b, a }; return c; }


static void remember_search(const wchar_t *query)
{
    if (!*query) return;
    int i = 0;
    for (; i < recent_count; i++) if (!_wcsicmp(recent[i], query)) break;
    if (i == MAX_RECENT) i--;
    if (recent_count < MAX_RECENT && i == recent_count) recent_count++;
    memmove(recent + 1, recent, (size_t)i * sizeof recent[0]);
    wcscpy(recent[0], query);
}

static bool match_action(const wchar_t *name, const wchar_t *query)
{
    if (!*query) return true;
    size_t n = wcslen(query);
    for (; *name; name++) if (!_wcsnicmp(name, query, n)) return true;
    return false;
}

static void refresh_rows(void)
{
    S.nrows = 0;
    AppHit apps[MAX_APPS];
    int na = S.mode == SP_MODE_FILES || S.mode == SP_MODE_ACTIONS ? 0 : launchpad_find(S.query, apps, MAX_APPS, S.show_hidden);
    for (int i = 0; i < na; i++) {
        Row *r = &S.rows[S.nrows++];
        memset(r, 0, sizeof *r);
        r->app = true;
        wcsncpy(r->name, apps[i].name, 127);
        wcscpy(r->path, apps[i].path);
        wcscpy(r->artwork, apps[i].artwork);
        r->pinned = apps[i].pinned;
        r->hidden = apps[i].hidden;
    }
    S.napps = S.nrows;
    static SearchHit hits[HIT_MAX];
    wchar_t for_q[128];
    bool files = S.query[0] && (S.mode == SP_MODE_ALL || S.mode == SP_MODE_FILES) && app.cfg.sr_enabled;
    int nh = files ? index_results(hits, HIT_MAX, for_q, 128) : 0;
    S.files_current = !files || !wcscmp(for_q, S.query);
    if (!S.files_current) nh = 0;
    int cap = S.max_rows > 0 ? S.max_rows : MAX_APPS + MAX_FILES;
    if (S.nrows > cap) S.nrows = S.napps = cap;
    for (int priority = 1; priority >= 0 && S.nrows < cap; --priority) for (int i = 0; i < nh && S.nrows < cap; i++) {
        int policy = launchpad_result_policy(hits[i].path);
        bool pinned = (policy & LP_RESULT_PIN) != 0, hidden = (policy & LP_RESULT_HIDE) != 0;
        if (pinned != priority || (hidden && !S.show_hidden)) continue;
        bool dup = false;
        for (int k = 0; k < S.napps; k++)
            if (!_wcsicmp(S.rows[k].path, hits[i].path)) dup = true;
        if (dup) continue;
        Row *r = &S.rows[S.nrows++];
        memset(r, 0, sizeof *r);
        r->dir = hits[i].dir;
        r->pinned = pinned;
        r->hidden = hidden;
        wcsncpy(r->name, hits[i].name, ARRAYSIZE(r->name) - 1);
        wcsncpy(r->path, hits[i].path, ARRAYSIZE(r->path) - 1);
    }
    if (S.mode == SP_MODE_ACTIONS) {
        static const struct { const wchar_t *name, *uri; } actions[] = {
            {L"Sound settings", L"ms-settings:sound"}, {L"Display settings", L"ms-settings:display"},
            {L"Network settings", L"ms-settings:network"}, {L"Bluetooth settings", L"ms-settings:bluetooth"},
            {L"Keyboard settings", L"ms-settings:keyboard"}, {L"Installed apps", L"ms-settings:appsfeatures"},
            {L"Date and time settings", L"ms-settings:dateandtime"}
        };
        for (int i = 0; i < (int)ARRAYSIZE(actions) && S.nrows < cap; i++) {
            if (!match_action(actions[i].name, S.query)) continue;
            Row *r = &S.rows[S.nrows++];
            memset(r, 0, sizeof *r);
            r->action = true;
            wcscpy(r->name, actions[i].name);
            wcscpy(r->path, actions[i].uri);
        }
    }
    if (S.sel >= S.nrows) S.sel = S.nrows - 1;
    if (S.sel < 0) S.sel = 0;
}

static const wchar_t *file_glyph(const Row *r)
{
    if (r->dir) return GL_FOLDER;
    const wchar_t *e = wcsrchr(r->name, L'.');
    if (!e) return GL_FILE;
    static const struct { const wchar_t *ext; const wchar_t *g; } map[] = {
        { L".png", GL_IMAGE }, { L".jpg", GL_IMAGE }, { L".jpeg", GL_IMAGE }, { L".gif", GL_IMAGE },
        { L".bmp", GL_IMAGE }, { L".webp", GL_IMAGE }, { L".heic", GL_IMAGE }, { L".svg", GL_IMAGE },
        { L".mp3", GL_MUSIC }, { L".flac", GL_MUSIC }, { L".wav", GL_MUSIC }, { L".m4a", GL_MUSIC }, { L".ogg", GL_MUSIC },
        { L".mp4", GL_VIDEO }, { L".mkv", GL_VIDEO }, { L".avi", GL_VIDEO }, { L".mov", GL_VIDEO }, { L".webm", GL_VIDEO },
        { L".pdf", GL_DOC }, { L".doc", GL_DOC }, { L".docx", GL_DOC }, { L".xls", GL_DOC }, { L".xlsx", GL_DOC },
        { L".ppt", GL_DOC }, { L".pptx", GL_DOC }, { L".txt", GL_DOC }, { L".md", GL_DOC }, { L".rtf", GL_DOC },
        { L".c", GL_CODE }, { L".h", GL_CODE }, { L".cpp", GL_CODE }, { L".py", GL_CODE }, { L".js", GL_CODE },
        { L".ts", GL_CODE }, { L".go", GL_CODE }, { L".rs", GL_CODE }, { L".json", GL_CODE }, { L".html", GL_CODE },
        { L".css", GL_CODE }, { L".java", GL_CODE }, { L".cs", GL_CODE }, { L".sh", GL_CODE }, { L".ps1", GL_CODE },
        { L".zip", GL_ARCHIVE }, { L".rar", GL_ARCHIVE }, { L".7z", GL_ARCHIVE }, { L".tar", GL_ARCHIVE }, { L".gz", GL_ARCHIVE },
        { L".exe", GL_APPWINDOW }, { L".lnk", GL_APPWINDOW }, { L".msi", GL_APPWINDOW },
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (!_wcsicmp(e, map[i].ext)) return map[i].g;
    return GL_FILE;
}

static bool has_shell_icon(const Row *r)
{
    if (r->app) return true;
    const wchar_t *e = wcsrchr(r->name, L'.');
    return e && (!_wcsicmp(e, L".exe") || !_wcsicmp(e, L".lnk"));
}


static bool open_row(const Row *r, bool reveal)
{
    if (reveal && !r->app && !r->action) {
        wchar_t args[ARRAYSIZE(r->path) + 16];
        swprintf(args, ARRAYSIZE(args), L"/select,\"%ls\"", r->path);
        return (INT_PTR)ShellExecuteW(NULL, L"open", L"explorer.exe", args, NULL, SW_SHOWNORMAL) > 32;
    }
    SHELLEXECUTEINFOW sei;
    memset(&sei, 0, sizeof sei);
    sei.cbSize = sizeof sei;
    sei.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_ASYNCOK;
    sei.lpVerb = r->dir ? L"explore" : NULL;
    sei.lpFile = r->path;
    sei.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&sei)) return true;
    trace("spotlight: could not open item (%lu)", GetLastError());
    return false;
}

static void paste(void)
{
    if (!OpenClipboard(NULL)) return;
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    const wchar_t *t = h ? GlobalLock(h) : NULL;
    if (t) {
        size_t n = wcslen(S.query);
        for (; *t && n < 127; t++)
            if (*t >= 32) S.query[n++] = *t;
        S.query[n] = 0;
        GlobalUnlock(h);
    }
    CloseClipboard();
}


static void result_option(Popup *p, const Row *r, int option)
{
    if (r->action || !launchpad_result_option(r->path, option)) {
        if (!r->action) MessageBoxW(p->hwnd, L"Search could not save the result option.", L"Search", MB_OK | MB_ICONERROR);
        return;
    }
    S.sel = 0;
    p->dirty = true;
}

static void result_menu(Popup *p)
{
    S.context_pending = false;
    HMENU m = CreatePopupMenu();
    if (!m) return;
    Row *r = &S.context_row;
    AppendMenuW(m, MF_STRING, 1, L"Open");
    AppendMenuW(m, MF_STRING, 2, r->pinned ? L"Unpin result" : L"Pin result");
    AppendMenuW(m, MF_STRING, 3, r->hidden ? L"Restore to Search" : L"Hide from Search");
    POINT pt = S.context_at;
    RECT anchor = {pt.x, pt.y, pt.x + 1, pt.y + 1};
    int choice = menu_track_child(m, p, anchor);
    DestroyMenu(m);
    if (choice == 1 && open_row(r, false)) { remember_search(S.query); p->done = true; }
    else if (choice == 2) result_option(p, r, LP_RESULT_PIN);
    else if (choice == 3) result_option(p, r, LP_RESULT_HIDE);
    p->dirty = true;
}

static void draw(Popup *p, Ui *u)
{
    Canvas *c = u->c;
    float s = u->s, ox = p->ox, oy = p->oy, W = p->w;

    bool enter = false, reveal = false;
    int previous_mode = S.mode;
    bool ctrl = u->key_control || (GetKeyState(VK_CONTROL) & 0x8000) != 0;
    if (ctrl && u->key >= '0' && u->key <= '3') S.mode = u->key - '0';
    if (S.mode != previous_mode) trace("spotlight: browse mode=%d", S.mode);
    if (ctrl && u->key == 'R' && recent_count) {
        int index = 0;
        for (; index < recent_count; index++) if (!wcscmp(recent[index], S.query)) break;
        wcscpy(S.query, recent[index < recent_count ? (index + 1) % recent_count : 0]);
    }
    for (int i = 0; i < u->nchars; i++) {
        wchar_t ch = u->chars[i];
        size_t n = wcslen(S.query);
        if (ch == 8) { if (n) S.query[n - 1] = 0; }
        else if (ch == 127) {
            while (n && S.query[n - 1] == L' ') S.query[--n] = 0;
            while (n && S.query[n - 1] != L' ') S.query[--n] = 0;
        }
        else if (ch == 13 || ch == 10) { enter = true; reveal = ctrl; }
        else if (ch == 22) paste();
        else if (ch == 1) S.query[0] = 0;
        else if (ch >= 32 && n < 127) { S.query[n] = ch; S.query[n + 1] = 0; }
    }
    u->nchars = 0;
    if (wcscmp(S.query, S.asked) || previous_mode != S.mode) {
        wcscpy(S.asked, S.query);
        S.sel = 0;
        if (S.query[0] && app.cfg.sr_enabled && (S.mode == SP_MODE_ALL || S.mode == SP_MODE_FILES)) index_query(S.query);
    }
    bool empty = !S.query[0] && S.mode != SP_MODE_ACTIONS;
    refresh_rows();
    if (ctrl && u->key == 'P' && S.nrows) result_option(p, &S.rows[S.sel], LP_RESULT_PIN);
    if (empty && !S.nrows && u->key == VK_UP && recent_count) { wcscpy(S.query, recent[0]); u->again = true; }
    if (u->key == VK_DOWN && S.nrows) S.sel = (S.sel + 1) % S.nrows;
    if (u->key == VK_UP && S.nrows) S.sel = (S.sel + S.nrows - 1) % S.nrows;

    float fy = oy, fh = FIELD_DIP * s;
    ui_draw_glyph(c, GL_SEARCH, ox + 30.f * s, fy + fh * 0.5f, (int)lroundf(21.f * s), u->th.text2);
    float tx = ox + 54.f * s, avail = (W - 54.f - (S.query[0] ? 54.f : 22.f)) * s;
    if (S.query[0] && ui_row(u, 690, ox + (W - 42.f)*s, fy + 14.f*s, 30.f*s, 30.f*s,
                            NULL, L"×", NULL, false, true, false)) {
        S.query[0] = 0;
        S.sel = 0;
        u->again = true;
    }
    int px = (int)lroundf(22.f * s);
    float tw = 0.f;
    if (S.query[0]) {
        const wchar_t *t = S.query;
        if (ui_text_w(t, px, FW_NORMAL) > avail) {
            int lo = 0, hi = (int)wcslen(t);
            while (lo < hi) {
                int mid = (lo + hi) / 2;
                if (ui_text_w(t + mid, px, FW_NORMAL) > avail) lo = mid + 1; else hi = mid;
            }
            t += lo;
        }
        tw = ui_draw_text(c, t, tx, fy + fh * 0.5f, px, FW_NORMAL, u->th.text, UI_LEFT, avail);
    } else {
        ui_draw_text(c, L"Search Dock", tx, fy + fh * 0.5f, px, FW_NORMAL, u->th.text2, UI_LEFT, avail);
    }
    if ((GetTickCount() / 530u) % 2u == 0u)
        canvas_fill_rect(c, tx + tw + 1.5f * s, fy + fh * 0.5f - 12.f * s, fmaxf(1.f, 1.5f * s), 24.f * s, u->th.accent);

    float y = FIELD_DIP;
    ui_separator(u, ox, oy + y * s, W * s);
    static const wchar_t *const modes[] = {L"All", L"Apps", L"Files", L"Actions"};
    float chip = (W - 16.f) * 0.25f;
    int mode_px = (int)lroundf(13.f * s);
    bool shortcuts = (chip - 58.f) * s >= ui_text_w(L"Actions", mode_px, FW_NORMAL) +
                                          ui_text_w(L"Ctrl+3", mode_px, FW_NORMAL);
    for (int i = 0; i < (int)ARRAYSIZE(modes); i++) {
        wchar_t key[16]; swprintf(key, ARRAYSIZE(key), L"Ctrl+%d", i);
        if (ui_row(u, 701+i, ox + (10.f + chip*i)*s, oy + (y+4.f)*s, (chip-4.f)*s, 28.f*s,
                   NULL, modes[i], shortcuts ? key : NULL, false, true, i == S.mode)) {
            S.mode = i;
            S.sel = 0;
            if (S.query[0] && app.cfg.sr_enabled && (i == SP_MODE_ALL || i == SP_MODE_FILES)) index_query(S.query);
            u->again = true;
        }
    }
    y += 38.f;
    if (empty) {
        if (ui_row(u, 710, ox + (W-146.f)*s, oy + y*s, 136.f*s, 24.f*s, NULL,
                   S.show_hidden ? L"Hide removed" : L"Show removed", NULL, false, true, S.show_hidden)) {
            S.show_hidden = !S.show_hidden;
            S.sel = 0;
            u->again = true;
        }
        if (recent_count) {
            ui_draw_text(c, L"Recent searches", ox + 18.f*s, oy + (y+12.f)*s, (int)lroundf(12.f*s),
                         FW_SEMIBOLD, u->th.text2, UI_LEFT, 0);
            if (ui_row(u, 711, ox + (W-212.f)*s, oy + y*s, 64.f*s, 24.f*s, NULL, L"Clear",
                       NULL, false, true, false)) {
                SecureZeroMemory(recent, sizeof recent);
                recent_count = 0;
                u->again = true;
            }
        }
        y += 24.f;
        int history_limit = S.max_rows - S.nrows;
        if (history_limit < 0) history_limit = 0;
        for (int i = 0; i < recent_count && i < history_limit; i++) {
            if (ui_row(u, 720+i, ox+10.f*s, oy+y*s, (W-58.f)*s, 28.f*s, GL_SEARCH,
                       recent[i], NULL, false, true, false)) {
                wcscpy(S.query, recent[i]);
                u->again = true;
            }
            if (ui_row(u, 730+i, ox+(W-46.f)*s, oy+y*s, 34.f*s, 28.f*s, NULL, L"×", NULL, false, true, false)) {
                memmove(recent+i, recent+i+1, (size_t)(recent_count-i-1) * sizeof recent[0]);
                SecureZeroMemory(recent[--recent_count], sizeof recent[0]);
                u->again = true;
                break;
            }
            y += 28.f;
        }
        if (!S.nrows) {
            ui_draw_text(c, L"Type to search   •   ↑ Recent searches   •   Esc Close",
                         ox + 18.f*s, oy + (y+15.f)*s, (int)lroundf(11.f*s), FW_NORMAL, u->th.text2,
                         UI_LEFT, (W-36.f)*s);
            p->h = y + 30.f;
            return;
        }
    }
    ui_separator(u, ox, oy + y * s, W * s);
    y += 6.f;

    bool moved = fabsf(u->my - S.hover_y) > 0.5f;
    S.hover_y = u->my;
    int budget = 24;
    for (int i = 0; i < S.nrows; i++) {
        const Row *r = &S.rows[i];
        if (i == 0 || (i == S.napps && S.napps)) {
            const wchar_t *head = r->action ? L"Actions" : r->app ? (empty ? L"Pinned & frequently used" : L"Applications") : L"Files and Folders";
            ui_draw_text(c, head, ox + 18.f * s, oy + (y + 12.f) * s, (int)lroundf(11.f * s), FW_SEMIBOLD, u->th.text2, UI_LEFT, 0.f);
            y += 22.f;
        }
        float rx = ox + 8.f * s, ry = oy + y * s, rw = (W - 16.f) * s, rh = ROW_DIP * s;
        bool inside = ui_inside(u, rx, ry, rw, rh);
        if (inside && moved) S.sel = i;
        bool sel = i == S.sel;
        if (sel) canvas_rrect(c, rx, ry, rw, rh, 8.f * s, u->th.accent, u->th.accent, 0.f);
        Rgba t1 = sel ? u->th.on_accent : u->th.text;
        Rgba t2 = sel ? col4(t1.r, t1.g, t1.b, 0.75f) : u->th.text2;
        float isz = 28.f * s, icx = rx + 12.f * s + isz * 0.5f, icy = ry + rh * 0.5f;
        const Image *im = NULL;
        if (has_shell_icon(r)) {
            im = launchpad_icon(r->artwork[0] ? r->artwork : r->path, isz, &budget, NULL);
        }
        if (im) canvas_image(c, im, icx - isz * 0.5f, icy - isz * 0.5f, isz, 1.f, 1.f);
        else ui_draw_glyph(c, r->action ? GL_SETTINGS : r->app ? GL_APPWINDOW : file_glyph(r), icx, icy, (int)lroundf(20.f * s), sel ? t1 : u->th.accent);
        float nx = rx + 12.f * s + isz + 12.f * s;
        float nw = ui_draw_text(c, r->name, nx, icy, (int)lroundf(13.5f * s), FW_MEDIUM, t1, UI_LEFT, rw * 0.5f);
        wchar_t where[MAX_PATH];
        if (r->hidden) wcscpy(where, L"Removed from Search");
        else if (r->pinned) wcscpy(where, L"Pinned");
        else if (r->action) wcscpy(where, L"Windows Settings");
        else if (r->app) wcscpy(where, L"Application");
        else {
            wcsncpy(where, r->path, MAX_PATH - 1);
            where[MAX_PATH - 1] = 0;
            wchar_t *slash = wcsrchr(where, L'\\');
            if (slash) *slash = 0;
        }
        float room = rx + rw - 12.f * s - (nx + nw + 18.f * s);
        if (room > 40.f * s) {
            int wpx = (int)lroundf(11.5f * s);
            const wchar_t *t = where;
            if (ui_text_w(t, wpx, FW_NORMAL) > room) {
                static wchar_t cut[MAX_PATH + 2];
                int lo = 0, hi = (int)wcslen(where);
                while (lo < hi) {
                    int mid = (lo + hi) / 2;
                    swprintf(cut, MAX_PATH + 2, L"\x2026%ls", where + mid);
                    if (ui_text_w(cut, wpx, FW_NORMAL) > room) lo = mid + 1; else hi = mid;
                }
                swprintf(cut, MAX_PATH + 2, L"\x2026%ls", where + lo);
                t = cut;
            }
            ui_draw_text(c, t, rx + rw - 12.f * s, icy, wpx, FW_NORMAL, t2, UI_RIGHT, room);
        }
        if (inside && u->context_click && !r->action) {
            S.context_row = *r;
            S.context_at = (POINT){(LONG)u->mx, (LONG)u->my};
            ClientToScreen(p->hwnd, &S.context_at);
            S.context_pending = u->again = true;
        }
        if (inside && u->released && !u->consumed) {
            u->consumed = true;
            if (open_row(r, ctrl)) { remember_search(S.query); p->done = true; }
        }
        y += ROW_DIP;
    }

    bool scanning = false;
    int count = index_count(&scanning);
    wchar_t status[160];
    if (!app.cfg.sr_enabled) wcscpy(status, L"File search is off in Settings \x2192 Search");
    else if (scanning && !count) wcscpy(status, L"Indexing your files\x2026");
    else {
        wchar_t num[32];
        int len = swprintf(num, 32, L"%d", count), k = 0;
        wchar_t grouped[40];
        for (int i = 0; i < len; i++) {
            grouped[k++] = num[i];
            if ((len - i - 1) % 3 == 0 && i < len - 1) grouped[k++] = L',';
        }
        grouped[k] = 0;
        swprintf(status, 160, L"%ls%ls items indexed", scanning ? L"Updating \x00B7 " : L"", grouped);
    }
    if (!S.nrows) {
        ui_draw_text(c, S.files_current ? L"No Results" : L"Searching\x2026", ox + W * 0.5f * s, oy + (y + 22.f) * s,
                     (int)lroundf(14.f * s), FW_MEDIUM, u->th.text2, UI_CENTER, 0.f);
        y += 44.f;
    }
    y += 4.f;
    ui_separator(u, ox, oy + y * s, W * s);
    ui_draw_text(c, status, ox + 18.f * s, oy + (y + 15.f) * s, (int)lroundf(11.f * s), FW_NORMAL, u->th.text3, UI_LEFT, 0.f);
    ui_draw_text(c, L"\x21A9 Open   \x2303\x21A9 Show in Explorer", ox + (W - 18.f) * s, oy + (y + 15.f) * s,
                 (int)lroundf(11.f * s), FW_NORMAL, u->th.text3, UI_RIGHT, 0.f);
    y += 30.f;
    p->h = y;

    if (enter && S.nrows) {
        if (open_row(&S.rows[S.sel], reveal)) { remember_search(S.query); p->done = true; }
    }
}


bool spotlight_open(void) { return S.open; }

void spotlight_toggle(void)
{
    if (S.open) {
        if (S.p) S.p->done = true;
        popup_invalidate();
        return;
    }
    S.open = true;
    S.show_hidden = S.context_pending = false;
    static ULONGLONG last_refresh;
    ULONGLONG now = GetTickCount64();
    if (!last_refresh || now - last_refresh >= 15000) {
        launchpad_refresh();
        last_refresh = now;
    }
    memset(S.query, 0, sizeof S.query);
    memset(S.asked, 0, sizeof S.asked);
    S.nrows = S.napps = S.sel = 0;
    S.mode = SP_MODE_ALL;
    S.hover_y = -1e9f;
    POINT pt;
    GetCursorPos(&pt);
    HMONITOR hm = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    GetMonitorInfoW(hm, &mi);
    float s = (float)win_dpi(NULL) / 96.f;
    float width = fminf(W_DIP, (float)(mi.rcWork.right - mi.rcWork.left) / s - 84.f);
    if (width < 240.f) width = 240.f;
    int bw = (int)lroundf(width * s);
    int cx = (mi.rcMonitor.left + mi.rcMonitor.right) / 2;
    int top = mi.rcMonitor.top + (mi.rcMonitor.bottom - mi.rcMonitor.top) * 22 / 100;
    float room = (float)(mi.rcWork.bottom - top) / s - FIELD_DIP - 38.f - 6.f - 44.f - 40.f - 16.f;
    S.max_rows = (int)(room / ROW_DIP);
    if (S.max_rows > MAX_APPS + MAX_FILES) S.max_rows = MAX_APPS + MAX_FILES;
    if (S.max_rows < 3) S.max_rows = 3;
    Popup p;
    memset(&p, 0, sizeof p);
    p.draw = draw;
    p.first_glass = p.separate_context_click = true;
    p.place = POP_BELOW;
    p.anchor.left = cx - bw / 2;
    p.anchor.right = p.anchor.left + 1;
    p.anchor.bottom = top - (int)lroundf(5.f * s);
    p.anchor.top = p.anchor.bottom - 1;
    p.w = width;
    int shown = recent_count < S.max_rows ? recent_count : S.max_rows;
    p.h = FIELD_DIP + 38.f + 30.f + (shown ? 24.f + 28.f*(float)shown : 0.f);
    p.radius = 18.f;
    p.tick_ms = 530;
    S.p = &p;
    if (popup_open(&p)) {
        while (popup_step(&p))
            if (S.context_pending) result_menu(&p);
        popup_close(&p);
    }
    S.p = NULL;
    S.open = false;
    app_wake();
}
