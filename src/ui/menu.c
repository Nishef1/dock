#include "menu.h"
#include "menu_geometry.h"
#include "app/app.h"
#include "core/platform.h"
#include "core/motion.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>
#include <stdio.h>

#define MAX_ITEMS 64

typedef struct MItem {
    wchar_t text[128];
    wchar_t key[40];
    const wchar_t *symbol;
    UINT    id;
    HMENU   sub;
    int     pos;
    bool    sep, disabled, checked;
} MItem;

typedef struct MenuCtx {
    HMENU      menu;
    const MenuOpts *o;
    MItem      it[MAX_ITEMS];
    int        n;
    int        sel;
    int        want_sub;
    bool       task_manager_logged, windows_options_logged;
    int        hover_row;
    ULONGLONG  hover_since;
    float      lmx, lmy;
    float      row_h, sep_h, pad;
    float      row_y[MAX_ITEMS];
    float      scroll, content;
    MotionElastic stretch;
    LARGE_INTEGER stretch_tick;
} MenuCtx;

static void clean_text(const wchar_t *raw, wchar_t *text, int tcap, wchar_t *key, int kcap)
{
    int k = 0;
    key[0] = 0;
    for (int j = 0; raw[j] && k < tcap - 1; j++) {
        if (raw[j] == L'\t') {
            wcsncpy(key, raw + j + 1, (size_t)kcap - 1);
            key[kcap - 1] = 0;
            break;
        }
        if (raw[j] == L'&') {
            if (raw[j + 1] == L'&') { text[k++] = L'&'; j++; }
            continue;
        }
        text[k++] = raw[j];
    }
    text[k] = 0;
}

typedef struct SymbolRule {
    const wchar_t *text;
    bool           prefix;
    const wchar_t *glyph;
} SymbolRule;

static const SymbolRule kSymbolRules[] = {
    {L"Open in File Explorer", false, GL_FOLDER}, {L"Open", true, GL_OPEN_APP},
    {L"Run as administrator", false, GL_SHIELD}, {L"Show in File Explorer", false, GL_FOLDER},
    {L"Close", true, GL_CLOSE_CIRCLE}, {L"End Task", false, GL_FORCE_QUIT},
    {L"Quit ", true, GL_EXIT}, {L"Task Manager", false, GL_CPU},
    {L"Pin to Dock", false, GL_PIN}, {L"Remove ", true, GL_REMOVE_CIRCLE}, {L"Dock Options", false, GL_SLIDERS},
    {L"Choose Icon", true, GL_IMAGE}, {L"Icon Style", false, GL_IMAGE}, {L"Use Default Icon", false, GL_UNDO},
    {L"Add App or File", true, GL_ADD_WINDOW}, {L"Add System Shortcut", false, GL_COMMAND},
    {L"Add Separator", true, GL_MINUS}, {L"Position on Screen", false, GL_DOCK_POSITION},
    {L"Automatically Hide Dock", false, GL_HIDE}, {L"IntelliHide on Overlap", false, GL_OVERLAP},
    {L"Magnification", false, GL_ZOOM}, {L"Show Windows taskbar", false, GL_DESKTOP},
    {L"Hide Windows taskbar", false, GL_DESKTOP},
    {L"Empty Recycle Bin", false, GL_TRASH}, {L"About This PC", false, GL_INFO},
    {L"Launchpad", false, GL_GRID}, {L"Lock Screen", false, GL_LOCK}, {L"Sign Out", true, GL_USER},
    {L"Sleep", false, GL_MOON_FILL}, {L"Restart", true, GL_REFRESH}, {L"Shut Down", true, GL_POWER},
    {L"New Window", false, GL_ADD_WINDOW}, {L"Choose projects folder", true, GL_FOLDER_OPEN},
    {L"Project folders", true, GL_FOLDER_OPEN}, {L"Recent", true, GL_CLOCK}, {L"All recent", true, GL_CLOCK},
    {L"Previous page", false, GL_LEFT}, {L"Next page", false, GL_RIGHT},
};

static const wchar_t *symbol_for_text(const wchar_t *text)
{
    for (size_t i = 0; i < ARRAYSIZE(kSymbolRules); i++) {
        const SymbolRule *r = &kSymbolRules[i];
        if (r->prefix ? !wcsncmp(text, r->text, wcslen(r->text)) : !wcscmp(text, r->text)) return r->glyph;
    }
    size_t n = wcslen(text);
    if (n >= 9 && !wcscmp(text + n - 9, L"Settings\x2026")) return GL_SETTINGS;
    return NULL;
}

static void assign_symbols(MenuCtx *m)
{
    bool any = false;
    for (int i = 0; i < m->n; i++) {
        MItem *it = &m->it[i];
        if (it->sep) continue;
        it->symbol = m->o->item_glyph ? m->o->item_glyph(it->id, m->o->item_ctx) : NULL;
        if (!it->symbol && !it->disabled && !(m->o->item_icon && m->o->item_icon(it->id, m->o->item_ctx)))
            it->symbol = symbol_for_text(it->text);
        else if (!it->symbol && !it->disabled) it->symbol = L"";
        any |= it->symbol != NULL;
    }
    if (!any) return;
    for (int i = 0; i < m->n; i++) {
        MItem *it = &m->it[i];
        if (!it->sep && !it->symbol && !it->disabled) it->symbol = L"";
    }
}

static void read_menu(MenuCtx *m)
{
    m->n = 0;
    int count = GetMenuItemCount(m->menu);
    for (int i = 0; i < count && m->n < MAX_ITEMS; i++) {
        wchar_t raw[192] = L"";
        MENUITEMINFOW mii;
        memset(&mii, 0, sizeof mii);
        mii.cbSize = sizeof mii;
        mii.fMask = MIIM_FTYPE | MIIM_STATE | MIIM_ID | MIIM_SUBMENU | MIIM_STRING;
        mii.dwTypeData = raw;
        mii.cch = 191;
        if (!GetMenuItemInfoW(m->menu, (UINT)i, TRUE, &mii)) continue;
        MItem *it = &m->it[m->n];
        memset(it, 0, sizeof *it);
        it->pos = i;
        if (mii.fType & MFT_SEPARATOR) {
            if (m->n == 0 || m->it[m->n - 1].sep) continue;
            it->sep = true;
            m->n++;
            continue;
        }
        if (!raw[0]) GetMenuStringW(m->menu, (UINT)i, raw, 191, MF_BYPOSITION);
        if (!raw[0]) continue;
        clean_text(raw, it->text, 128, it->key, 40);
        it->id = mii.wID;
        it->sub = mii.hSubMenu;
        it->disabled = (mii.fState & (MFS_DISABLED | MFS_GRAYED)) != 0;
        it->checked = (mii.fState & MFS_CHECKED) != 0;
        m->n++;
    }
    while (m->n && m->it[m->n - 1].sep) m->n--;
    assign_symbols(m);
}

static void measure(MenuCtx *m, Popup *p)
{
    float s = (float)win_dpi(NULL) / 96.f;
    m->row_h = UI_ROW;
    m->sep_h = UI_GAP;
    m->pad = UI_GAP_TIGHT;
    int px = (int)lroundf(13.f * s);
    float wmax = 0.f, kmax = 0.f;
    float y = m->pad;
    for (int i = 0; i < m->n; i++) {
        MItem *it = &m->it[i];
        m->row_y[i] = y;
        if (it->sep) { y += m->sep_h; continue; }
        y += m->row_h;
        float w = ui_text_w(it->text, px, FW_NORMAL) / s;
        if (it->symbol) w += 22.f;
        if (w > wmax) wmax = w;
        float k = it->sub ? 14.f : (it->key[0] ? ui_text_w(it->key, px, FW_NORMAL) / s : 0.f);
        if (k > kmax) kmax = k;
    }
    p->w = fminf(m->o->max_width > 0.f ? m->o->max_width : 460.f, fmaxf(180.f, 2.f * UI_GAP_TIGHT + 22.f + wmax + (kmax > 0.f ? kmax + 34.f : 16.f) + 12.f));
    m->content = y - m->pad;
    MONITORINFO mon = {0};
    mon.cbSize = sizeof mon;
    if (GetMonitorInfoW(MonitorFromRect(&p->anchor, MONITOR_DEFAULTTONEAREST), &mon)) {
        p->w = fminf(p->w, (float)(mon.rcWork.right - mon.rcWork.left) / s - 24.f);
        p->h = fminf(y + m->pad, (float)(mon.rcWork.bottom - mon.rcWork.top) / s - 32.f);
    } else p->h = y + m->pad;
}

static int next_row(const MenuCtx *m, int from, int dir)
{
    for (int k = 1; k <= m->n; k++) {
        int i = (from + dir * k + m->n * 4) % m->n;
        if (!m->it[i].sep && !m->it[i].disabled) return i;
    }
    return from;
}

static bool row_in_view(const MenuCtx *m, int i, float viewport)
{
    float row = m->row_y[i] - m->pad - m->scroll;
    return row >= -0.01f && row + (m->it[i].sep ? m->sep_h : m->row_h) <= viewport + 0.01f;
}

static void draw_menu(Popup *p, Ui *u)
{
    MenuCtx *m = (MenuCtx *)p->ctx;
    const MenuOpts *o = m->o;
    float s = u->s;
    float x = p->ox + UI_GAP_TIGHT * s, w = (p->w - 2.f * UI_GAP_TIGHT) * s;
    float viewport = p->h - 2.f * m->pad;
    float limit = menu_scroll_limit(viewport, m->content);
    if (u->wheel) {
        float wanted = m->scroll - u->wheel * 3.f * m->row_h;
        float target = limit > 0.f ? motion_elastic_push(&m->stretch, wanted, limit) : 0.f;
        m->stretch_tick.QuadPart = 0;
        if (target > 0.f && target < limit) {
            int row = 0;
            while (row + 1 < m->n &&
                   fabsf(m->row_y[row + 1] - m->pad - target) < fabsf(m->row_y[row] - m->pad - target)) row++;
            target = menu_bound(m->row_y[row] - m->pad, 0.f, limit);
        }
        m->scroll = target;
        u->wheel = 0.f;
        m->hover_row = m->sel = -1;
    }
    int prior = m->sel;

    if (u->key == VK_DOWN) m->sel = next_row(m, m->sel < 0 ? -1 : m->sel, 1);
    else if (u->key == VK_UP) m->sel = next_row(m, m->sel < 0 ? 0 : m->sel, -1);
    else if (u->key == VK_RETURN || u->key == VK_SPACE) {
        if (m->sel >= 0 && !m->it[m->sel].disabled) {
            if (m->it[m->sel].sub) m->want_sub = m->sel;
            else { p->result = (int)m->it[m->sel].id; p->done = true; return; }
        }
    } else if (u->key == VK_RIGHT) {
        if (m->sel >= 0 && m->it[m->sel].sub && !m->it[m->sel].disabled) m->want_sub = m->sel;
        else if (!p->parent && o->bar && o->bar_count > 0) {
            p->switch_to = (o->bar_current + 1) % o->bar_count;
            popup_cancel_all();
            return;
        }
    } else if (u->key == VK_LEFT) {
        if (p->parent) { p->done = p->back = true; return; }
        if (o->bar && o->bar_count > 0) {
            p->switch_to = (o->bar_current + o->bar_count - 1) % o->bar_count;
            popup_cancel_all();
            return;
        }
    }

    for (int c = 0; c < u->nchars; c++) {
        wchar_t ch = (wchar_t)towlower(u->chars[c]);
        if (ch < 33) continue;
        for (int k = 1; k <= m->n; k++) {
            int i = (m->sel + k + m->n) % m->n;
            if (!m->it[i].sep && !m->it[i].disabled && towlower(m->it[i].text[0]) == ch) { m->sel = i; break; }
        }
    }
    u->nchars = 0;
    if (m->sel >= 0 && m->sel != prior)
        m->scroll = menu_visible_offset(m->row_y[m->sel] - m->pad, m->row_h, m->scroll, viewport, m->content);
    if (limit > 0.f) {
        w -= 7.f * s;
        float bar = fmaxf(14.f, viewport * viewport / m->content) * s;
        float bar_y = p->oy + m->pad * s + (viewport * s - bar) * m->scroll / limit;
        canvas_rrect(u->c, x + w + 3.f * s, bar_y, 2.f * s, bar, s, u->th.track, u->th.track, 0.f);
    }

    float shift = 0.f;
    if (m->stretch.raw != 0.f || m->stretch.velocity != 0.f) {
        if (motion_elastic_settle(&m->stretch, ui_elapsed(&m->stretch_tick))) u->moving = true;
        if (!system_reduces_motion()) shift = motion_elastic_offset(&m->stretch, m->pad * 1.5f);
    }
    float view = m->scroll + shift;

    bool moved = fabsf(u->mx - m->lmx) > 0.5f || fabsf(u->my - m->lmy) > 0.5f;
    m->lmx = u->mx;
    m->lmy = u->my;
    for (int i = 0; moved && i < m->n; i++)
        if (!m->it[i].sep && row_in_view(m, i, viewport) &&
            ui_inside(u, x, p->oy + (m->row_y[i] - view) * s, w, m->row_h * s))
            m->sel = m->it[i].disabled ? -1 : i;

    for (int i = 0; i < m->n; i++) {
        MItem *it = &m->it[i];
        if (!row_in_view(m, i, viewport)) continue;
        float y = p->oy + (m->row_y[i] - view) * s;
        if (o->bar && !m->task_manager_logged && !wcscmp(it->text, L"Task Manager") &&
            GetEnvironmentVariableW(L"DOCK_TRACE", NULL, 0)) {
            POINT center = {(LONG)(x + w*0.5f), (LONG)(y + m->row_h*s*0.5f)};
            ClientToScreen(p->hwnd, &center);
            trace("system menu: Task Manager at %ld %ld", center.x, center.y);
            m->task_manager_logged = true;
        }
        if (!m->windows_options_logged && !wcsncmp(it->text, L"Windows options", 15) &&
            GetEnvironmentVariableW(L"DOCK_TRACE", NULL, 0)) {
            POINT center = {(LONG)(x + w*.5f), (LONG)(y + m->row_h*s*.5f)};
            ClientToScreen(p->hwnd, &center);
            trace("menu: Windows options at %ld %ld", center.x, center.y);
            m->windows_options_logged = true;
        }
        if (it->sep) {
            ui_separator(u, x + UI_GAP * s, y + m->sep_h * s * 0.5f, w - 2.f * UI_GAP * s);
            continue;
        }
        float h = m->row_h * s;
        if (!o->target && i == 0 && it->disabled && !it->id) {
            ui_draw_text(u->c, it->text, x + UI_GAP * s, y + h * 0.5f, (int)lroundf(12.f * s),
                         FW_SEMIBOLD, u->th.text2, UI_LEFT, w - 2.f * UI_GAP * s);
            continue;
        }
        bool inside = ui_inside(u, x, y, w, h);
        if (inside && !it->disabled && it->sub) {
            if (m->hover_row != i) { m->hover_row = i; m->hover_since = GetTickCount64(); }
            else if (GetTickCount64() - m->hover_since > 160) m->want_sub = i;
            u->poll = true;
        } else if (inside) {
            m->hover_row = -1;
        }
        const wchar_t *glyph = it->symbol;
        const Image *icon = o->item_icon ? o->item_icon(it->id, o->item_ctx) : NULL;
        bool hit = ui_row(u, 100 + i, x, y, w, h, icon ? L"" : glyph, it->text, it->sub ? L">" : it->key,
                          it->checked, !it->disabled, m->sel == i);
        if (icon) canvas_image(u->c, icon, x + 21.f * s, y + (h - 16.f * s) * 0.5f, 16.f * s, 1.f, 1.f);
        if (hit) {
            if (it->sub) m->want_sub = i;
            else { p->result = (int)it->id; p->done = true; }
        }
    }
}

static int run(HMENU menu, const MenuOpts *o, Popup *parent, const RECT *keep, RECT anchor, int place,
               int *switch_to)
{
    static MenuCtx ctxs[6];
    static int depth;
    if (depth >= 6) return 0;
    MenuCtx *m = &ctxs[depth];
    memset(m, 0, sizeof *m);
    m->menu = menu;
    m->o = o;
    m->sel = -1;
    m->want_sub = -1;
    m->hover_row = -1;
    m->lmx = m->lmy = -1e6f;
    if (o->target)
        SendMessageTimeoutW(o->target, WM_INITMENUPOPUP, (WPARAM)menu, MAKELPARAM(0, FALSE),
                            SMTO_ABORTIFHUNG | SMTO_BLOCK, 250, NULL);
    read_menu(m);
    if (!m->n) return 0;

    Popup p;
    memset(&p, 0, sizeof p);
    p.draw = draw_menu;
    p.ctx = m;
    p.anchor = anchor;
    p.place = place;
    p.radius = UI_RADIUS_MENU;
    p.menu_surface = true;
    p.first_glass = o->first_glass || o->bar != NULL;
    p.menubar_surface = o->menubar_surface || o->bar != NULL;
    p.parent = parent;
    if (keep) p.keep = *keep;
    p.no_activate = parent != NULL;
    if (!parent) {
        p.bar = o->bar;
        p.bar_hit = o->bar_hit;
        p.bar_ctx = o->bar_ctx;
        p.bar_current = o->bar_current;
    }
    measure(m, &p);
    depth++;
    if (!popup_open(&p)) { depth--; return 0; }
    int result = 0;
    while (popup_step(&p)) {
        if (m->want_sub >= 0) {
            int i = m->want_sub;
            m->want_sub = -1;
            m->hover_row = -1;
            float s = p.s;
            RECT row = { p.x + (int)p.ox, p.y + (int)(p.oy + (m->row_y[i] - m->scroll) * s),
                         p.x + p.cw - (int)p.ox, p.y + (int)(p.oy + (m->row_y[i] - m->scroll + m->row_h) * s) };
            RECT a = row;
            a.right -= (int)lroundf(4.f * s);
            int sub_place = (place == POP_LEFT) ? POP_LEFT : POP_RIGHT;
            int r = run(m->it[i].sub, o, &p, &row, a, sub_place, NULL);
            if (r > 0) { result = r; break; }
            m->sel = i;
            p.dirty = true;
        }
    }
    if (!result && p.result > 0) result = p.result;
    if (switch_to) *switch_to = p.switch_to;
    popup_close(&p);
    depth--;
    return result;
}

int menu_track(HMENU menu, const MenuOpts *o, int *switch_to)
{
    if (switch_to) *switch_to = -1;
    return run(menu, o, NULL, NULL, o->anchor, o->place, switch_to);
}

int menu_track_child(HMENU m, Popup *parent, RECT anchor)
{
    MenuOpts o = {0};
    RECT keep = {parent->x, parent->y, parent->x + parent->cw, parent->y + parent->ch};
    return run(m, &o, parent, &keep, anchor, POP_BELOW, NULL);
}

int menu_track_at(HMENU m, RECT anchor, int place)
{
    MenuOpts o;
    memset(&o, 0, sizeof o);
    o.anchor = anchor;
    o.place = place;
    return menu_track(m, &o, NULL);
}

typedef struct ConfirmView {
    const wchar_t *glyph, *title, *detail, *action;
    int selected;
} ConfirmView;

static bool confirm_button(Ui *u, int id, float x, float y, float width, const wchar_t *text, bool selected)
{
    float s = u->s, h = 34.f*s;
    bool inside = ui_inside(u, x, y, width, h);
    if (inside) u->hot = id;
    if (inside && u->pressed && !u->consumed) { u->active = id; u->consumed = true; }
    bool activated = false;
    if (u->active == id && u->released) { u->active = 0; activated = inside; }
    Rgba fill = u->active == id ? u->th.pressed : inside ? u->th.hover : u->th.tile;
    Rgba ink = id == 2 ? (u->th.dark ? (Rgba){1.f, 0.50f, 0.48f, 1.f}
                                    : (Rgba){0.67f, 0.10f, 0.13f, 1.f}) : u->th.text;
    canvas_rrect(u->c, x, y, width, h, UI_RADIUS_CONTROL*s, fill, selected ? u->th.select : u->th.sep,
                 (selected ? 1.5f : 0.75f)*s);
    ui_draw_text(u->c, text, x + width*0.5f, y + h*0.5f, (int)lroundf(13.f*s),
                 FW_SEMIBOLD, ink, UI_CENTER, width - 18.f*s);
    return activated;
}

static void draw_confirmation(Popup *p, Ui *u)
{
    ConfirmView *v = p->ctx;
    float s = u->s, x = p->ox, y = p->oy, w = p->w*s, mx = x + w*0.5f;
    Rgba neutral = u->th.tile_on;
    canvas_rrect(u->c, mx - 21.f*s, y + 17.f*s, 42.f*s, 42.f*s, UI_RADIUS_CARD*s, neutral, u->th.sep, s);
    ui_draw_glyph(u->c, v->glyph, mx, y + 38.f*s, (int)lroundf(23.f*s), u->th.text);
    ui_draw_text(u->c, v->title, mx, y + 81.f*s, (int)lroundf(16.f*s),
                 FW_SEMIBOLD, u->th.text, UI_CENTER, w - 2.f*UI_INSET_TEXT*s);
    ui_draw_text(u->c, v->detail, mx, y + 106.f*s, (int)lroundf(13.f*s),
                 FW_NORMAL, u->th.text2, UI_CENTER, w - 2.f*UI_INSET_TEXT*s);
    if (u->key == VK_TAB) v->selected = 3 - v->selected;
    if (u->key == VK_LEFT) v->selected = 1;
    if (u->key == VK_RIGHT) v->selected = 2;
    float width = (w - 2.f*UI_INSET_TEXT*s - UI_GAP*s)*0.5f, row = y + 131.f*s;
    if (confirm_button(u, 1, x + UI_INSET_TEXT*s, row, width, L"Cancel", v->selected == 1)) p->result = 1;
    if (confirm_button(u, 2, x + (UI_INSET_TEXT + UI_GAP)*s + width, row, width, v->action, v->selected == 2)) p->result = 2;
    if (u->key == VK_RETURN || u->key == VK_SPACE) p->result = v->selected;
    if (p->result) p->done = true;
}

bool menu_confirm(HWND owner, Popup *parent, const wchar_t *glyph, const wchar_t *title,
                  const wchar_t *detail, const wchar_t *action)
{
    RECT anchor;
    if (!owner || !GetWindowRect(owner, &anchor)) {
        POINT pt = {0};
        GetCursorPos(&pt);
        anchor = (RECT){pt.x, pt.y, pt.x + 1, pt.y + 1};
    }
    ConfirmView view = {glyph, title, detail, action, 1};
    Popup p = {.draw = draw_confirmation, .ctx = &view, .anchor = anchor, .place = POP_CENTER,
               .w = 348.f, .h = 181.f, .radius = UI_RADIUS_PANEL, .first_glass = true, .parent = parent};
    if (parent) p.keep = (RECT){parent->x, parent->y, parent->x + parent->cw, parent->y + parent->ch};
    return popup_run(&p) == 2;
}

typedef struct {
    wchar_t buf[8];
    int n;
    int selected;
} TimerView;

static void draw_shutdown_timer(Popup *p, Ui *u)
{
    TimerView *v = p->ctx;
    float s = u->s, x = p->ox, y = p->oy, w = p->w*s, mx = x + w*0.5f;
    canvas_rrect(u->c, mx - 21.f*s, y + 17.f*s, 42.f*s, 42.f*s, UI_RADIUS_CARD*s, u->th.tile_on, u->th.sep, s);
    ui_draw_glyph(u->c, GL_CLOCK, mx, y + 38.f*s, (int)lroundf(23.f*s), u->th.text);
    ui_draw_text(u->c, L"Shut down in", mx, y + 81.f*s, (int)lroundf(16.f*s),
                 FW_SEMIBOLD, u->th.text, UI_CENTER, w - 2.f*UI_INSET_TEXT*s);
    for (int i = 0; i < u->nchars; ++i) {
        wchar_t ch = u->chars[i];
        if (ch >= L'0' && ch <= L'9' && v->n < 4) v->buf[v->n++] = ch;
    }
    u->nchars = 0;
    if (u->key == VK_BACK && v->n) --v->n;
    v->buf[v->n] = 0;
    canvas_rrect(u->c, x + 46.f*s, y + 96.f*s, w - 92.f*s, 40.f*s, UI_RADIUS_CONTROL*s, u->th.tile, u->th.sep, s);
    wchar_t shown[12];
    swprintf(shown, ARRAYSIZE(shown), v->n ? L"%ls minutes" : L"0 minutes", v->buf);
    ui_draw_text(u->c, shown, mx, y + 116.f*s, (int)lroundf(15.f*s), FW_SEMIBOLD, u->th.text, UI_CENTER, w - 100.f*s);
    ui_draw_text(u->c, L"Type the minutes from 1 to 1440.", mx, y + 150.f*s,
                 (int)lroundf(12.f*s), FW_NORMAL, u->th.text2, UI_CENTER, w - 2.f*UI_INSET_TEXT*s);
    if (u->key == VK_TAB) v->selected = 3 - v->selected;
    if (u->key == VK_LEFT) v->selected = 1;
    if (u->key == VK_RIGHT) v->selected = 2;
    float width = (w - 2.f*UI_INSET_TEXT*s - UI_GAP*s)*0.5f, row = y + 168.f*s;
    if (confirm_button(u, 1, x + UI_INSET_TEXT*s, row, width, L"Cancel", v->selected == 1)) {
        p->result = 0;
        p->done = true;
    }
    if (confirm_button(u, 2, x + (UI_INSET_TEXT + UI_GAP)*s + width, row, width, L"Schedule", v->selected == 2)) {
        p->result = 1;
        p->done = true;
    }
    if (u->key == VK_RETURN || u->key == VK_SPACE) {
        p->result = v->selected == 2;
        p->done = true;
    }
}

int menu_shutdown_minutes(Popup *parent, int def_minutes)
{
    TimerView view = {.selected = 2};
    view.n = swprintf(view.buf, ARRAYSIZE(view.buf), L"%d", def_minutes);
    POINT pt = {0};
    GetCursorPos(&pt);
    RECT anchor = (RECT){pt.x, pt.y, pt.x + 1, pt.y + 1};
    Popup p = {.draw = draw_shutdown_timer, .ctx = &view, .anchor = anchor, .place = POP_CENTER,
               .w = 348.f, .h = 218.f, .radius = UI_RADIUS_PANEL, .first_glass = true, .parent = parent};
    if (parent) p.keep = (RECT){parent->x, parent->y, parent->x + parent->cw, parent->y + parent->ch};
    if (popup_run(&p) != 1 || !view.n) return 0;
    int minutes = _wtoi(view.buf);
    if (minutes < 1) return 0;
    if (minutes > 1440) minutes = 1440;
    return minutes;
}
