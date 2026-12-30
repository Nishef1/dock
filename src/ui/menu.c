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
    {L"Launchpad", false, GL_GRID}, {L"Lock Screen", false, GL_LOCK}, {L"Sign Out", true, GL_EXIT},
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
    int    hours, mins;
    int    field;
    int    typing;
    bool   replace;
    time_t pending_at;
} TimerView;

static int clamp_timer(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void timer_normalize(TimerView *v)
{
    int total = clamp_timer(v->hours * 60 + v->mins, 0, 1440);
    v->hours = total / 60;
    v->mins = total % 60;
}

static void timer_format_clock(time_t at, wchar_t out[16])
{
    struct tm local;
    if (localtime_s(&local, &at) != 0) {
        out[0] = 0;
        return;
    }
    swprintf(out, 16, L"%02d:%02d", local.tm_hour, local.tm_min);
}

static void timer_format_span(int minutes, wchar_t out[32])
{
    int h = minutes / 60, m = minutes % 60;
    if (h && m) swprintf(out, 32, L"%dh %02dm", h, m);
    else if (h) swprintf(out, 32, L"%dh", h);
    else swprintf(out, 32, L"%dm", m);
}

static bool timer_stepper(Ui *u, int id_base, float x, float y, float w, float h,
                          const wchar_t *label, int value, bool focused, int *hit_part)
{
    float s = u->s, cy = y + h * 0.5f;
    Rgba edge = focused ? u->th.accent : u->th.sep;
    Rgba fill = focused ? u->th.tile_on : u->th.tile;
    canvas_rrect(u->c, x, y, w, h, UI_RADIUS_CONTROL * s, fill, edge, focused ? fmaxf(1.5f, 1.5f * s) : s);
    bool minus = ui_plain_button(u, id_base, x + 18.f * s, cy, 12.f * s, GL_MINUS, true);
    bool plus = ui_plain_button(u, id_base + 1, x + w - 18.f * s, cy, 12.f * s, GL_ADD, true);
    wchar_t num[16];
    swprintf(num, ARRAYSIZE(num), L"%02d", value);
    ui_draw_text(u->c, num, x + w * 0.5f, cy - 1.f * s, (int)lroundf(20.f * s), FW_SEMIBOLD,
                 u->th.text, UI_CENTER, w - 64.f * s);
    ui_draw_text(u->c, label, x + w * 0.5f, y + h + 11.f * s, (int)lroundf(11.f * s), FW_NORMAL,
                 u->th.text2, UI_CENTER, w);
    bool body = ui_inside(u, x + 30.f * s, y, w - 60.f * s, h) && u->pressed && !u->consumed;
    if (body) u->consumed = true;
    *hit_part = minus ? -1 : plus ? 1 : 0;
    return minus || plus || body;
}

static bool timer_chip(Ui *u, int id, float x, float y, float w, float h, const wchar_t *text, bool active)
{
    float s = u->s;
    bool inside = ui_inside(u, x, y, w, h);
    Rgba fill = active ? u->th.select : inside ? u->th.tile_on : u->th.tile;
    Rgba edge = active ? u->th.select : u->th.sep;
    Rgba ink = active ? u->th.on_select : u->th.text;
    canvas_rrect(u->c, x, y, w, h, h * 0.5f, fill, edge, s);
    ui_draw_text(u->c, text, x + w * 0.5f, y + h * 0.5f, (int)lroundf(12.f * s),
                 active ? FW_SEMIBOLD : FW_NORMAL, ink, UI_CENTER, w - 8.f * s);
    if (inside && u->pressed && !u->consumed) u->active = id;
    if (u->released && u->active == id) {
        u->active = 0;
        if (inside && !u->consumed) {
            u->consumed = true;
            return true;
        }
    }
    return false;
}

static void draw_shutdown_timer(Popup *p, Ui *u)
{
    TimerView *v = p->ctx;
    float s = u->s, x = p->ox, y = p->oy, w = p->w * s, mx = x + w * 0.5f;
    bool has_pending = v->pending_at > time(NULL);
    canvas_rrect(u->c, mx - 20.f * s, y + 16.f * s, 40.f * s, 40.f * s, UI_RADIUS_CARD * s,
                 u->th.tile_on, u->th.sep, s);
    ui_draw_glyph(u->c, GL_CLOCK, mx, y + 36.f * s, (int)lroundf(22.f * s), has_pending ? u->th.accent : u->th.text);
    ui_draw_text(u->c, L"Shutdown Timer", mx, y + 73.f * s, (int)lroundf(16.f * s),
                 FW_SEMIBOLD, u->th.text, UI_CENTER, w - 2.f * UI_INSET_TEXT * s);

    if (has_pending) {
        int left_min = (int)((v->pending_at - time(NULL) + 59) / 60);
        wchar_t span[32], at[16], status[80];
        timer_format_span(left_min, span);
        timer_format_clock(v->pending_at, at);
        swprintf(status, ARRAYSIZE(status), L"Active: in %ls  \x00B7  at %ls", span, at);
        ui_draw_text(u->c, status, mx, y + 92.f * s, (int)lroundf(12.f * s), FW_SEMIBOLD,
                     u->th.accent, UI_CENTER, w - 2.f * UI_INSET_TEXT * s);
    }

    for (int i = 0; i < u->nchars; ++i) {
        wchar_t ch = u->chars[i];
        int digit = ch >= L'0' && ch <= L'9' ? ch - L'0'
                    : ch >= 0x06F0 && ch <= 0x06F9 ? ch - 0x06F0
                    : ch >= 0x0660 && ch <= 0x0669 ? ch - 0x0660 : -1;
        if (digit < 0) continue;
        int *slot = v->field == 0 ? &v->hours : &v->mins;
        int maxv = v->field == 0 ? 24 : 59;
        if (v->replace) {
            *slot = digit;
            v->replace = false;
        } else {
            int next = *slot * 10 + digit;
            *slot = next <= maxv ? next : digit;
        }
        timer_normalize(v);
    }
    u->nchars = 0;
    if (u->key == VK_BACK) {
        int *slot = v->field == 0 ? &v->hours : &v->mins;
        *slot /= 10;
        v->replace = false;
    }
    if (u->key == VK_TAB) { v->field = 1 - v->field; v->replace = true; }
    if (u->key == VK_LEFT) { v->field = 0; v->replace = true; }
    if (u->key == VK_RIGHT) { v->field = 1; v->replace = true; }
    if (u->key == VK_UP) {
        if (v->field == 0) v->hours++;
        else v->mins += 5;
        timer_normalize(v);
    }
    if (u->key == VK_DOWN) {
        if (v->field == 0) v->hours--;
        else v->mins -= 5;
        if (v->hours < 0) v->hours = 0;
        if (v->mins < 0) { if (v->hours > 0) { v->hours--; v->mins += 60; } else v->mins = 0; }
        timer_normalize(v);
    }

    float step_y = y + (has_pending ? 110.f : 92.f) * s;
    float gap = 14.f * s, step_w = (w - 2.f * 26.f * s - gap) * 0.5f, step_h = 42.f * s;
    int delta = 0;
    if (timer_stepper(u, 10, x + 26.f * s, step_y, step_w, step_h, L"Hours", v->hours, v->field == 0, &delta)) {
        v->field = 0;
        v->replace = delta == 0;
        if (delta) { v->hours += delta; timer_normalize(v); }
    }
    ui_draw_text(u->c, L":", mx, step_y + step_h * 0.5f - 1.f * s, (int)lroundf(20.f * s), FW_SEMIBOLD,
                 u->th.text2, UI_CENTER, gap);
    if (timer_stepper(u, 12, mx + gap * 0.5f, step_y, step_w, step_h, L"Minutes", v->mins, v->field == 1, &delta)) {
        v->field = 1;
        v->replace = delta == 0;
        if (delta) {
            v->mins += delta * 5;
            if (v->mins < 0) { if (v->hours > 0) { v->hours--; v->mins += 60; } else v->mins = 0; }
            timer_normalize(v);
        }
    }

    static const int presets[] = { 15, 30, 60, 120, 240 };
    static const wchar_t *const labels[] = { L"15m", L"30m", L"1h", L"2h", L"4h" };
    int total = v->hours * 60 + v->mins;
    float chip_y = step_y + step_h + 26.f * s, chip_h = 24.f * s, chip_gap = 6.f * s;
    float chip_w = (w - 2.f * 22.f * s - chip_gap * 4.f) / 5.f;
    for (int i = 0; i < 5; i++) {
        if (timer_chip(u, 30 + i, x + 22.f * s + (float)i * (chip_w + chip_gap), chip_y, chip_w, chip_h,
                       labels[i], total == presets[i])) {
            v->hours = presets[i] / 60;
            v->mins = presets[i] % 60;
            v->replace = true;
            total = presets[i];
        }
    }

    wchar_t summary[80];
    if (total > 0) {
        wchar_t span[32], at[16];
        timer_format_span(total, span);
        timer_format_clock(time(NULL) + (time_t)total * 60, at);
        swprintf(summary, ARRAYSIZE(summary), L"Shuts down in %ls  \x00B7  at %ls  (%d min)", span, at, total);
    } else {
        wcscpy(summary, L"Choose at least 1 minute");
    }
    ui_draw_text(u->c, summary, mx, chip_y + chip_h + 18.f * s, (int)lroundf(12.f * s), FW_NORMAL,
                 u->th.text2, UI_CENTER, w - 2.f * UI_INSET_TEXT * s);

    float btn_w = (w - 2.f * UI_INSET_TEXT * s - UI_GAP * s) * 0.5f;
    float btn_y = y + (p->h - 48.f) * s;
    const wchar_t *left_label = has_pending ? L"Cancel Shutdown" : L"Close";
    if (confirm_button(u, 1, x + UI_INSET_TEXT * s, btn_y, btn_w, left_label, false)) {
        p->result = has_pending ? -1 : 0;
        p->done = true;
    }
    if (confirm_button(u, 2, x + (UI_INSET_TEXT + UI_GAP) * s + btn_w, btn_y, btn_w, L"Set Timer", total > 0)) {
        if (total > 0) {
            p->result = total;
            p->done = true;
        }
    }
    if (u->key == VK_RETURN && total > 0) {
        p->result = total;
        p->done = true;
    }
}

int menu_shutdown_minutes(Popup *parent, int def_minutes, time_t pending_at)
{
    int total = clamp_timer(def_minutes, 1, 1440);
    bool has_pending = pending_at > time(NULL);
    TimerView view = { .hours = total / 60, .mins = total % 60, .field = 1, .replace = true, .pending_at = pending_at };
    POINT pt = {0};
    GetCursorPos(&pt);
    RECT anchor = (RECT){ pt.x, pt.y, pt.x + 1, pt.y + 1 };
    Popup p = { .draw = draw_shutdown_timer, .ctx = &view, .anchor = anchor, .place = POP_CENTER,
                .w = 368.f, .h = has_pending ? 290.f : 272.f, .radius = UI_RADIUS_PANEL,
                .first_glass = true, .parent = parent };
    if (parent) p.keep = (RECT){ parent->x, parent->y, parent->x + parent->cw, parent->y + parent->ch };
    return popup_run(&p);
}
