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

#define SWITCHER_PAD 16.f
#define SWITCHER_FOOTER 48.f
#define SWITCHER_MIN_WIDTH 440.f
#define SWITCHER_TILE_PAD 10.f
#define SWITCHER_TILE_HEADER 30.f
#define SWITCHER_TILE_MIN 150.f
#define SWITCHER_TILE_MAX 300.f
#define SWITCHER_ICON_CELL 96.f
#define SWITCHER_ICON_LEAST 48.f
#define SWITCHER_SETTLE_MS 400u

typedef struct Entry {
    SwitchWindow window;
    wchar_t      app[128];
    int          leader, windows;
    IconMips     icon;
    HTHUMBNAIL   thumb;
    float        aspect;
    SwitcherPlacement placed;
    ULONGLONG    settle;
    bool         live, icon_tried;
} Entry;

typedef struct Switcher {
    Entry   entry[SWITCHER_CAP];
    int     count;
    int     view[SWITCHER_CAP];
    int     nview, selected, first_row, rows;
    SwitcherSlot slot[SWITCHER_CAP];
    float   widest, thumb_h, icon_cell;
    wchar_t query[SWITCHER_QUERY];
    bool    filtering, visible, ending, pointer_seen, pointer_moved;
    float   pointer_x, pointer_y, room_w, room_h;
    bool    apps, revealed, cycle, expose;
    SwitchWindow opened;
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

static bool same_app(const SwitchWindow *a, const SwitchWindow *b)
{
    return a->hwnd == b->hwnd || switcher_same_app(a->aumid, a->exe, b->aumid, b->exe);
}

static HWND selected_window(void)
{
    Entry *entry = selected_entry();
    if (!entry) return NULL;
    if (S->apps)
        for (int i = 0; i < S->count; i++) {
            HWND window = S->entry[i].window.hwnd;
            if (S->entry[i].leader == entry->leader && !IsIconic(window)) return window;
        }
    return entry->window.hwnd;
}

static bool shows_previews(void) { return (S->expose || app.cfg.alt_tab_previews) && !S->apps; }

static void group_windows(void)
{
    for (int i = 0; i < S->count; i++) {
        int leader = 0;
        while (leader < i && !same_app(&S->entry[leader].window, &S->entry[i].window)) leader++;
        S->entry[i].leader = leader;
        S->entry[i].windows = 0;
        S->entry[leader].windows++;
    }
}

static bool listed(int i)
{
    if (S->apps) return S->entry[i].leader == i;
    return !S->revealed || same_app(&S->opened, &S->entry[i].window);
}

static bool matches(int i)
{
    const wchar_t *name = S->entry[S->entry[i].leader].app;
    if (!S->apps) return switcher_matches(S->entry[i].app[0] ? S->entry[i].app : name, S->entry[i].window.title, S->query);
    for (int k = i; k < S->count; k++)
        if (S->entry[k].leader == i && switcher_matches(name, S->entry[k].window.title, S->query)) return true;
    return false;
}

static void refilter(void)
{
    S->nview = 0;
    for (int i = 0; i < S->count; i++)
        if (listed(i) && matches(i)) S->view[S->nview++] = i;
    if (S->selected >= S->nview) S->selected = S->nview ? S->nview - 1 : 0;
}

static void drop_thumbnail(Entry *entry)
{
    if (entry->thumb) DwmUnregisterThumbnail(entry->thumb);
    entry->thumb = NULL;
    entry->placed.placed = false;
    entry->settle = 0;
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

static const IconMips *entry_icon_maybe(Entry *entry, bool allow_load)
{
    const wchar_t *label = NULL;
    const IconMips *shared = dock_window_art(entry->window.hwnd, &label);
    if (shared) {
        if (!entry->app[0]) wcsncpy(entry->app, label, ARRAYSIZE(entry->app) - 1);
        return shared;
    }
    if (!entry->icon.levels && allow_load) load_own_icon(entry);
    return entry->icon.levels ? &entry->icon : NULL;
}

static float window_aspect(HWND window)
{
    RECT box = {0};
    WINDOWPLACEMENT placement = { .length = sizeof placement };
    if (!IsIconic(window)) box = apps_visible_bounds(window);
    else if (GetWindowPlacement(window, &placement)) box = placement.rcNormalPosition;
    LONG width = box.right - box.left, height = box.bottom - box.top;
    return width > 0 && height > 0 ? (float)width / (float)height : 1.6f;
}

static void load_icons_budgeted(int budget, bool *more)
{
    for (int i = 0; i < S->count; i++) {
        if (!listed(i)) continue;
        Entry *entry = &S->entry[i];
        if (entry->icon_tried || entry_icon_maybe(entry, false)) continue;
        if (budget > 0) {
            entry->icon_tried = true;
            entry_icon_maybe(entry, true);
            budget--;
        } else if (more) {
            *more = true;
        }
    }
}

static void draw_icon(Canvas *c, Entry *entry, float cx, float cy, float size)
{
    const IconMips *mips = entry_icon_maybe(entry, false);
    const Image *image = mips ? icon_pick(mips, size) : NULL;
    if (image) canvas_image(c, image, cx - size * 0.5f, cy - size * 0.5f, size, 1.f, 1.f);
}

static float tile_width(const Entry *entry)
{
    if (!shows_previews()) return S->icon_cell;
    return clampf(S->thumb_h * entry->aspect, SWITCHER_TILE_MIN, SWITCHER_TILE_MAX) + 2.f * SWITCHER_TILE_PAD;
}

static float tile_height(void)
{
    if (!shows_previews()) return S->icon_cell;
    return S->thumb_h + SWITCHER_TILE_HEADER + 2.f * SWITCHER_TILE_PAD;
}

static float footer_height(void)
{
    if (!shows_previews()) return SWITCHER_FOOTER;
    return S->filtering || !S->nview ? 28.f : 0.f;
}

static void arrange(Popup *p)
{
    static const float heights[] = { 164.f, 132.f, 104.f };
    float room = S->room_w - 2.f * SWITCHER_PAD, widest = 0.f;
    int total = 0, fit = 1, tiles = 0;
    for (int i = 0; i < S->count; i++) tiles += listed(i);
    S->icon_cell = S->apps ? switcher_icon_cell(room, tiles, SWITCHER_ICON_CELL, SWITCHER_ICON_LEAST) : SWITCHER_ICON_CELL;
    for (size_t k = 0; k < ARRAYSIZE(heights); k++) {
        S->thumb_h = heights[k];
        for (int i = 0, k = 0; i < S->count; i++)
            if (listed(i)) S->slot[k++].w = tile_width(&S->entry[i]);
        total = switcher_flow(S->slot, tiles, room, &widest);
        fit = (int)((S->room_h - 2.f * SWITCHER_PAD - footer_height()) / tile_height());
        if (fit < 1) fit = 1;
        if (total <= fit || !shows_previews()) break;
    }
    S->rows = total < fit ? total : fit;
    p->w = fmaxf(widest + 2.f * SWITCHER_PAD, fminf(SWITCHER_MIN_WIDTH, S->room_w));
    p->h = (float)S->rows * tile_height() + 2.f * SWITCHER_PAD + footer_height();
    for (int i = 0; i < S->nview; i++) S->slot[i].w = tile_width(&S->entry[S->view[i]]);
    int used = switcher_flow(S->slot, S->nview, room, &S->widest);
    int row = S->nview ? S->slot[S->selected].row : 0;
    if (row < S->first_row) S->first_row = row;
    if (row >= S->first_row + S->rows) S->first_row = row - S->rows + 1;
    if (S->first_row > used - S->rows) S->first_row = used > S->rows ? used - S->rows : 0;
}

static POINTFLOAT close_center(float x, float y, float w, float s)
{
    float pad = SWITCHER_TILE_PAD * s;
    return (POINTFLOAT){ x + w - pad - 10.f * s, y + pad + SWITCHER_TILE_HEADER * s * 0.5f - 3.f * s };
}

static void draw_close_button(Ui *u, float x, float y, float w)
{
    float s = u->s, radius = 11.f * s;
    POINTFLOAT at = close_center(x, y, w, s);
    bool hot = hypotf(u->mx - at.x, u->my - at.y) <= radius;
    Rgba fill = hot ? (Rgba){0.91f, 0.07f, 0.14f, 1.f} : u->th.tile_on;
    canvas_rrect(u->c, at.x - radius, at.y - radius, 2.f * radius, 2.f * radius, radius, fill, fill, 0.f);
    int gpx = (int)lroundf(10.f * s);
    int dia = (int)lroundf(2.f * radius);
    if ((gpx & 1) != (dia & 1)) gpx += (gpx > 8 ? -1 : 1);
    ui_draw_glyph_centered(u->c, GL_CLOSE, at.x, at.y, gpx, hot ? (Rgba){1.f, 1.f, 1.f, 1.f} : u->th.text);
}

static SwitcherPlacement placement_of(const Entry *entry, const RECT *box)
{
    RECT at = {0};
    GetWindowRect(entry->window.hwnd, &at);
    return (SwitcherPlacement){
        .box = { box->left, box->top, box->right, box->bottom },
        .window = { at.left, at.top, at.right, at.bottom },
        .minimized = IsIconic(entry->window.hwnd) != 0, .placed = true,
    };
}

static void place_preview(Entry *entry, const RECT *box)
{
    SwitcherPlacement now = placement_of(entry, box);
    ULONGLONG clock = GetTickCount64();
    bool settled = entry->settle && clock >= entry->settle;
    if (!settled && !switcher_place_due(&entry->placed, &now)) return;
    bool changed = entry->placed.placed && switcher_window_changed(&entry->placed, &now);
    entry->settle = changed ? clock + SWITCHER_SETTLE_MS : 0;
    entry->placed = now;
    entry->live = thumbnail_live(entry->thumb, entry->window.hwnd);
    thumbnail_place(entry->thumb, *box, entry->live);
}

static bool previews_changed(void)
{
    ULONGLONG clock = GetTickCount64();
    for (int i = 0; i < S->count; i++) {
        const Entry *entry = &S->entry[i];
        if (!entry->thumb) continue;
        SwitcherPlacement now = placement_of(entry, &(RECT){0});
        if ((entry->settle && clock >= entry->settle) || switcher_window_changed(&entry->placed, &now)) return true;
    }
    return false;
}

static void draw_preview_cell(Popup *p, Ui *u, Entry *entry, float x, float y, float w, float h)
{
    float s = u->s, pad = SWITCHER_TILE_PAD * s, header = SWITCHER_TILE_HEADER * s;
    RECT box = { (LONG)lroundf(x + pad), (LONG)lroundf(y + pad + header),
                 (LONG)lroundf(x + w - pad), (LONG)lroundf(y + h - pad) };
    float line = y + pad + header * 0.5f - 3.f * s;
    draw_icon(u->c, entry, x + pad + 10.f * s, line, 20.f * s);
    ui_draw_text(u->c, entry->window.title[0] ? entry->window.title : entry->app, x + pad + 26.f * s, line,
                 (int)lroundf(12.f * s), 400, u->th.text, UI_LEFT, w - 2.f * pad - 52.f * s);
    if (!entry->thumb && FAILED(DwmRegisterThumbnail(p->hwnd, entry->window.hwnd, &entry->thumb))) entry->thumb = NULL;
    if (entry->thumb) place_preview(entry, &box);
    if (!entry->thumb || !entry->live) draw_icon(u->c, entry, x + w * 0.5f, (float)(box.top + box.bottom) * 0.5f, 64.f * s);
}

static void draw_window_count(Ui *u, int windows, float cx, float cy, float size)
{
    if (windows < 2) return;
    float s = u->s, radius = 9.f * s;
    wchar_t text[8];
    swprintf(text, ARRAYSIZE(text), L"%d", windows);
    int px = (int)lroundf(11.f * s);
    float width = fmaxf(2.f * radius, ui_text_w(text, px, 600) + 9.f * s);
    float x = cx + size * 0.5f - width * 0.6f, y = cy - size * 0.5f - radius * 0.4f;
    canvas_rrect(u->c, x, y, width, 2.f * radius, radius, u->th.accent, u->th.accent, 0.f);
    ui_draw_text(u->c, text, x + width * 0.5f, y + radius, px, 600, u->th.on_accent, UI_CENTER, 0.f);
}

static void draw_footer(Popup *p, Ui *u)
{
    float s = u->s, middle = p->ox + p->w * s * 0.5f, room = (p->w - 2.f * SWITCHER_PAD) * s;
    float top = p->oy + (p->h - SWITCHER_PAD - footer_height()) * s;
    bool previews = shows_previews();
    Entry *entry = selected_entry();
    wchar_t text[320];
    if (previews && entry && !S->filtering) return;
    if (!previews) {
        if (!entry) wcscpy(text, S->apps ? L"No matching apps" : L"No matching windows");
        else if (S->apps) swprintf(text, ARRAYSIZE(text), L"%ls", entry->app);
        else if (!entry->window.title[0] || !_wcsicmp(entry->app, entry->window.title))
            swprintf(text, ARRAYSIZE(text), L"%ls", entry->app);
        else swprintf(text, ARRAYSIZE(text), L"%ls \x2014 %ls", entry->app, entry->window.title);
        ui_draw_text(u->c, text, middle, top + 18.f * s, (int)lroundf(14.f * s), 600, u->th.text, UI_CENTER, room);
    }
    float line = top + (previews ? 18.f : 40.f) * s;
    if (S->filtering) {
        swprintf(text, ARRAYSIZE(text), entry || !previews ? L"Search: %ls" : L"No windows match \x201C%ls\x201D", S->query);
        ui_draw_text(u->c, text, middle, line, (int)lroundf(12.f * s), 400, u->th.text2, UI_CENTER, room);
    } else if (!previews)
        ui_draw_text(u->c, S->apps ? L"1\x2013" L"9 jump  \x00B7  Q quit  \x00B7  H hide  \x00B7  \x2193 windows  \x00B7  Space search"
                                   : L"1\x2013" L"9 jump  \x00B7  Q close  \x00B7  M minimize  \x00B7  H hide app  \x00B7  Space search",
                     middle, line, (int)lroundf(11.f * s), 400, u->th.text3, UI_CENTER, room);
}

static void close_entry(void)
{
    const Entry *chosen = selected_entry();
    if (!chosen) return;
    if (!S->apps) {
        PostMessageW(chosen->window.hwnd, WM_CLOSE, 0, 0);
        return;
    }
    for (int i = 0; i < S->count; i++)
        if (S->entry[i].leader == chosen->leader) PostMessageW(S->entry[i].window.hwnd, WM_CLOSE, 0, 0);
}

static void select_like(const SwitchWindow *wanted)
{
    for (int i = 0; i < S->nview; i++) {
        const SwitchWindow *window = &S->entry[S->view[i]].window;
        if (S->apps ? same_app(window, wanted) : window->hwnd == wanted->hwnd) S->selected = i;
    }
}

static void change_view(bool reveal)
{
    const Entry *chosen = selected_entry();
    if (reveal == S->revealed || (reveal && (!S->apps || !chosen))) return;
    if (reveal) S->opened = chosen->window;
    S->revealed = reveal;
    S->apps = !reveal;
    S->filtering = S->pointer_moved = S->pointer_seen = false;
    S->query[0] = 0;
    S->selected = S->first_row = 0;
    refilter();
    if (!reveal) select_like(&S->opened);
}

static void drop_closed(void)
{
    const Entry *selected = selected_entry();
    SwitchWindow chosen = selected ? selected->window : (SwitchWindow){0};
    int kept = 0;
    for (int i = 0; i < S->count; i++) {
        HWND window = S->entry[i].window.hwnd;
        if (IsWindow(window) && IsWindowVisible(window)) {
            if (kept != i) S->entry[kept] = S->entry[i];
            kept++;
        } else {
            drop_thumbnail(&S->entry[i]);
            icon_free(&S->entry[i].icon);
        }
    }
    if (kept == S->count) return;
    S->count = kept;
    if (!S->count) {
        finish(NULL);
        return;
    }
    group_windows();
    refilter();
    if (S->revealed && !S->nview && !S->filtering) change_view(false);
    else select_like(&chosen);
    popup_invalidate();
}

static void draw(Popup *p, Ui *u)
{
    if (S->ending) return;
    load_icons_budgeted(2, &u->again);
    arrange(p);
    u->steady = HOVER_NOWHERE;
    if (u->mx > -1e5f) {
        if (!S->pointer_seen) {
            S->pointer_seen = true;
            S->pointer_x = u->mx;
            S->pointer_y = u->my;
        } else if (u->mx != S->pointer_x || u->my != S->pointer_y) S->pointer_moved = true;
    }
    float s = u->s, h = tile_height() * s, center = p->ox + p->w * s * 0.5f, top = p->oy + SWITCHER_PAD * s;
    bool shown[SWITCHER_CAP] = {false}, on_close = false;
    int over = -1;
    for (int i = 0; i < S->nview; i++) {
        int row = S->slot[i].row - S->first_row;
        if (row < 0 || row >= S->rows) continue;
        float x = center + S->slot[i].x * s, y = top + (float)row * h, w = S->slot[i].w * s;
        if (u->mx < x || u->mx >= x + w || u->my < y || u->my >= y + h) continue;
        POINTFLOAT at = close_center(x, y, w, s);
        over = i;
        on_close = shows_previews() && hypotf(u->mx - at.x, u->my - at.y) <= 11.f * s;
    }
    if (over >= 0 && S->pointer_moved) S->selected = over;
    if (over >= 0 && u->released) {
        S->selected = over;
        if (!on_close) {
            if (S->apps && S->entry[S->view[over]].windows > 1) {
                change_view(true);
                u->again = true;
            } else finish(selected_window());
        } else {
            close_entry();
            u->again = true;
        }
        return;
    }
    for (int i = 0; i < S->nview; i++) {
        int row = S->slot[i].row - S->first_row;
        if (row < 0 || row >= S->rows) continue;
        Entry *entry = &S->entry[S->view[i]];
        shown[S->view[i]] = true;
        float x = center + S->slot[i].x * s, y = top + (float)row * h, w = S->slot[i].w * s;
        if (i == S->selected)
            canvas_rrect(u->c, x + 3.f * s, y + 3.f * s, w - 6.f * s, h - 6.f * s, UI_RADIUS_CARD * s,
                         u->th.pressed, u->th.accent, 2.5f * s);
        if (shows_previews()) {
            draw_preview_cell(p, u, entry, x, y, w, h);
            if (i == over) draw_close_button(u, x, y, w);
        } else {
            float size = S->icon_cell * (2.f / 3.f) * s;
            draw_icon(u->c, entry, x + w * 0.5f, y + h * 0.5f, size);
            if (S->apps) draw_window_count(u, entry->windows, x + w * 0.5f, y + h * 0.5f, size);
            if (!S->filtering && i < 9) {
                wchar_t digit[2] = { (wchar_t)(L'1' + i), 0 };
                ui_draw_text(u->c, digit, x + 12.f * s, y + 14.f * s, (int)lroundf(11.f * s), 400,
                             u->th.text3, UI_LEFT, 0.f);
            }
        }
    }
    for (int i = 0; i < S->count; i++)
        if (!shown[i]) drop_thumbnail(&S->entry[i]);
    draw_footer(p, u);
}

static bool watch(Popup *p, Ui *u)
{
    (void)u;
    if (!S->ending) drop_closed();
    if (S->ending) return true;
    if (previews_changed()) popup_invalidate();
    if (!S->expose && !(GetAsyncKeyState(VK_MENU) & 0x8000)) finish(selected_window());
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
    p->radius = UI_RADIUS_PANEL;
    p->first_glass = p->no_activate = p->instant = p->separate_context_click = true;
    p->s = (float)win_dpi(NULL) / 96.f;
    S->room_w = (float)(mi.rcWork.right - mi.rcWork.left) / p->s - 96.f;
    S->room_h = (float)(mi.rcWork.bottom - mi.rcWork.top) / p->s - 96.f;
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
    if (!S->expose && !(GetAsyncKeyState(VK_MENU) & 0x8000)) finish(selected_window());
    else show();
}

static void arm(UINT delay)
{
    if (g_timer) KillTimer(NULL, g_timer);
    g_timer = 0;
    if (delay == 0 && !popup_any_open()) {
        show();
        return;
    }
    g_timer = SetTimer(NULL, 0, delay < USER_TIMER_MINIMUM ? USER_TIMER_MINIMUM : delay, on_delay);
}

static void start(int direction, bool cycle)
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
    n = switcher_order(stacked, n, g_recent, g_nrecent, order, SWITCHER_CAP);
    const SwitchWindow *active = NULL;
    for (int i = 0; i < n; i++)
        if (found[i].hwnd == front) active = &found[i];
    for (int i = 0; i < n; i++) {
        const SwitchWindow *window = &found[order[i]];
        if (cycle && (!active || !same_app(active, window))) continue;
        Entry *entry = &S->entry[S->count++];
        entry->window = *window;
        entry->aspect = window_aspect(window->hwnd);
    }
    free(found);
    S->cycle = cycle;
    S->apps = !cycle && app.cfg.alt_tab_mode == ALT_TAB_APPS;
    if (S->count < (cycle ? 2 : 1)) {
        finish(NULL);
        return;
    }
    group_windows();
    refilter();
    bool current = false;
    for (int i = 0; i < S->count; i++)
        current |= S->entry[i].window.hwnd == front && (S->apps ? S->entry[i].leader : i) == 0;
    S->selected = switcher_start(S->nview, current, direction);
    if (popup_any_open()) popup_cancel_all();
    arm((UINT)app.cfg.alt_tab_delay);
}

void switcher_expose(HWND target)
{
    if (S || !target || !IsWindow(target)) return;
    S = calloc(1, sizeof *S);
    SwitchWindow *found = S ? calloc(SWITCHER_CAP, sizeof *found) : NULL;
    if (!found) {
        free(S);
        S = NULL;
        return;
    }
    S->monitor = MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST);
    S->restore = GetForegroundWindow();
    int n = apps_switch_windows(found, SWITCHER_CAP, NULL, settings_hwnd());
    const SwitchWindow *active = NULL;
    HWND root = GetAncestor(target, GA_ROOTOWNER);
    for (int i = 0; i < n; i++)
        if (found[i].hwnd == target || found[i].hwnd == root) active = &found[i];
    if (!active) {
        free(found);
        dispose();
        return;
    }
    for (int i = 0; i < n; i++) {
        if (!same_app(active, &found[i])) continue;
        Entry *entry = &S->entry[S->count++];
        entry->window = found[i];
        entry->aspect = window_aspect(found[i].hwnd);
    }
    free(found);
    if (S->count < 1) {
        dispose();
        return;
    }
    S->expose = true;
    S->apps = false;
    group_windows();
    refilter();
    S->selected = 0;
    if (popup_any_open()) popup_cancel_all();
    show();
}

static void minimize_app(void)
{
    Entry *chosen = selected_entry();
    if (!chosen) return;
    for (int i = 0; i < S->count; i++) {
        const SwitchWindow *window = &S->entry[i].window;
        if (same_app(&chosen->window, window)) apps_minimize(window->hwnd);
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
            if (S->apps) minimize_app();
            else if (selected_window()) apps_minimize(selected_window());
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
        if (key == VK_TAB || key == VK_OEM_3) start(typed ? -1 : 1, key == VK_OEM_3);
        return;
    }
    if (S->ending) return;
    if (key == VK_MENU) {
        if (!S->expose) finish(selected_window());
        return;
    }
    if (key == VK_ESCAPE) {
        cancel();
        return;
    }
    if (!S->visible) arm(0);
    size_t length = wcslen(S->query);
    switch (key) {
    case VK_TAB:    S->selected = switcher_step(S->selected, typed ? -1 : 1, S->nview); break;
    case VK_OEM_3:  S->selected = switcher_step(S->selected, S->cycle == !typed ? 1 : -1, S->nview); break;
    case VK_RIGHT:  S->selected = switcher_step(S->selected, 1, S->nview); break;
    case VK_LEFT:   S->selected = switcher_step(S->selected, -1, S->nview); break;
    case VK_DOWN:
        if (S->apps) change_view(true);
        else S->selected = switcher_vertical(S->slot, S->nview, S->selected, 1);
        break;
    case VK_UP:
        if (S->revealed && (!S->nview || !S->slot[S->selected].row)) change_view(false);
        else S->selected = switcher_vertical(S->slot, S->nview, S->selected, -1);
        break;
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
