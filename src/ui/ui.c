#include "ui.h"
#include "app/app.h"
#include "ui/icons.h"
#include "ui/flags.h"
#include "render/font.h"
#include "system/sound_motion.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>


static Rgba rgba(float r, float g, float b, float a) { Rgba c = { r, g, b, a }; return c; }

void ui_theme(UiTheme *t, bool dark)
{
    t->dark = dark;
    t->select = rgba(0.14f, 0.35f, 0.79f, 1.f);
    t->on_select = rgba(1.f, 1.f, 1.f, 1.f);
    if (dark) {
        t->accent = rgba(0.49f, 0.66f, 1.f, 1.f);
        t->on_accent = rgba(0.06f, 0.10f, 0.19f, 1.f);
        t->text = rgba(1.f, 1.f, 1.f, 0.93f);
        t->text2 = rgba(1.f, 1.f, 1.f, 0.76f);
        t->text3 = rgba(1.f, 1.f, 1.f, 0.45f);
        t->hover = rgba(1.f, 1.f, 1.f, 0.10f);
        t->pressed = rgba(1.f, 1.f, 1.f, 0.18f);
        t->sep = rgba(1.f, 1.f, 1.f, 0.12f);
        t->tile = rgba(1.f, 1.f, 1.f, 0.08f);
        t->tile_on = rgba(1.f, 1.f, 1.f, 0.16f);
        t->field = rgba(0.f, 0.f, 0.f, 0.28f);
        t->track = rgba(1.f, 1.f, 1.f, 0.16f);
    } else {
        t->accent = rgba(0.16f, 0.35f, 0.82f, 1.f);
        t->on_accent = rgba(1.f, 1.f, 1.f, 1.f);
        t->text = rgba(0.f, 0.f, 0.f, 0.86f);
        t->text2 = rgba(0.f, 0.f, 0.f, 0.67f);
        t->text3 = rgba(0.f, 0.f, 0.f, 0.40f);
        t->hover = rgba(0.f, 0.f, 0.f, 0.07f);
        t->pressed = rgba(0.f, 0.f, 0.f, 0.13f);
        t->sep = rgba(0.f, 0.f, 0.f, 0.10f);
        t->tile = rgba(1.f, 1.f, 1.f, 0.45f);
        t->tile_on = rgba(1.f, 1.f, 1.f, 0.75f);
        t->field = rgba(1.f, 1.f, 1.f, 0.55f);
        t->track = rgba(0.f, 0.f, 0.f, 0.16f);
    }
    COLORREF custom;
    if (config_color(app.cfg.accent_color, &custom)) {
        float r = (float)GetRValue(custom) / 255.f;
        float g = (float)GetGValue(custom) / 255.f;
        float b = (float)GetBValue(custom) / 255.f;
        Rgba chosen = rgba(r, g, b, 1.f);
        Rgba ink = appearance_luma(r, g, b) > 0.62f ? rgba(0.08f, 0.08f, 0.10f, 1.f) : rgba(1.f, 1.f, 1.f, 1.f);
        t->accent = chosen;
        t->select = chosen;
        t->on_accent = ink;
        t->on_select = ink;
    }
}


static wchar_t g_font[64], g_icon[64];
static bool g_resolved;

static void resolve_fonts(void)
{
    if (g_resolved) return;
    g_resolved = true;
    const wchar_t *want = app.cfg.font;
    if (want[0] && _wcsicmp(want, L"auto") && font_available(want))
        wcsncpy(g_font, want, 63);
    else
        wcscpy(g_font, L"auto");
    wcscpy(g_icon, L"Phosphor");
}

const wchar_t *ui_font(void) { resolve_fonts(); return g_font; }
const wchar_t *ui_icon_font(void) { resolve_fonts(); return g_icon[0] ? g_icon : NULL; }


#define CACHE_N   384
#define KEY_CAP   200

typedef struct TextEntry {
    wchar_t   key[KEY_CAP];
    int       px, weight, max_width;
    bool      icon, used;
    uint64_t  tick;
    Mask      m;
} TextEntry;

static TextEntry g_cache[CACHE_N];
static uint64_t g_tick;

void ui_fonts_changed(void)
{
    g_resolved = false;
    for (int i = 0; i < CACHE_N; i++) {
        mask_free(&g_cache[i].m);
        g_cache[i].used = false;
    }
}

void ui_trim_idle(void)
{
    uint64_t ticks[CACHE_N];
    int count = 0;
    for (int i = 0; i < CACHE_N; i++)
        if (g_cache[i].used) ticks[count++] = g_cache[i].tick;
    if (count <= 64) return;
    for (int i = 0; i < count - 1; i++)
        for (int j = i + 1; j < count; j++)
            if (ticks[j] > ticks[i]) {
                uint64_t tmp = ticks[i];
                ticks[i] = ticks[j];
                ticks[j] = tmp;
            }
    uint64_t cutoff = ticks[63];
    for (int i = 0; i < CACHE_N; i++) {
        if (g_cache[i].used && g_cache[i].tick < cutoff) {
            mask_free(&g_cache[i].m);
            g_cache[i].used = false;
        }
    }
}

static const Mask *text_cached(const wchar_t *s, int px, int weight, bool icon, int max_width)
{
    if (!s || !s[0] || px <= 0) return NULL;
    resolve_fonts();
    g_tick++;
    int oldest = 0;
    for (int i = 0; i < CACHE_N; i++) {
        TextEntry *e = &g_cache[i];
        if (!e->used) { oldest = i; continue; }
        if (e->px == px && e->weight == weight && e->icon == icon && e->max_width == max_width &&
            !wcsncmp(e->key, s, KEY_CAP - 1)) {
            e->tick = g_tick;
            return e->m.a ? &e->m : NULL;
        }
        if (g_cache[oldest].used && e->tick < g_cache[oldest].tick) oldest = i;
    }
    TextEntry *e = &g_cache[oldest];
    mask_free(&e->m);
    memset(e, 0, sizeof *e);
    wcsncpy(e->key, s, KEY_CAP - 1);
    e->px = px;
    e->weight = weight;
    e->max_width = max_width;
    e->icon = icon;
    e->used = true;
    e->tick = g_tick;
    if (icon) icon_mask((unsigned)e->key[0], px, &e->m);
    else text_mask_fit(e->key, ui_font(), px, weight, max_width, &e->m);
    return e->m.a ? &e->m : NULL;
}

const Mask *ui_text(const wchar_t *s, int px, int weight, bool icon)
{
    return text_cached(s, px, weight, icon, 0);
}

float ui_text_w(const wchar_t *s, int px, int weight)
{
    const Mask *m = ui_text(s, px, weight, false);
    return m ? (float)m->w - 2.f : 0.f;
}

float ui_draw_text(Canvas *c, const wchar_t *s, float x, float cy, int px, int weight,
                   Rgba col, int align, float maxw)
{
    if (!s || !s[0]) return 0.f;
    const Mask *m = ui_text(s, px, weight, false);
    if (!m) return 0.f;
    float w = (float)m->w - 2.f;
    if (maxw > 0.f && w > maxw) {
        if (maxw < 1.f) return 0.f;
        m = text_cached(s, px, weight, false, (int)maxw);
        if (!m) return 0.f;
        w = (float)m->w - 2.f;
    }
    float tx = align == UI_CENTER ? x - w * 0.5f : align == UI_RIGHT ? x - w : x;
    canvas_mask(c, m, (int)lroundf(tx - 1.f), (int)lroundf(cy - (float)m->h * 0.5f), col);
    return w;
}

void ui_draw_glyph(Canvas *c, const wchar_t *g, float cx, float cy, int px, Rgba col)
{
    const Mask *m = ui_text(g, px, FW_NORMAL, true);
    if (!m) return;
    canvas_mask(c, m, (int)lroundf(cx - (float)m->w * 0.5f), (int)lroundf(cy - (float)m->h * 0.5f), col);
}

void ui_draw_glyph_centered(Canvas *c, const wchar_t *g, float cx, float cy, int px, Rgba col)
{
    const Mask *m = ui_text(g, px, FW_NORMAL, true);
    if (!m) return;
    canvas_mask_centered(c, m, cx, cy, col);
}

void ui_draw_glyph_swung(Canvas *c, const wchar_t *g, float cx, float cy, int px, float angle, Rgba col)
{
    if (angle == 0.f) { ui_draw_glyph(c, g, cx, cy, px, col); return; }
    const Mask *m = ui_text(g, px, FW_NORMAL, true);
    if (m) canvas_mask_swung(c, m, (int)lroundf(cx - (float)m->w * 0.5f), (int)lroundf(cy - (float)m->h * 0.5f), angle, col);
}

void ui_panel_styled(Canvas *c, const Glass *g, int ox, int oy, float x, float y, float w, float h,
                     float r, float s, int style)
{
    bool dark = app.dark;
    style = app_surface_style(style);
    canvas_rrect_shadow(c, x, y, w, h, r, 20.f * s, 5.f * s, dark ? 0.44f : 0.27f);
    bool glassy = g && g->src.px && g->clean && style != STYLE_SOLID;
    if (glassy) {
        GlassParams p = appearance_glass(SURFACE_POPUP, style, dark, s, app.cfg.tint,
                                          app.cfg.refraction, app.cfg.highlight);
        glass_rrect(c, g, ox, oy, x, y, w, h, r, &p);
        if (style == STYLE_GLASS) return;
    } else {
        float alpha = app.transparency ? 0.96f : 1.f;
        Rgba fill = dark ? rgba(0.105f, 0.12f, 0.16f, alpha) : rgba(0.96f, 0.975f, 0.995f, alpha);
        canvas_rrect(c, x, y, w, h, r, fill, fill, 0.f);
    }
    Rgba none = { 0, 0, 0, 0 };
    Rgba edge = dark ? rgba(1.f, 1.f, 1.f, 0.10f) : rgba(0.f, 0.f, 0.f, 0.08f);
    canvas_rrect(c, x, y, w, h, r, none, edge, fmaxf(1.f, 0.75f * s));
}

void ui_card(Ui *u, float x, float y, float w, float h)
{
    float s = u->s;
    Rgba fill = u->th.dark ? rgba(0.15f, 0.18f, 0.24f, 0.69f) : rgba(1.f, 1.f, 1.f, 0.68f);
    if (!u->th.dark) canvas_rrect_shadow(u->c, x, y, w, h, UI_RADIUS_CARD * s, 4.f * s, s, 0.10f);
    canvas_rrect(u->c, x, y, w, h, UI_RADIUS_CARD * s, fill, u->th.sep, fmaxf(1.f, 0.75f * s));
}

void ui_panel(Canvas *c, const Glass *g, int ox, int oy, float x, float y, float w, float h,
              float r, float s)
{
    ui_panel_styled(c, g, ox, oy, x, y, w, h, r, s, app.cfg.style);
}

static bool clicked(Ui *u, int id, bool inside)
{
    if (inside) u->hot = id;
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

static bool row(Ui *u, int id, float x, float y, float w, float h, float lead, const wchar_t *glyph, const wchar_t *country,
                const wchar_t *text, const wchar_t *right, bool checked, bool enabled, bool selected)
{
    float s = u->s;
    bool inside = ui_inside(u, x, y, w, h);
    bool hi = enabled && (selected || inside);
    if (hi) canvas_rrect(u->c, x, y, w, h, UI_RADIUS_CONTROL * s, u->th.select, u->th.select, 0.f);
    Rgba col = !enabled ? u->th.text3 : hi ? u->th.on_select : u->th.text;
    Rgba col2 = !enabled ? u->th.text3 : hi ? u->th.on_select : u->th.text2;
    int px = (int)lroundf(13.f * s);
    float cy = y + h * 0.5f, tx = x + lead * s;
    if (checked) ui_draw_glyph(u->c, GL_CHECK, x + 11.f * s, cy, (int)lroundf(11.f * s), col);
    if (glyph) {
        ui_draw_glyph(u->c, glyph, tx + 7.f * s, cy, (int)lroundf(14.f * s), col);
        tx += 22.f * s;
    }
    if (country) {
        flag_draw(u->c, country, tx, cy - 7.f * s, 21.f * s, 14.f * s, col);
        tx += 29.f * s;
    }
    float rw = 0.f;
    if (right && right[0]) {
        if (!wcscmp(right, L">")) {
            ui_draw_glyph(u->c, GL_RIGHT, x + w - 14.f * s, cy, (int)lroundf(10.f * s), col2);
            rw = 24.f * s;
        } else {
            rw = ui_draw_text(u->c, right, x + w - 12.f * s, cy, px, FW_NORMAL, col2, UI_RIGHT, 0.f) + 24.f * s;
        }
    }
    ui_draw_text(u->c, text, tx, cy, px, FW_NORMAL, col, UI_LEFT, x + w - tx - rw - 8.f * s);
    return enabled && clicked(u, id, inside);
}

bool ui_text_row(Ui *u, int id, float x, float y, float w, float h, const wchar_t *text)
{
    return row(u, id, x, y, w, h, UI_GAP, NULL, NULL, text, NULL, false, true, false);
}

bool ui_row(Ui *u, int id, float x, float y, float w, float h, const wchar_t *glyph,
            const wchar_t *text, const wchar_t *right, bool checked, bool enabled, bool selected)
{
    return row(u, id, x, y, w, h, 22.f, glyph, NULL, text, right, checked, enabled, selected);
}

bool ui_flag_row(Ui *u, int id, float x, float y, float w, float h, const wchar_t *country,
                 const wchar_t *text, const wchar_t *right, bool checked)
{
    return row(u, id, x, y, w, h, 22.f, NULL, country, text, right, checked, true, false);
}

static UiMotion *motion_slot(Ui *u, int id, LONGLONG now, bool *created)
{
    UiMotion *slot = &u->motion[0];
    for (size_t i = 0; i < ARRAYSIZE(u->motion); i++) {
        UiMotion *item = &u->motion[i];
        if (item->id == id && item->time) { slot = item; break; }
        if (item->time < slot->time) slot = item;
    }
    *created = slot->id != id || !slot->time;
    if (*created) *slot = (UiMotion){.id = id, .time = now};
    return slot;
}

static UiMotion motion_step(Ui *u, int id, bool hover, bool press, bool start_at_target)
{
    if (!u->animate_controls || app.cfg.popup_speed <= 0.f)
        return (UiMotion){.hover = hover ? 1.f : 0.f, .press = press ? 1.f : 0.f};
    LARGE_INTEGER counter, frequency;
    QueryPerformanceCounter(&counter);
    QueryPerformanceFrequency(&frequency);
    LONGLONG now = counter.QuadPart;
    bool created;
    UiMotion *slot = motion_slot(u, id, now, &created);
    float h = hover ? 1.f : 0.f, p = press ? 1.f : 0.f;
    if (created && start_at_target) { slot->hover = h; slot->press = p; }
    float dt = (float)((double)(now - slot->time) / (double)frequency.QuadPart);
    slot->time = now;
    slot->hover = sound_motion(slot->hover, h, dt, false);
    slot->press = sound_motion(slot->press, p, dt, false);
    if (slot->hover != h || slot->press != p) u->again = true;
    return *slot;
}

UiMotion ui_control_motion(Ui *u, int id, bool hover, bool press)
{
    return motion_step(u, id, hover, press, false);
}

float ui_elapsed(LARGE_INTEGER *last)
{
    static LARGE_INTEGER frequency;
    LARGE_INTEGER now;
    if (!frequency.QuadPart) QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&now);
    float dt = last->QuadPart ? (float)((double)(now.QuadPart - last->QuadPart) / (double)frequency.QuadPart) : 0.f;
    *last = now;
    return fminf(fmaxf(dt, 0.f), 0.05f);
}

float ui_state_motion(Ui *u, int id, bool on)
{
    return motion_step(u, id + 0x10000, on, false, true).hover;
}

static bool round_button(Ui *u, int id, float cx, float cy, float r, const wchar_t *glyph, bool on, bool enabled,
                         bool plain)
{
    bool near_button = ui_inside(u, cx - r, cy - r, 2.f * r, 2.f * r);
    if (near_button) u->steady = HOVER_NOWHERE;
    bool inside = enabled && near_button && (u->mx - cx) * (u->mx - cx) + (u->my - cy) * (u->my - cy) <= r * r;
    Rgba idle = u->th.dark ? u->th.tile_on : rgba(0.f, 0.f, 0.f, 0.08f);
    if (plain) idle.a = 0.f;
    float lit = ui_state_motion(u, id, on);
    Rgba fill = {
        idle.r + (u->th.accent.r - idle.r) * lit, idle.g + (u->th.accent.g - idle.g) * lit,
        idle.b + (u->th.accent.b - idle.b) * lit, idle.a + (u->th.accent.a - idle.a) * lit };
    bool hit = enabled && clicked(u, id, inside);
    UiMotion motion = ui_control_motion(u, id, inside, inside && u->active == id && u->down);
    float extent = r * (u->animate_controls ? 1.f + 0.05f*motion.hover - 0.09f*motion.press : 1.f);
    fill.a = fminf(1.f, fill.a + (u->animate_controls ? 0.18f : 0.08f)*motion.hover);
    float shade = 1.f - 0.15f*motion.press;
    fill.r *= shade; fill.g *= shade; fill.b *= shade;
    canvas_rrect(u->c, cx - extent, cy - extent, 2.f * extent, 2.f * extent, extent, fill, fill, 0.f);
    Rgba gc = enabled ? u->th.text : u->th.text3;
    if (enabled) {
        gc.r += (u->th.on_accent.r - gc.r) * lit; gc.g += (u->th.on_accent.g - gc.g) * lit;
        gc.b += (u->th.on_accent.b - gc.b) * lit; gc.a += (u->th.on_accent.a - gc.a) * lit;
    }
    int gpx = (int)lroundf(extent * (plain ? 1.3f : 0.95f));
    if (glyph && (glyph[0] == GL_CLOSE[0] || glyph[0] == GL_MINUS[0])) {
        int dia = (int)lroundf(2.f * extent);
        if ((gpx & 1) != (dia & 1)) gpx += (gpx > 8 ? -1 : 1);
        ui_draw_glyph_centered(u->c, glyph, cx, cy, gpx, gc);
    } else {
        ui_draw_glyph(u->c, glyph, cx, cy, gpx, gc);
    }
    return hit;
}

bool ui_round_button(Ui *u, int id, float cx, float cy, float r, const wchar_t *glyph, bool on, bool enabled)
{
    return round_button(u, id, cx, cy, r, glyph, on, enabled, false);
}

bool ui_plain_button(Ui *u, int id, float cx, float cy, float r, const wchar_t *glyph, bool enabled)
{
    return round_button(u, id, cx, cy, r, glyph, false, enabled, true);
}

int ui_toggle_tile(Ui *u, int id, float x, float y, float w, float h, const wchar_t *glyph,
                   const wchar_t *title, const wchar_t *status, bool on, bool enabled, bool detail)
{
    float s = u->s, r = UI_RADIUS_CARD * s;
    bool inside = ui_inside(u, x, y, w, h);
    Rgba bg = u->th.tile;
    UiMotion motion = ui_control_motion(u, id * 4 + 2, inside && enabled,
                                        inside && u->down && (u->active == id * 4 + 1 || u->active == id * 4 + 2));
    bg.a = fminf(1.f, bg.a + (u->animate_controls ? 0.15f : 0.05f) * motion.hover);
    canvas_rrect(u->c, x, y, w, h, r, bg, bg, 0.f);
    if (u->animate_controls && (motion.hover > 0.f || motion.press > 0.f)) {
        Rgba edge = u->th.accent, clear = {0};
        edge.a = 0.38f * motion.hover + 0.26f * motion.press;
        canvas_rrect(u->c, x, y, w, h, r, clear, edge, fmaxf(1.f, s));
    }
    float br = fminf(15.f * s, h * 0.36f), bx = x + 10.f * s + br, by = y + h * 0.5f;
    bool hit_button = ui_round_button(u, id * 4 + 1, bx, by, br, glyph, on, enabled);
    float tx = bx + br + 9.f * s;
    int px = (int)lroundf(12.5f * s);
    float maxw = x + w - tx - 6.f * s;
    if (status && status[0]) {
        ui_draw_text(u->c, title, tx, by - 7.5f * s, px, FW_SEMIBOLD, enabled ? u->th.text : u->th.text3, UI_LEFT,
                     maxw - (detail ? 14.f * s : 0.f));
        ui_draw_text(u->c, status, tx, by + 8.f * s, (int)lroundf(11.f * s), FW_NORMAL, u->th.text2, UI_LEFT, maxw);
    } else {
        ui_draw_text(u->c, title, tx, by, px, FW_SEMIBOLD, enabled ? u->th.text : u->th.text3, UI_LEFT, maxw);
    }
    if (detail)
        ui_draw_glyph(u->c, GL_RIGHT, x + w - 12.f * s, by - 7.5f * s, (int)lroundf(9.f * s), u->th.text3);
    if (hit_button) return 1;
    if (enabled && clicked(u, id * 4 + 2, inside)) return 2;
    return 0;
}

static bool slider_input(Ui *u, int id, float x, float y, float w, float h, bool vertical, float *value)
{
    bool inside = ui_inside(u, x, y, w, h);
    if (inside) u->hot = id;
    if (inside && u->pressed && !u->context_click && !u->consumed) { u->active = id; u->consumed = true; }
    bool changed = false;
    float v = clampf(*value, 0.f, 1.f);
    if (u->active == id && (u->down || (u->released && !u->context_click))) {
        float nv = clampf(vertical ? (y + h - u->my) / fmaxf(1.f, h)
                                   : (u->mx - x - h * 0.5f) / fmaxf(1.f, w - h), 0.f, 1.f);
        if (fabsf(nv - v) > 0.0005f) { v = nv; changed = true; }
    }
    if (u->active == id && u->released) { u->active = 0; changed = true; }
    if (inside && u->wheel != 0.f) {
        v = clampf(v + u->wheel * 0.05f, 0.f, 1.f);
        u->wheel = 0.f;
        changed = true;
    }
    *value = v;
    return changed;
}

bool ui_slider_input(Ui *u, int id, float x, float y, float w, float h, float *value)
{
    return slider_input(u, id, x, y, w, h, false, value);
}

bool ui_vslider_input(Ui *u, int id, float x, float y, float w, float h, float *value)
{
    return slider_input(u, id, x, y, w, h, true, value);
}

void ui_slider_draw(Ui *u, float x, float y, float w, float h, const wchar_t *glyph, float v)
{
    float s = u->s;
    v = clampf(v, 0.f, 1.f);
    Rgba tr = u->th.track;
    canvas_rrect(u->c, x, y, w, h, h * 0.5f, tr, u->th.dark ? rgba(1.f, 1.f, 1.f, 0.06f) : rgba(0.f, 0.f, 0.f, 0.08f),
                 fmaxf(1.f, 0.6f * s));
    float kx = x + h * 0.5f + (w - h) * v;
    Rgba fill = u->th.dark ? rgba(1.f, 1.f, 1.f, 0.90f) : rgba(1.f, 1.f, 1.f, 1.f);
    Rgba edge = u->th.dark ? rgba(0.f, 0.f, 0.f, 0.f) : rgba(0.f, 0.f, 0.f, 0.12f);
    canvas_rrect(u->c, x, y, kx - x + h * 0.5f, h, h * 0.5f, fill, edge, u->th.dark ? 0.f : fmaxf(1.f, 0.6f * s));
    Rgba knob = rgba(1.f, 1.f, 1.f, 1.f);
    canvas_rrect_shadow(u->c, kx - h * 0.5f, y, h, h, h * 0.5f, 5.f * s, 1.5f * s, 0.30f);
    canvas_rrect(u->c, kx - h * 0.5f, y, h, h, h * 0.5f, knob, rgba(0.f, 0.f, 0.f, 0.14f), fmaxf(1.f, 0.6f * s));
    if (glyph) {
        Rgba gc = v < 0.02f && u->th.dark ? rgba(1.f, 1.f, 1.f, 0.75f) : rgba(0.f, 0.f, 0.f, 0.62f);
        ui_draw_glyph(u->c, glyph, x + h * 0.5f + 2.f * s, y + h * 0.5f, (int)lroundf(h * 0.55f), gc);
    }
}

bool ui_slider(Ui *u, int id, float x, float y, float w, float h, const wchar_t *glyph, float *value)
{
    bool changed = ui_slider_input(u, id, x, y, w, h, value);
    ui_slider_draw(u, x, y, w, h, glyph, *value);
    return changed;
}

bool ui_text_field(Ui *u, int id, float x, float y, float w, float h, wchar_t *buf, int cap,
                   const wchar_t *placeholder, const wchar_t *glyph, bool password)
{
    float s = u->s;
    bool inside = ui_inside(u, x, y, w, h);
    if (inside && u->pressed && !u->consumed) { u->focus = id; u->consumed = true; }
    bool focused = u->focus == id;
    bool enter = false;
    if (focused) {
        int n = (int)wcslen(buf);
        for (int i = 0; i < u->nchars; i++) {
            wchar_t ch = u->chars[i];
            if (ch == 8) { if (n > 0) buf[--n] = 0; }
            else if (ch == 13) enter = true;
            else if (ch == 27) {}
            else if (ch == 22) {}
            else if (ch >= 32 && n < cap - 1) { buf[n++] = ch; buf[n] = 0; }
        }
        u->nchars = 0;
        u->caret = ui_caret_phase();
    }
    Rgba bg = u->th.field;
    canvas_rrect(u->c, x, y, w, h, fminf(h * 0.5f, UI_RADIUS_CONTROL * s), bg, focused ? u->th.accent : u->th.sep,
                 focused ? fmaxf(1.f, 1.5f * s) : fmaxf(1.f, 0.75f * s));
    float tx = x + 9.f * s, cy = y + h * 0.5f;
    if (glyph) {
        ui_draw_glyph(u->c, glyph, tx + 6.f * s, cy, (int)lroundf(12.f * s), u->th.text2);
        tx += 20.f * s;
    }
    int px = (int)lroundf(13.f * s);
    float tw = 0.f;
    if (buf[0]) {
        wchar_t shown[256];
        const wchar_t *t = buf;
        if (password) {
            int n = (int)wcslen(buf);
            if (n > 255) n = 255;
            for (int i = 0; i < n; i++) shown[i] = 0x2022;
            shown[n] = 0;
            t = shown;
        }
        float avail = x + w - tx - 8.f * s;
        if (focused && ui_text_w(t, px, FW_NORMAL) > avail) {
            int lo = 0, hi = (int)wcslen(t);
            while (lo < hi) {
                int mid = (lo + hi) / 2;
                if (ui_text_w(t + mid, px, FW_NORMAL) > avail) lo = mid + 1; else hi = mid;
            }
            t += lo;
        }
        tw = ui_draw_text(u->c, t, tx, cy, px, FW_NORMAL, u->th.text, UI_LEFT, avail);
    } else if (placeholder) {
        ui_draw_text(u->c, placeholder, tx, cy, px, FW_NORMAL, u->th.text2, UI_LEFT, x + w - tx - 8.f * s);
    }
    if (focused && u->caret == 1u) {
        float cx = fminf(tx + tw + 1.f * s, x + w - 8.f * s);
        canvas_fill_rect(u->c, cx, cy - 8.f * s, fmaxf(1.f, 1.2f * s), 16.f * s, u->th.accent);
    }
    return enter;
}

bool ui_hit(Ui *u, int id, float x, float y, float w, float h)
{
    return clicked(u, id, ui_inside(u, x, y, w, h));
}

bool ui_link(Ui *u, int id, float x, float cy, const wchar_t *text, int px, int align)
{
    float s = u->s;
    float w = ui_text_w(text, px, FW_MEDIUM) + 2.f * UI_GAP * s, h = (float)px + 10.f * s;
    float bx = align == UI_RIGHT ? x - w : align == UI_CENTER ? x - w * 0.5f : x;
    bool inside = ui_inside(u, bx, cy - h * 0.5f, w, h);
    if (inside) canvas_rrect(u->c, bx, cy - h * 0.5f, w, h, UI_RADIUS_CONTROL * s, u->th.hover, u->th.hover, 0.f);
    ui_draw_text(u->c, text, bx + w * 0.5f, cy, px, FW_MEDIUM, inside ? u->th.text : u->th.text2, UI_CENTER, 0.f);
    return clicked(u, id, inside);
}

void ui_separator(Ui *u, float x, float y, float w)
{
    canvas_fill_rect(u->c, x, y, w, fmaxf(1.f, 0.75f * u->s), u->th.sep);
}

void ui_section(Ui *u, float x, float y, const wchar_t *title)
{
    ui_draw_text(u->c, title, x, y, (int)lroundf(12.f * u->s), FW_SEMIBOLD, u->th.text2, UI_LEFT, 0.f);
}
