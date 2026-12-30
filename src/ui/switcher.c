#include "switcher.h"
#include "switcher_model.h"
#include "popup.h"
#include "app/app.h"
#include "app/keys.h"
#include "dock/dock.h"
#include "dock/preview.h"
#include "render/thumbnail.h"
#include "settings/settings.h"
#include "shell/shell.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define SWITCHER_PAD 18.f
#define SWITCHER_FOOTER 48.f
#define SWITCHER_MIN_WIDTH 440.f

typedef struct Entry {
    SwitchWindow window;
    wchar_t      app[128];
    IconMips     icon;
    HTHUMBNAIL   thumb;
} Entry;

typedef struct Switcher {
    Entry   entry[SWITCHER_CAP];
    int     count;
    int     view[SWITCHER_CAP];
    int     nview, selected, first_row, columns, rows;
    wchar_t query[SWITCHER_QUERY];
    bool    filtering, visible, ending, pointer_seen, pointer_moved;
    float   pointer_x, pointer_y, room_w, room_h;
    HWND    restore;
    HMONITOR monitor;
    Popup   popup;
} Switcher;

static Switcher *S;
static UINT_PTR g_timer;
static uintptr_t g_recent[SWITCHER_RECENT];
static int g_nrecent;

static void note_window(HWND window)
{
    if (window) switcher_note(g_recent, &g_nrecent, SWITCHER_RECENT, (uintptr_t)GetAncestor(window, GA_ROOTOWNER));
}

void switcher_note_foreground(HWND window) { note_window(window); }

static Entry *selected_entry(void)
{
    return S->nview ? &S->entry[S->view[S->selected]] : NULL;
}

static HWND selected_window(void)
{
    Entry *entry = selected_entry();
    return entry ? entry->window.hwnd : NULL;
}

static void refilter(void)
{
    S->nview = 0;
    for (int i = 0; i < S->count; i++)
        if (switcher_matches(S->entry[i].app, S->entry[i].window.title, S->query)) S->view[S->nview++] = i;
    if (S->selected >= S->nview) S->selected = S->nview ? S->nview - 1 : 0;
}

static void drop_thumbnail(Entry *entry)
{
    if (entry->thumb) DwmUnregisterThumbnail(entry->thumb);
    entry->thumb = NULL;
}

static void release_thumbnails(void)
{
    for (int i = 0; i < S->count; i++) drop_thumbnail(&S->entry[i]);
}

static void dispose(void)
{
    for (int i = 0; i < S->count; i++) icon_free(&S->entry[i].icon);
    free(S);
    S = NULL;
    app_schedule_idle_release();
}

static void activate(HWND window)
{
    if (!window || !IsWindow(window)) return;
    note_window(window);
    HWND popup = IsIconic(window) ? window : GetLastActivePopup(window);
    apps_activate(IsWindowVisible(popup) ? popup : window);
}

static void finish(HWND target)
{
    keys_switch_end();
    if (g_timer) {
        KillTimer(NULL, g_timer);
        g_timer = 0;
    }
    S->ending = true;
    release_thumbnails();
    activate(target);
    if (S->visible) {
        S->popup.done = true;
        popup_invalidate();
    } else dispose();
    app_wake();
}

static void cancel(void)
{
    HWND restore = S->restore;
    bool moved = restore && IsWindow(restore) && !IsIconic(restore) && GetForegroundWindow() != restore;
    finish(moved ? restore : NULL);
}

static void load_own_icon(Entry *entry)
{
    Item item = { .kind = ITEM_APP };
    if (entry->window.aumid[0]) swprintf(item.path, PATH_CAP, L"shell:AppsFolder\\%ls", entry->window.aumid);
    else wcsncpy(item.path, entry->window.exe, PATH_CAP - 1);
    if (item.path[0]) item_resolve(&item);
    if (!entry->app[0]) wcsncpy(entry->app, item.label[0] ? item.label : entry->window.title, ARRAYSIZE(entry->app) - 1);
    int size = (int)lroundf(64.f * S->popup.s);
    if (!item.path[0] || !icon_load(item.path, size, &entry->icon)) icon_from_window(entry->window.hwnd, &entry->icon);
}

static const IconMips *entry_icon(Entry *entry)
{
    const wchar_t *label = NULL;
    const IconMips *shared = dock_window_art(entry->window.hwnd, &label);
    if (shared) {
        if (!entry->app[0]) wcsncpy(entry->app, label, ARRAYSIZE(entry->app) - 1);
        return shared;
    }
    if (!entry->icon.levels) load_own_icon(entry);
    return &entry->icon;
}

static void draw_icon(Canvas *c, Entry *entry, float cx, float cy, float size)
{
    const Image *image = icon_pick(entry_icon(entry), size);
    if (image) canvas_image(c, image, cx - size * 0.5f, cy - size * 0.5f, size, 1.f, 1.f);
}

static void cell_size(float *w, float *h)
{
    bool previews = app.cfg.alt_tab_previews;
    *w = previews ? 220.f : 96.f;
    *h = previews ? 176.f : 96.f;
}

static void arrange(Popup *p)
{
    float w, h;
    cell_size(&w, &h);
    S->columns = switcher_columns(S->count, w, S->room_w - 2.f * SWITCHER_PAD);
    int rows = (S->count + S->columns - 1) / S->columns;
    int fit = (int)((S->room_h - 2.f * SWITCHER_PAD - SWITCHER_FOOTER) / h);
    if (fit < 1) fit = 1;
    S->rows = rows < fit ? rows : fit;
    p->w = fmaxf((float)S->columns * w + 2.f * SWITCHER_PAD, fminf(SWITCHER_MIN_WIDTH, S->room_w));
    p->h = (float)S->rows * h + 2.f * SWITCHER_PAD + SWITCHER_FOOTER;
    int row = S->selected / S->columns;
    if (row < S->first_row) S->first_row = row;
    if (row >= S->first_row + S->rows) S->first_row = row - S->rows + 1;
    int last = (S->nview + S->columns - 1) / S->columns - S->rows;
    if (S->first_row > last) S->first_row = last > 0 ? last : 0;
}

static void draw_preview_cell(Popup *p, Ui *u, Entry *entry, float x, float y, float w, float h)
{
    float s = u->s;
    RECT box = { (LONG)lroundf(x + 10.f * s), (LONG)lroundf(y + 10.f * s),
                 (LONG)lroundf(x + w - 10.f * s), (LONG)lroundf(y + h - 40.f * s) };
    if (!entry->thumb && FAILED(DwmRegisterThumbnail(p->hwnd, entry->window.hwnd, &entry->thumb))) entry->thumb = NULL;
    if (entry->thumb) thumbnail_place(entry->thumb, box, true);
    else draw_icon(u->c, entry, x + w * 0.5f, (float)(box.top + box.bottom) * 0.5f, 64.f * s);
    float line = y + h - 21.f * s;
    draw_icon(u->c, entry, x + 20.f * s, line, 20.f * s);
    ui_draw_text(u->c, entry->window.title[0] ? entry->window.title : entry->app, x + 36.f * s, line,
                 (int)lroundf(12.f * s), 400, u->th.text, UI_LEFT, w - 46.f * s);
}

static void draw_footer(Popup *p, Ui *u)
{
    float s = u->s, middle = p->ox + p->w * s * 0.5f, room = (p->w - 2.f * SWITCHER_PAD) * s;
    float top = p->oy + (p->h - SWITCHER_PAD - SWITCHER_FOOTER) * s;
    Entry *entry = selected_entry();
    wchar_t text[320];
    if (!entry) wcscpy(text, L"No matching windows");
    else if (!entry->window.title[0] || !_wcsicmp(entry->app, entry->window.title))
        swprintf(text, ARRAYSIZE(text), L"%ls", entry->app);
    else swprintf(text, ARRAYSIZE(text), L"%ls \x2014 %ls", entry->app, entry->window.title);
    ui_draw_text(u->c, text, middle, top + 18.f * s, (int)lroundf(14.f * s), 600, u->th.text, UI_CENTER, room);
    if (S->filtering) {
        swprintf(text, ARRAYSIZE(text), L"Search: %ls", S->query);
        ui_draw_text(u->c, text, middle, top + 40.f * s, (int)lroundf(12.f * s), 400, u->th.text2, UI_CENTER, room);
    } else
        ui_draw_text(u->c, L"1\x2013" L"9 jump  \x00B7  Q close  \x00B7  M minimize  \x00B7  H hide app  \x00B7  Space search",
                     middle, top + 40.f * s, (int)lroundf(11.f * s), 400, u->th.text3, UI_CENTER, room);
}

static void draw(Popup *p, Ui *u)
{
    if (S->ending) return;
    for (int i = 0; i < S->count; i++) entry_icon(&S->entry[i]);
    arrange(p);
    u->steady = HOVER_NOWHERE;
    if (u->mx > -1e5f) {
        if (!S->pointer_seen) {
            S->pointer_seen = true;
            S->pointer_x = u->mx;
            S->pointer_y = u->my;
        } else if (u->mx != S->pointer_x || u->my != S->pointer_y) S->pointer_moved = true;
    }
    float cw, ch;
    cell_size(&cw, &ch);
    float s = u->s;
    cw *= s;
    ch *= s;
    float left = p->ox + (p->w * s - (float)S->columns * cw) * 0.5f, top = p->oy + SWITCHER_PAD * s;
    int over = -1;
    float column = floorf((u->mx - left) / cw), row = floorf((u->my - top) / ch);
    if (column >= 0.f && column < (float)S->columns && row >= 0.f && row < (float)S->rows) {
        int index = ((int)row + S->first_row) * S->columns + (int)column;
        if (index < S->nview) over = index;
    }
    if (over >= 0 && S->pointer_moved) S->selected = over;
    if (over >= 0 && u->released) {
        S->selected = over;
        finish(selected_window());
        return;
    }
    bool shown[SWITCHER_CAP] = {false};
    for (int i = S->first_row * S->columns; i < S->nview && i < (S->first_row + S->rows) * S->columns; i++) {
        Entry *entry = &S->entry[S->view[i]];
        shown[S->view[i]] = true;
        float x = left + (float)(i % S->columns) * cw, y = top + (float)(i / S->columns - S->first_row) * ch;
        if (i == S->selected)
            canvas_rrect(u->c, x + 3.f * s, y + 3.f * s, cw - 6.f * s, ch - 6.f * s, 16.f * s,
                         u->th.pressed, u->th.sep, 1.f);
        if (app.cfg.alt_tab_previews) draw_preview_cell(p, u, entry, x, y, cw, ch);
        else draw_icon(u->c, entry, x + cw * 0.5f, y + ch * 0.5f, 64.f * s);
        if (!S->filtering && i < 9) {
            wchar_t digit[2] = { (wchar_t)(L'1' + i), 0 };
            ui_draw_text(u->c, digit, x + 12.f * s, y + 14.f * s, (int)lroundf(11.f * s), 400,
                         u->th.text3, UI_LEFT, 0.f);
        }
    }
    for (int i = 0; i < S->count; i++)
        if (!shown[i]) drop_thumbnail(&S->entry[i]);
    draw_footer(p, u);
}

static bool watch(Popup *p, Ui *u)
{
    (void)u;
    if (S->ending) return true;
    if (!(GetAsyncKeyState(VK_MENU) & 0x8000)) finish(selected_window());
    else if ((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON)) & 0x8000) {
        POINT at;
        GetCursorPos(&at);
        LONG x = p->shown_at.x + (LONG)p->ox, y = p->shown_at.y + (LONG)p->oy;
        RECT body = { x, y, x + (LONG)(p->w * p->s), y + (LONG)(p->h * p->s) };
        if (!PtInRect(&body, at)) finish(NULL);
    }
    return true;
}

static void show(void)
{
    preview_hide();
    MONITORINFO mi = { .cbSize = sizeof mi };
    GetMonitorInfoW(S->monitor, &mi);
    Popup *p = &S->popup;
    p->draw = draw;
    p->tick_draw = watch;
    p->tick_ms = 50;
    p->tick_rect = (RECT){ 0, 0, 1, 1 };
    p->place = POP_CENTER;
    p->anchor = mi.rcWork;
    p->radius = 26.f;
    p->first_glass = p->no_activate = p->instant = p->separate_context_click = true;
    p->s = (float)win_dpi(NULL) / 96.f;
    S->room_w = (float)(mi.rcWork.right - mi.rcWork.left) / p->s - 96.f;
    S->room_h = (float)(mi.rcWork.bottom - mi.rcWork.top) / p->s - 96.f;
    for (int i = 0; i < S->count; i++) entry_icon(&S->entry[i]);
    refilter();
    arrange(p);
    S->visible = true;
    popup_run(p);
    if (!S->ending) {
        keys_switch_end();
        release_thumbnails();
    }
    dispose();
}

static void CALLBACK on_delay(HWND window, UINT message, UINT_PTR id, DWORD time)
{
    (void)window; (void)message; (void)time;
    if (!S || id != g_timer) {
        KillTimer(NULL, id);
        return;
    }
    if (popup_any_open()) return;
    KillTimer(NULL, g_timer);
    g_timer = 0;
    if (!(GetAsyncKeyState(VK_MENU) & 0x8000)) finish(selected_window());
    else show();
}

static void arm(UINT delay)
{
    if (g_timer) KillTimer(NULL, g_timer);
    g_timer = SetTimer(NULL, 0, delay < USER_TIMER_MINIMUM ? USER_TIMER_MINIMUM : delay, on_delay);
}

static void start(int direction)
{
    S = calloc(1, sizeof *S);
    SwitchWindow *found = S ? calloc(SWITCHER_CAP, sizeof *found) : NULL;
    if (!found) {
        free(S);
        S = NULL;
        keys_switch_end();
        return;
    }
    POINT at;
    GetCursorPos(&at);
    S->monitor = MonitorFromPoint(at, MONITOR_DEFAULTTONEAREST);
    S->restore = GetForegroundWindow();
    HWND front = S->restore ? GetAncestor(S->restore, GA_ROOTOWNER) : NULL;
    note_window(front);
    int n = apps_switch_windows(found, SWITCHER_CAP, app.cfg.alt_tab_scope ? S->monitor : NULL, settings_hwnd());
    uintptr_t stacked[SWITCHER_CAP];
    int order[SWITCHER_CAP];
    for (int i = 0; i < n; i++) stacked[i] = (uintptr_t)found[i].hwnd;
    S->count = switcher_order(stacked, n, g_recent, g_nrecent, order, SWITCHER_CAP);
    for (int i = 0; i < S->count; i++) S->entry[i].window = found[order[i]];
    free(found);
    if (!S->count) {
        finish(NULL);
        return;
    }
    refilter();
    S->selected = switcher_start(S->count, S->entry[0].window.hwnd == front, direction);
    if (popup_any_open()) popup_cancel_all();
    arm((UINT)app.cfg.alt_tab_delay);
}

static void close_entry(void)
{
    if (!S->nview) return;
    int index = S->view[S->selected];
    Entry *entry = &S->entry[index];
    PostMessageW(entry->window.hwnd, WM_CLOSE, 0, 0);
    drop_thumbnail(entry);
    icon_free(&entry->icon);
    memmove(entry, entry + 1, (size_t)(S->count - index - 1) * sizeof *entry);
    S->count--;
    if (!S->count) finish(NULL);
    else refilter();
}

static void minimize_app(void)
{
    Entry *chosen = selected_entry();
    if (!chosen) return;
    for (int i = 0; i < S->count; i++) {
        const SwitchWindow *window = &S->entry[i].window;
        bool same = chosen->window.aumid[0] ? !_wcsicmp(window->aumid, chosen->window.aumid)
                                            : chosen->window.exe[0] && !_wcsicmp(window->exe, chosen->window.exe);
        if (same || window->hwnd == chosen->window.hwnd) apps_minimize(window->hwnd);
    }
}

static int jump_index(DWORD key)
{
    if (key >= '1' && key <= '9') return (int)(key - '1');
    if (key >= VK_NUMPAD1 && key <= VK_NUMPAD9) return (int)(key - VK_NUMPAD1);
    return -1;
}

static void type_query(wchar_t typed)
{
    size_t length = wcslen(S->query);
    if (!typed || length + 1 >= ARRAYSIZE(S->query)) return;
    S->filtering = true;
    S->query[length] = typed;
    S->query[length + 1] = 0;
    S->selected = 0;
    refilter();
}

static void command_key(DWORD key, wchar_t typed)
{
    if (!S->filtering) {
        int jump = jump_index(key);
        if (jump >= 0) {
            if (jump >= S->nview) return;
            S->selected = jump;
            finish(selected_window());
            return;
        }
        if (key == 'Q') { close_entry(); return; }
        if (key == 'M') {
            if (selected_window()) apps_minimize(selected_window());
            return;
        }
        if (key == 'H') { minimize_app(); return; }
        if (key == VK_SPACE || key == VK_OEM_2) {
            S->filtering = true;
            return;
        }
    }
    type_query(typed);
}

void switcher_key(DWORD key, wchar_t typed)
{
    if (!S) {
        if (key == VK_TAB) start(typed ? -1 : 1);
        return;
    }
    if (S->ending) return;
    if (key == VK_MENU) {
        finish(selected_window());
        return;
    }
    if (key == VK_ESCAPE) {
        cancel();
        return;
    }
    if (!S->visible) arm(0);
    int columns = S->columns > 0 ? S->columns : 1;
    size_t length = wcslen(S->query);
    switch (key) {
    case VK_TAB:    S->selected = switcher_step(S->selected, typed ? -1 : 1, S->nview); break;
    case VK_RIGHT:  S->selected = switcher_step(S->selected, 1, S->nview); break;
    case VK_LEFT:   S->selected = switcher_step(S->selected, -1, S->nview); break;
    case VK_DOWN:   if (S->selected + columns < S->nview) S->selected += columns; break;
    case VK_UP:     if (S->selected >= columns) S->selected -= columns; break;
    case VK_RETURN: finish(selected_window()); return;
    case VK_DELETE: close_entry(); break;
    case VK_BACK:
        if (length) S->query[length - 1] = 0;
        else S->filtering = false;
        S->selected = 0;
        refilter();
        break;
    default:        command_key(key, typed); break;
    }
    if (S && !S->ending) popup_invalidate();
}
