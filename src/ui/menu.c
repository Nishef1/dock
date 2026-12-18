/*
 * menu.c - glass menus drawn by LiteDock (see menu.h).
 *
 * The menu is read from an HMENU with GetMenuItemInfo, which also works for
 * another app's menu bar: that is how the menu bar shows the front app's
 * own File / Edit / View menus in LiteDock's style.
 */
#include "menu.h"
#include "app/app.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define MAX_ITEMS 64

typedef struct MItem {
    wchar_t text[128];
    wchar_t key[40];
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
    int        want_sub;          /* row whose submenu should open, or -1 */
    int        hover_row;
    ULONGLONG  hover_since;
    float      lmx, lmy;          /* last pointer position, to tell hover from stillness */
    float      row_h, sep_h, pad;
    float      row_y[MAX_ITEMS];
    bool       any_check;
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
        if (!raw[0]) continue;                       /* owner-drawn with no text */
        clean_text(raw, it->text, 128, it->key, 40);
        it->id = mii.wID;
        it->sub = mii.hSubMenu;
        it->disabled = (mii.fState & (MFS_DISABLED | MFS_GRAYED)) != 0;
        it->checked = (mii.fState & MFS_CHECKED) != 0;
        if (it->checked) m->any_check = true;
        m->n++;
    }
    while (m->n && m->it[m->n - 1].sep) m->n--;
}

static void measure(MenuCtx *m, Popup *p)
{
    float s = (float)win_dpi(NULL) / 96.f;
    m->row_h = 24.f;
    m->sep_h = 11.f;
    m->pad = 5.f;
    int px = (int)lroundf(13.f * s);
    float wmax = 0.f, kmax = 0.f;
    bool glyph_col = false;
    float y = m->pad;
    for (int i = 0; i < m->n; i++) {
        MItem *it = &m->it[i];
        m->row_y[i] = y;
        if (it->sep) { y += m->sep_h; continue; }
        y += m->row_h;
        float w = ui_text_w(it->text, px, FW_NORMAL) / s;
        if (w > wmax) wmax = w;
        float k = it->sub ? 14.f : (it->key[0] ? ui_text_w(it->key, px, FW_NORMAL) / s : 0.f);
        if (k > kmax) kmax = k;
    }
    (void)glyph_col;
    p->w = fminf(460.f, fmaxf(196.f, 10.f + 22.f + wmax + (kmax > 0.f ? kmax + 34.f : 16.f) + 12.f));
    p->h = y + m->pad;
}

static int next_row(const MenuCtx *m, int from, int dir)
{
    for (int k = 1; k <= m->n; k++) {
        int i = (from + dir * k + m->n * 4) % m->n;
        if (!m->it[i].sep && !m->it[i].disabled) return i;
    }
    return from;
}

static void draw_menu(Popup *p, Ui *u)
{
    MenuCtx *m = (MenuCtx *)p->ctx;
    const MenuOpts *o = m->o;
    float s = u->s;
    float x = p->ox + 5.f * s, w = p->w * s - 10.f * s;

    /* keyboard */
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

    bool moved = fabsf(u->mx - m->lmx) > 0.5f || fabsf(u->my - m->lmy) > 0.5f;
    m->lmx = u->mx;
    m->lmy = u->my;

    for (int i = 0; i < m->n; i++) {
        MItem *it = &m->it[i];
        float y = p->oy + m->row_y[i] * s;
        if (it->sep) {
            ui_separator(u, x + 6.f * s, y + m->sep_h * s * 0.5f, w - 12.f * s);
            continue;
        }
        float h = m->row_h * s;
        bool inside = ui_inside(u, x, y, w, h);
        if (inside && moved) m->sel = it->disabled ? -1 : i;
        if (inside && !it->disabled && it->sub) {
            if (m->hover_row != i) { m->hover_row = i; m->hover_since = GetTickCount64(); }
            else if (GetTickCount64() - m->hover_since > 160) m->want_sub = i;
            u->again = true;
        } else if (inside) {
            m->hover_row = -1;
        }
        bool hit = ui_row(u, 100 + i, x, y, w, h, NULL, it->text, it->sub ? L">" : it->key,
                          it->checked, !it->disabled, m->sel == i);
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
    p.radius = 10.f;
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
            RECT row = { p.x + (int)p.ox, p.y + (int)(p.oy + m->row_y[i] * s),
                         p.x + p.cw - (int)p.ox, p.y + (int)(p.oy + (m->row_y[i] + m->row_h) * s) };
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

int menu_track_at(HMENU m, RECT anchor, int place)
{
    MenuOpts o;
    memset(&o, 0, sizeof o);
    o.anchor = anchor;
    o.place = place;
    return menu_track(m, &o, NULL);
}
