#include "settings.h"
#include "shell/shell.h"
#include "dock/dock.h"
#include "ui/notice.h"
#include "settings_model.h"
#include "menubar/menubar.h"
#include "core/platform.h"
#include "core/motion.h"
#include "system/system.h"
#include "system/tray_mirror.h"
#include "render/canvas.h"
#include "render/icon_source.h"
#include "render/font.h"
#include "ui/menu_geometry.h"
#include "ui/ui.h"
#include "ui/menu.h"
#include "launchpad/launchpad.h"
#include <windowsx.h>
#include <dwmapi.h>
#include <commdlg.h>
#include <shlobj.h>
#include <shellapi.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>
#include <stdlib.h>

#define WIN_W      880.f
#define WIN_H      640.f
#define SIDE_W     240.f
#define BAR_H      64.f
#define BAR_COMPACT_H 88.f
#define PAGE_W     660.f
#define ROW_H      44.f
#define MIN_W      470.f
#define MIN_H      325.f
#define FOCUS_CAP  512
#define MAX_TEXT   48
#define TEXT_CAP   1024

enum {
    ID_CLOSE = 10, ID_MIN, ID_DEFAULTS, ID_EDITINI, ID_STARTUP, ID_FIND, ID_ADDFOLDER, ID_ADDGAMEFOLDER,
    ID_APP_ADD, ID_APP_SEPARATOR, ID_APP_DEL, ID_APP_UP, ID_APP_DOWN, ID_APP_ICON, ID_APP_ICON_RESET,
    ID_QUERY = 80, ID_CATEGORY = 81, ID_NOTICE_PREVIEW = 82, ID_TRAY_COPY = 83, ID_ICON_FOLDER = 84,
    ID_SIDE0 = 100, ID_APP0 = 300, ID_CTRL0 = 1000, ID_FIELD0 = 3000
};

enum { TIMER_VISUAL_PREVIEW = 2 };

enum { ACT_NONE, ACT_ENUM, ACT_FONT, ACT_DISPLAY, ACT_COLOR, ACT_CATEGORY, ACT_NOTICE_PREVIEW, ACT_TRAY_COPY, ACT_ICON_FOLDER, ACT_ADD_APP, ACT_ADD_SEPARATOR, ACT_CHOOSE_ICON, ACT_RESET_ICON, ACT_ADD_FOLDER, ACT_DEFAULTS, ACT_EDITINI, ACT_FIND, ACT_CLOSE, ACT_MIN };

static struct {
    HWND    wnd;
    Image   logo;
    Canvas  cv;
    Ui      u;
    float   s;
    int     group;
    float   scroll, content_h;
    MotionElastic stretch;
    LARGE_INTEGER stretch_tick;
    bool    tracking, active, compact, body;
    int     key_id, nstop;
    struct { int id; float y, h; bool body; } stops[FOCUS_CAP];
    wchar_t query[128];
    int     text_setting[MAX_TEXT];
    wchar_t text[MAX_TEXT][TEXT_CAP];
    int     ntext;
    int     last_focus;
    int     act, act_setting;
    RECT    act_anchor;
    bool    geocoding;
    wchar_t place_msg[256];
    int     app_sel;
    int     tray_copy;
    const Setting *slider_setting, *visual_request, *visual_active;
    Config  visual_config;
    float   slider_value, slider_grab, visual_value, visual_active_value;
    bool    visual_timer, animating;
} w;

HWND settings_hwnd(void) { return w.wnd; }


const Config *settings_visual_config(void)
{
    return w.visual_active ? &w.visual_config : &app.cfg;
}

bool settings_preview_magnification(void)
{
    return w.visual_active && (w.visual_active->offset == offsetof(Config, max_size) ||
                               w.visual_active->offset == offsetof(Config, magnify_range));
}

enum { PREVIEW_DOCK = 1, PREVIEW_BAR = 2, PREVIEW_LAYOUT = 4, PREVIEW_BLUR = 8 };

static unsigned visual_targets(const Setting *s)
{
    if (!s) return 0;
    switch (s->offset) {
        case offsetof(Config, icon_size): case offsetof(Config, max_size): case offsetof(Config, spacing):
        case offsetof(Config, margin): case offsetof(Config, roundness): case offsetof(Config, bounce_height):
            return PREVIEW_DOCK | PREVIEW_LAYOUT;
        case offsetof(Config, shadow): case offsetof(Config, magnify_range):
            return PREVIEW_DOCK;
        case offsetof(Config, blur):
            return PREVIEW_DOCK | PREVIEW_BAR | PREVIEW_BLUR;
        case offsetof(Config, tint): case offsetof(Config, refraction): case offsetof(Config, highlight):
            return PREVIEW_DOCK | PREVIEW_BAR;
        case offsetof(Config, mb_gap): case offsetof(Config, mb_group_gap): case offsetof(Config, mb_tray_gap): case offsetof(Config, mb_text):
            return PREVIEW_BAR | PREVIEW_LAYOUT;
        default: return 0;
    }
}

static void refresh_visual(unsigned targets)
{
    if (targets & PREVIEW_DOCK) dock_preview_refresh((targets & PREVIEW_LAYOUT) != 0, (targets & PREVIEW_BLUR) != 0);
    if (targets & PREVIEW_BAR) menubar_preview_refresh((targets & PREVIEW_LAYOUT) != 0, (targets & PREVIEW_BLUR) != 0);
}

static void clear_visual(bool restore)
{
    if (w.visual_timer && w.wnd) KillTimer(w.wnd, TIMER_VISUAL_PREVIEW);
    w.visual_timer = false;
    unsigned targets = visual_targets(w.visual_active);
    w.visual_request = w.visual_active = NULL;
    if (restore) refresh_visual(targets);
}

static void flush_visual(void)
{
    const Setting *s = w.visual_request;
    if (!w.u.down || !s) return;
    unsigned targets = visual_targets(s);
    if (!targets || (s == w.visual_active && w.visual_value == w.visual_active_value)) return;
    targets |= visual_targets(w.visual_active);
    w.visual_config = app.cfg;
    setting_put(&w.visual_config, s, w.visual_value);
    if (w.visual_config.max_size < w.visual_config.icon_size)
        w.visual_config.max_size = w.visual_config.icon_size;
    w.visual_active_value = w.visual_value;
    w.visual_active = s;
    refresh_visual(targets);
    trace("settings: slider preview %s", s->key);
}

static Rgba rgba(float r, float g, float b, float a) { Rgba c = { r, g, b, a }; return c; }
static Rgba rgb(float r, float g, float b) { return rgba(r, g, b, 1.f); }
static float S(float v) { return v * w.s; }
static float bar_height(void) { return S(w.compact ? BAR_COMPACT_H : BAR_H); }
static float fit_scale(float dpi_scale, RECT work)
{
    float width = (float)(work.right - work.left);
    float height = (float)(work.bottom - work.top);
    return fmaxf(0.25f, fminf(dpi_scale, fminf(width / MIN_W, height / MIN_H)));
}
static int px13(void) { return (int)lroundf(13.f * w.s); }

static void format_value(const Setting *s, float v, wchar_t *out, int cap)
{
    if (fabsf(v - roundf(v)) < 0.001f) swprintf(out, (size_t)cap, L"%d %hs", (int)roundf(v), s->unit);
    else swprintf(out, (size_t)cap, L"%.1f %hs", (double)v, s->unit);
    if (s->offset == offsetof(Config, glass_refresh) && v < 50.f) wcscpy(out, L"on changes");
}

static bool is_display(const Setting *s) { return s->offset == offsetof(Config, monitor); }
static bool is_color(const Setting *s)
{
    return s->type == SET_TEXT &&
           (s->offset == offsetof(Config, mb_date_color) ||
            s->offset == offsetof(Config, accent_color) ||
            (s->offset >= offsetof(Config, st_color) &&
             s->offset < offsetof(Config, st_color) + sizeof app.cfg.st_color));
}
static bool is_font(const Setting *s) { return s->offset == offsetof(Config, font); }
static bool is_edit(const Setting *s)
{
    return (s->type == SET_TEXT && !is_font(s) && !is_display(s) && !is_color(s)) ||
           (s->type == SET_FLOAT && s->step < 0.01f);
}
static bool is_wide(const Setting *s)
{
    return s->offset == offsetof(Config, lp_folders) || s->offset == offsetof(Config, lp_game_folders) || s->offset == offsetof(Config, sr_exclude) ||
           s->offset == offsetof(Config, mb_order) || s->offset == offsetof(Config, mb_date_template) ||
           s->offset == offsetof(Config, mb_solar_template);
}

static int enum_label(const Setting *s, int k, wchar_t *out, int cap)
{
    const wchar_t *p = s->labels;
    int i = 0;
    out[0] = 0;
    while (p && *p) {
        int n = 0;
        while (p[n] && p[n] != L'|') n++;
        if (i == k) {
            int m = n < cap - 1 ? n : cap - 1;
            wcsncpy(out, p, (size_t)m);
            out[m] = 0;
        }
        i++;
        p += n;
        if (*p == L'|') p++;
    }
    return i;
}

static int slot_of(int setting)
{
    for (int i = 0; i < w.ntext; i++)
        if (w.text_setting[i] == setting) return i;
    if (w.ntext >= MAX_TEXT) return -1;
    int k = w.ntext++;
    w.text_setting[k] = setting;
    w.text[k][0] = 0;
    return k;
}

static void apply(Config *c)
{
    if (c->max_size < c->icon_size) c->max_size = c->icon_size;
    app_set_config(c);
}

static void sync_field(int setting, int slot)
{
    if (w.u.focus == ID_FIELD0 + setting) return;
    const Setting *s = &kSettings[setting];
    if (s->type == SET_TEXT) {
        wcsncpy(w.text[slot], setting_text(&app.cfg, s), TEXT_CAP - 1);
        w.text[slot][TEXT_CAP - 1] = 0;
    } else {
        swprintf(w.text[slot], TEXT_CAP, L"%.4f", (double)setting_get(&app.cfg, s));
    }
}

static void commit_field(int setting, bool final)
{
    if (setting < 0 || setting >= kSettingCount) return;
    const Setting *s = &kSettings[setting];
    int slot = slot_of(setting);
    if (slot < 0) return;
    const wchar_t *buf = w.text[slot];
    Config cfg = app.cfg;
    if (s->type == SET_FLOAT) {
        if (!final) return;
        wchar_t *end = NULL;
        double v = wcstod(buf, &end);
        if (end == buf || v < s->lo || v > s->hi) { sync_field(setting, slot); return; }
        setting_put(&cfg, s, (float)v);
        apply(&cfg);
        return;
    }
    if (!wcscmp(buf, setting_text(&cfg, s))) {
        if (final && (s->offset == offsetof(Config, lp_folders) || s->offset == offsetof(Config, lp_game_folders))) launchpad_refresh();
        return;
    }
    setting_put_text(&cfg, s, buf);
    apply(&cfg);
    if (final && (s->offset == offsetof(Config, lp_folders) || s->offset == offsetof(Config, lp_game_folders))) launchpad_refresh();
}

static void stop(int id, float x, float y, float wide, float tall)
{
    if (id <= 0) return;
    if (w.nstop < FOCUS_CAP) {
        int n = w.nstop++;
        w.stops[n].id = id;
        w.stops[n].y = y;
        w.stops[n].h = tall;
        w.stops[n].body = w.body;
    }
    if (w.u.pressed && ui_inside(&w.u, x, y, wide, tall)) w.key_id = id;
}

static void outline(int id, float x, float y, float wide, float tall)
{
    if (w.key_id != id || id == w.u.focus) return;
    Rgba none = {0};
    canvas_rrect(w.u.c, x - S(2), y - S(2), wide + S(4), tall + S(4), S(UI_RADIUS_CONTROL + 2.f),
                 none, w.u.th.accent, fmaxf(1.f, S(1.5f)));
}

static void change_focus(int id)
{
    Ui *u = &w.u;
    if (u->focus >= ID_FIELD0 && u->focus != id) commit_field(u->focus - ID_FIELD0, true);
    w.key_id = id;
    u->focus = (id >= ID_FIELD0 || id == ID_QUERY) ? id : 0;
    w.last_focus = u->focus;
}

static void navigate_tab(int dir)
{
    int from = -1;
    for (int i = 0; i < w.nstop; i++) if (w.stops[i].id == w.key_id) { from = i; break; }
    int k = settings_next_focus(from, w.nstop, dir);
    if (k < 0) return;
    int id = w.stops[k].id;
    if (w.stops[k].body) {
        float y = w.stops[k].y, h = w.stops[k].h;
        if (y < bar_height() + S(4)) w.scroll = fmaxf(0.f, w.scroll + y - bar_height() - S(8));
        else if (y+h > w.cv.h-S(8)) w.scroll += y+h - w.cv.h + S(12);
    }
    change_focus(id);
}

static void select_group(int group)
{
    change_focus(0);
    w.group = group;
    w.query[0] = 0;
    w.scroll = 0.f;
    w.ntext = 0;
    w.place_msg[0] = 0;
}


static bool clicked(int id, bool inside)
{
    Ui *u = &w.u;
    if (w.key_id == id && !u->focus && (u->key == VK_RETURN || u->key == VK_SPACE)) {
        u->key = 0;
        return true;
    }
    if (inside) u->hot = id;
    if (inside && u->pressed && !u->consumed) u->active = id;
    if (u->released && u->active == id) {
        u->active = 0;
        if (inside && !u->consumed) { u->consumed = true; return true; }
    }
    return false;
}

static bool mac_switch(int id, float xr, float cy, bool on)
{
    Ui *u = &w.u;
    float ww = S(46), hh = S(22), x = xr - ww, y = cy - hh * .5f;
    stop(id, x, y, ww, hh);
    bool hover = ui_inside(u, x, y, ww, hh);
    bool hit = clicked(id, hover);
    bool pressed = u->active == id && u->down;
    float lit = ui_state_motion(u, id, hit ? !on : on);
    Rgba off = u->th.dark ? rgba(1.f, 1.f, 1.f, hover ? .24f : .18f)
                         : rgba(.14f, .18f, .26f, hover ? .24f : .17f);
    Rgba accent = u->th.accent;
    Rgba track = rgba(off.r + (accent.r - off.r) * lit, off.g + (accent.g - off.g) * lit,
                      off.b + (accent.b - off.b) * lit, off.a + (accent.a - off.a) * lit);
    canvas_rrect(u->c, x, y, ww, hh, hh * .5f, track, track, 0.f);
    float inset = S(2.f), h = hh - 2.f * inset, width = S(pressed ? 30.f : 26.f);
    float kx = x + inset + (ww - 2.f * inset - width) * lit;
    canvas_rrect_shadow(u->c, kx, y + inset, width, h, h * .5f, S(3), S(1), .24f);
    canvas_rrect(u->c, kx, y + inset, width, h, h * .5f, rgb(1.f, 1.f, 1.f),
                 rgba(.09f, .12f, .20f, .08f), S(.65f));
    outline(id, x, y, ww, hh);
    return hit;
}

static float button_w(const wchar_t *text, const wchar_t *glyph, float minw)
{
    float tw = text ? ui_text_w(text, px13(), FW_NORMAL) : 0.f;
    return fmaxf(minw, tw + (glyph ? S(text ? 34.f : 26.f) : S(24)));
}

static bool mac_button(int id, float x, float cy, const wchar_t *text, const wchar_t *glyph, bool primary, float minw)
{
    Ui *u = &w.u;
    float ww = button_w(text, glyph, minw), hh = S(24), y = cy - hh * 0.5f;
    stop(id, x, y, ww, hh);
    bool inside = ui_inside(u, x, y, ww, hh);
    bool hit = clicked(id, inside);
    Rgba fill, edge, tc;
    if (primary) { fill = u->th.accent; edge = fill; tc = u->th.on_accent; }
    else if (u->th.dark) { fill = rgba(1.f, 1.f, 1.f, 0.14f); edge = rgba(1.f, 1.f, 1.f, 0.05f); tc = u->th.text; }
    else { fill = rgb(1.f, 1.f, 1.f); edge = rgba(0.f, 0.f, 0.f, 0.14f); tc = u->th.text; }
    if (u->active == id && inside) { fill.r *= 0.88f; fill.g *= 0.88f; fill.b *= 0.88f; }
    if (!u->th.dark && !primary) canvas_rrect_shadow(u->c, x, y, ww, hh, S(UI_RADIUS_CONTROL), S(2), S(0.5f), 0.10f);
    canvas_rrect(u->c, x, y, ww, hh, S(UI_RADIUS_CONTROL), fill, edge, S(0.75f));
    if (glyph) ui_draw_glyph(u->c, glyph, text ? x + S(14) : x + ww * 0.5f, cy, (int)lroundf(S(13)), tc);
    if (text) ui_draw_text(u->c, text, glyph ? x + S(26) : x + ww * 0.5f, cy, px13(), FW_NORMAL, tc,
                           glyph ? UI_LEFT : UI_CENTER, 0.f);
    outline(id, x, y, ww, hh);
    return hit;
}

static bool mac_popup(int id, float xr, float cy, const wchar_t *text, const Rgba *swatch, RECT *screen)
{
    Ui *u = &w.u;
    float tw = ui_text_w(text, px13(), FW_NORMAL);
    float sw_pad = swatch ? S(20) : 0.f;
    float ww = fminf(tw + S(32) + sw_pad, S(240)), hh = S(24), x = xr - ww, y = cy - hh * 0.5f;
    stop(id, x, y, ww, hh);
    bool inside = ui_inside(u, x, y, ww, hh);
    bool hit = clicked(id, inside);
    bool hover = inside || u->active == id;
    Rgba bg = u->th.dark ? rgba(1.f, 1.f, 1.f, hover ? 0.12f : 0.f)
                         : rgba(0.f, 0.f, 0.f, hover ? 0.065f : 0.f);
    if (hover) canvas_rrect(u->c, x, y, ww, hh, S(UI_RADIUS_CONTROL), bg, bg, 0.f);
    if (swatch) {
        float sr = S(6.5f), sx = x + S(11);
        canvas_rrect(u->c, sx - sr, cy - sr, 2.f * sr, 2.f * sr, sr, *swatch, u->th.sep, fmaxf(1.f, S(0.75f)));
    }
    ui_draw_text(u->c, text, x + ww - S(24), cy, px13(), FW_NORMAL, u->th.text2, UI_RIGHT, ww - S(32) - sw_pad);
    ui_draw_glyph(u->c, GL_UPDOWN, x + ww - S(12), cy, (int)lroundf(S(12)), u->th.text2);
    if (hit && screen) {
        POINT a = { (LONG)x, (LONG)y }, b = { (LONG)(x + ww), (LONG)(y + hh) };
        ClientToScreen(w.wnd, &a);
        ClientToScreen(w.wnd, &b);
        screen->left = a.x; screen->top = a.y; screen->right = b.x; screen->bottom = b.y;
    }
    outline(id, x, y, ww, hh);
    return hit;
}

static bool mac_slider(int id, float x, float cy, float ww, float *t)
{
    Ui *u = &w.u;
    float inset = S(13.f), travel = fmaxf(1.f, ww - 2.f * inset);
    float start = x + inset, hit_h = S(26.f), y = cy - hit_h * .5f;
    stop(id, x, y, ww, hit_h);
    bool inside = ui_inside(u, x - S(4), y, ww + S(8), hit_h);
    if (inside) u->hot = id;
    float v = fminf(1.f, fmaxf(0.f, *t));
    if (inside && u->pressed && !u->consumed) {
        u->active = id;
        u->consumed = true;
        float offset = u->mx - (start + travel * v);
        w.slider_grab = fabsf(offset) <= S(10.f) ? offset : 0.f;
    }
    bool commit = settings_slider_pointer(u->active == id, u->down, u->released,
                                          u->mx - w.slider_grab, start, travel, v, &v);
    if (w.key_id == id && !u->focus && !u->down) {
        int i = id - ID_CTRL0;
        if (i >= 0 && i < kSettingCount) {
            const Setting *s = &kSettings[i];
            float delta = s->hi > s->lo ? s->step / (s->hi - s->lo) : 0.f;
            float next = v;
            switch (u->key) {
            case VK_LEFT: case VK_DOWN: next -= delta; break;
            case VK_RIGHT: case VK_UP: next += delta; break;
            case VK_HOME: next = 0.f; break;
            case VK_END: next = 1.f; break;
            default: break;
            }
            if (next != v) { v = fminf(1.f, fmaxf(0.f, next)); commit = true; u->key = 0; }
        }
    }
    if (u->active == id && u->released) u->active = 0;
    bool dragging = u->active == id && u->down;
    float th = S(4.f), center = start + travel * v;
    Rgba tr = u->th.dark ? rgba(1.f, 1.f, 1.f, .17f) : rgba(.14f, .18f, .26f, .17f);
    canvas_rrect(u->c, x, cy - th * .5f, ww, th, th * .5f, tr, tr, 0.f);
    canvas_rrect(u->c, x, cy - th * .5f, center - x, th, th * .5f, u->th.accent, u->th.accent, 0.f);
    float knob_w = S(dragging ? 30.f : 26.f), knob_h = S(dragging ? 18.f : 16.f);
    float kx = center - knob_w * .5f, ky = cy - knob_h * .5f;
    canvas_rrect_shadow(u->c, kx, ky, knob_w, knob_h, knob_h * .5f, S(2.5f), S(.8f), .22f);
    canvas_rrect(u->c, kx, ky, knob_w, knob_h, knob_h * .5f, rgb(1.f, 1.f, 1.f),
                 rgba(.09f, .12f, .20f, .14f), S(.75f));
    outline(id, x, y, ww, hit_h);
    *t = v;
    return commit;
}

static float row_control_width(const Setting *s)
{
    if (is_wide(s)) return 0.f;
    if (is_edit(s)) return s->type == SET_TEXT ? 220.f : 140.f;
    if (is_font(s) || is_color(s) || is_display(s) || s->type == SET_ENUM) return 240.f;
    if (s->type == SET_BOOL) return 46.f;
    return 264.f;
}

static bool row_stacked(const Setting *s, float bw)
{
    return w.compact || is_wide(s) || s->offset == offsetof(Config, weather_place) ||
           ui_text_w(s->title, px13(), FW_NORMAL) > bw - S(42.f + row_control_width(s));
}

static int row_title(const Setting *s, float x, float y, float available, bool paint)
{
    const wchar_t *text = s->title;
    if (ui_text_w(text, px13(), FW_NORMAL) <= available) {
        if (paint) ui_draw_text(w.u.c, text, x, y, px13(), FW_NORMAL,
                                w.u.th.text, UI_LEFT, available);
        return 1;
    }
    int lines = 0;
    while (*text) {
        wchar_t line[160];
        size_t n = 0, last_space = 0;
        while (text[n] && n + 1 < ARRAYSIZE(line)) {
            if (text[n] == L' ') last_space = n;
            line[n] = text[n];
            line[n + 1] = 0;
            if (n && ui_text_w(line, px13(), FW_NORMAL) > available) {
                if (last_space) n = last_space;
                break;
            }
            n++;
        }
        line[n] = 0;
        if (paint) ui_draw_text(w.u.c, line, x, y + S(17.f * lines), px13(), FW_NORMAL,
                                w.u.th.text, UI_LEFT, available);
        lines++;
        text += n;
        while (*text == L' ') text++;
    }
    return lines;
}

static float row_height(const Setting *s, float bw)
{
    if (!row_stacked(s, bw)) return ROW_H;
    float wraps = 17.f * (row_title(s, 0.f, 0.f, bw - S(2.f * UI_INSET_TEXT), false) - 1);
    if (s->offset == offsetof(Config, weather_place)) return 94.f + wraps;
    return (is_wide(s) ? 76.f : 67.f) + wraps;
}

static void draw_row(int i, float bx, float y, float bw)
{
    Ui *u = &w.u;
    const Setting *s = &kSettings[i];
    float xl = bx + S(UI_INSET_TEXT), xr = bx + bw - S(UI_INSET_TEXT);
    bool stacked = row_stacked(s, bw);
    float label_width = stacked ? xr - xl : xr - xl - S(14.f + row_control_width(s));
    int lines = row_title(s, xl, y + S(ROW_H * .5f), label_width, true);
    float cy = y + S(stacked ? 47.f + 17.f * (lines - 1) : ROW_H * .5f);
    int px = px13();
    Config cfg = app.cfg;
    float v = setting_get(&cfg, s);

    if (is_font(s)) {
        const wchar_t *value = setting_text(&cfg, s);
        const wchar_t *label = !value[0] || !_wcsicmp(value, L"auto") ? L"Automatic" : value;
        RECT anchor;
        if (mac_popup(ID_CTRL0 + i, xr + S(6), cy, label, NULL, &anchor)) {
            w.act = ACT_FONT;
            w.act_setting = i;
            w.act_anchor = anchor;
        }
    } else if (is_color(s)) {
        const wchar_t *value = setting_text(&cfg, s);
        COLORREF color;
        bool custom = config_color(value, &color);
        Rgba swatch = custom ? rgb((float)GetRValue(color) / 255.f, (float)GetGValue(color) / 255.f,
                                   (float)GetBValue(color) / 255.f)
                             : s->offset == offsetof(Config, accent_color) ? w.u.th.select
                             : w.u.th.text2;
        RECT a;
        if (mac_popup(ID_CTRL0 + i, xr + S(6), cy, custom ? value : L"Automatic", &swatch, &a)) {
            w.act = ACT_COLOR;
            w.act_setting = i;
            w.act_anchor = a;
        }
    } else if (is_display(s)) {
        const wchar_t *device = cfg.monitor;
        const wchar_t *label = L"Primary display";
        wchar_t name[64];
        if (_wcsnicmp(device, L"\\\\.\\DISPLAY", 11) == 0 && display_selected_available()) {
            swprintf(name, ARRAYSIZE(name), L"Display %ls", device + 11);
            label = name;
        } else if (*device && _wcsicmp(device, L"primary") != 0) {
            label = display_selected_available() ? device : L"Primary (saved display unavailable)";
        }
        RECT a;
        if (mac_popup(ID_CTRL0 + i, xr + S(6), cy, label, NULL, &a)) {
            w.act = ACT_DISPLAY;
            w.act_anchor = a;
        }
    } else if (s->type == SET_BOOL) {
        if (mac_switch(ID_CTRL0 + i, xr, cy, v >= 0.5f)) {
            setting_put(&cfg, s, v >= 0.5f ? 0.f : 1.f);
            apply(&cfg);
        }
    } else if (s->type == SET_ENUM) {
        wchar_t label[64];
        enum_label(s, (int)(v + 0.5f), label, 64);
        RECT a;
        if (mac_popup(ID_CTRL0 + i, xr + S(6), cy, label, NULL, &a)) {
            w.act = ACT_ENUM;
            w.act_setting = i;
            w.act_anchor = a;
        }
    } else if (is_edit(s)) {
        int slot = slot_of(i);
        if (slot < 0) return;
        sync_field(i, slot);
        bool place = s->offset == offsetof(Config, weather_place);
        float fw, fx, fy;
        if (is_wide(s)) { fx = xl; fw = xr - xl; fy = cy - S(12); }
        else if (place) { fx = xl; fw = xr - xl - S(60); fy = cy - S(12); }
        else { fw = fminf(xr - xl, s->type == SET_TEXT ? S(220) : S(140)); fx = xr - fw; fy = cy - S(12); }
        if (s->offset == offsetof(Config, lp_folders) || s->offset == offsetof(Config, lp_game_folders)) {
            float bwid = button_w(L"Add Folder\x2026", GL_FOLDER, 0.f);
            fw -= bwid + S(8);
            if (mac_button(s->offset == offsetof(Config, lp_game_folders) ? ID_ADDGAMEFOLDER : ID_ADDFOLDER, xr - bwid, fy + S(12),
                           L"Add Folder\x2026", GL_FOLDER, false, 0.f)) {
                w.act = ACT_ADD_FOLDER;
                w.act_setting = i;
            }
        }
        const wchar_t *ph = s->type == SET_TEXT ? L"" : L"0.0000";
        stop(ID_FIELD0 + i, fx, fy, fw, S(24));
        bool enter = ui_text_field(u, ID_FIELD0 + i, fx, fy, fw, S(24), w.text[slot], TEXT_CAP, ph, NULL, false);
        if (s->type == SET_TEXT && s->offset != offsetof(Config, mb_order) && u->focus == ID_FIELD0 + i) commit_field(i, false);
        if (enter) {
            commit_field(i, true);
            if (place) w.act = ACT_FIND;
        }
        if (place) {
            if (mac_button(ID_FIND, xr - S(52), cy, L"Find", NULL, false, S(52))) w.act = ACT_FIND;
            const wchar_t *msg = w.place_msg[0] ? w.place_msg
                                 : L"Type a city and press Find, or enter latitude and longitude.";
            ui_draw_text(u->c, msg, xl, cy + S(25.f), (int)lroundf(S(11.5f)), FW_NORMAL, u->th.text2, UI_LEFT, xr - xl);
        }
    } else {
        wchar_t val[64];
        float vw = S(74), sw = stacked ? fmaxf(S(50), (xr-xl) - S(90)) : S(180), sx = xr - vw - sw - S(10);
        float t = (s->hi > s->lo) ? (v - s->lo) / (s->hi - s->lo) : 0.f;
        bool commit = mac_slider(ID_CTRL0 + i, sx, cy, sw, &t);
        float nv = s->lo + roundf(t * (s->hi - s->lo) / s->step) * s->step;
        nv = fminf(s->hi, fmaxf(s->lo, nv));
        if (u->down && u->active == ID_CTRL0 + i && visual_targets(s)) {
            w.visual_request = s;
            w.visual_value = nv;
        }
        format_value(s, nv, val, 64);
        ui_draw_text(u->c, val, xr, cy, px, FW_NORMAL, u->th.text2, UI_RIGHT, 0.f);
        if (commit && fabsf(nv - v) > s->step * .25f) {
            w.slider_setting = s;
            w.slider_value = nv;
            if (!u->released && GetEnvironmentVariableW(L"DOCK_TRACE", NULL, 0)) {
                POINT from = {(LONG)lroundf(sx + sw * .25f), (LONG)lroundf(cy)};
                POINT to = {(LONG)lroundf(sx + sw * .75f), from.y};
                ClientToScreen(w.wnd, &from);
                ClientToScreen(w.wnd, &to);
                trace("settings: slider %s track %ld %ld %ld", s->key, from.x, to.x, from.y);
            }
        }
    }
}

static void card(float x, float y, float wide, float tall)
{
    Ui *u = &w.u;
    Rgba fill = u->th.dark ? rgba(1.f, 1.f, 1.f, .055f) : rgb(1.f, 1.f, 1.f);
    Rgba edge = u->th.dark ? rgba(1.f, 1.f, 1.f, .07f) : rgba(0.f, 0.f, 0.f, .06f);
    if (!u->th.dark) canvas_rrect_shadow(u->c, x, y, wide, tall, S(UI_RADIUS_CARD), S(6), S(1.5f), .06f);
    canvas_rrect(u->c, x, y, wide, tall, S(UI_RADIUS_CARD), fill, edge, fmaxf(1.f, S(.75f)));
}

static float draw_settings_box(float bx, float y, float bw, int part, const wchar_t *heading, int group, bool searching, int *matched)
{
    wchar_t crumb[128];
    const wchar_t *search_group = kGroupTitles[group];
    if (searching && heading) {
        swprintf(crumb, ARRAYSIZE(crumb), L"%ls  /  %ls", kGroupTitles[group], heading);
        search_group = crumb;
    }
    int rows[64], n = 0;
    for (int i = 0; i < kSettingCount && n < 64; i++) {
        const Setting *s = &kSettings[i];
        if (!setting_applies(&app.cfg, s)) continue;
        if (!stats_has_nv() && (s->offset == offsetof(Config, st_gpu_temp) || s->offset == offsetof(Config, st_color[5]))) continue;
        if (s->group == group && (part < 0 || settings_section(s->section, s->key, group == GROUP_WEATHER) == part) &&
            (!searching || settings_match(w.query, s->title, search_group, s->key))) rows[n++] = i;
    }
    bool startup = group == GROUP_BEHAVIOUR &&
                   (!searching || settings_match(w.query, L"Start " APP_NAME L" with Windows", search_group, "startup"));
    bool sample = part == 3 && group == GROUP_MENUBAR &&
                  (!searching || settings_match(w.query, L"Preview notification banner", search_group, "notice_preview"));
    bool tray_copy = part == 2 && group == GROUP_MENUBAR &&
                     (!searching || settings_match(w.query, L"Copy Tray Diagnostics", search_group, "tray_diagnostics"));
    bool icons = group == GROUP_LOOK &&
                 (!searching || settings_match(w.query, L"Open custom icon folder", search_group, "custom_icons"));
    if (matched && icons) (*matched)++;
    if (matched) *matched += n + (startup ? 1 : 0) + (sample ? 1 : 0) + (tray_copy ? 1 : 0);
    if (!n && !startup && !sample && !tray_copy && !icons) return y;
    if (heading || searching) {
        const wchar_t *title = searching ? search_group : heading;
        ui_draw_text(w.u.c, title, bx + S(UI_INSET_TEXT), y + S(9), px13(),
                     FW_SEMIBOLD, w.u.th.text, UI_LEFT, bw - S(20));
        y += S(26);
    }
    float h = 0.f;
    for (int k = 0; k < n; k++) h += S(row_height(&kSettings[rows[k]], bw));
    if (startup) h += S(ROW_H);
    if (sample) h += S(ROW_H);
    if (tray_copy || icons) h += S(ROW_H);
    card(bx, y, bw, h);
    float ry = y;
    for (int k = 0; k < n; k++) {
        if (k) ui_separator(&w.u, bx + S(UI_INSET_TEXT), ry, bw - S(2.f * UI_INSET_TEXT));
        draw_row(rows[k], bx, ry, bw);
        ry += S(row_height(&kSettings[rows[k]], bw));
    }
    if (startup) {
        if (n) ui_separator(&w.u, bx + S(UI_INSET_TEXT), ry, bw - S(2.f * UI_INSET_TEXT));
        ui_draw_text(w.u.c, L"Start " APP_NAME L" with Windows", bx + S(UI_INSET_TEXT), ry + S(ROW_H * .5f), px13(), FW_NORMAL, w.u.th.text, UI_LEFT, 0.f);
        bool on = app_startup_enabled();
        if (mac_switch(ID_STARTUP, bx + bw - S(UI_INSET_TEXT), ry + S(ROW_H * .5f), on)) app_set_startup(!on);
    }
    if (sample) {
        if (n) ui_separator(&w.u, bx + S(UI_INSET_TEXT), ry, bw - S(2.f * UI_INSET_TEXT));
        if (mac_button(ID_NOTICE_PREVIEW, bx + S(UI_INSET_TEXT), ry + S(ROW_H * .5f), L"Preview Notification", NULL, false, 0.f))
            w.act = ACT_NOTICE_PREVIEW;
        ry += S(ROW_H);
    }
    if (icons) {
        if (n) ui_separator(&w.u, bx + S(UI_INSET_TEXT), ry, bw - S(2.f * UI_INSET_TEXT));
        if (mac_button(ID_ICON_FOLDER, bx + S(UI_INSET_TEXT), ry + S(ROW_H * .5f), L"Open custom icon folder", GL_FOLDER, false, 0.f))
            w.act = ACT_ICON_FOLDER;
    }
    if (tray_copy) {
        if (n || sample) ui_separator(&w.u, bx + S(UI_INSET_TEXT), ry, bw - S(2.f * UI_INSET_TEXT));
        const wchar_t *label = w.tray_copy > 0 ? L"Copy Tray Diagnostics (copied)" :
                               w.tray_copy < 0 ? L"Copy Tray Diagnostics (retry)" : L"Copy Tray Diagnostics";
        if (mac_button(ID_TRAY_COPY, bx + S(UI_INSET_TEXT), ry + S(ROW_H * .5f), label, NULL, false, 0.f)) w.act = ACT_TRAY_COPY;
    }
    return y + h + S(24);
}

static float draw_settings_group(float x, float y, float width, int group, bool searching, int *matched)
{
    static const wchar_t *const menu[] = { L"Layout and appearance", L"Menu bar items", L"Windows tray", L"Notifications" };
    static const wchar_t *const weather[] = { L"Date and time", L"Weather" };
    const wchar_t *const *headings = group == GROUP_MENUBAR ? menu : group == GROUP_WEATHER ? weather : NULL;
    if (!headings) return draw_settings_box(x, y, width, -1, NULL, group, searching, matched);
    int count = group == GROUP_MENUBAR ? ARRAYSIZE(menu) : ARRAYSIZE(weather);
    for (int i = 0; i < count; i++) y = draw_settings_box(x, y, width, i, headings[i], group, searching, matched);
    return y;
}

static void move_app(int dir)
{
    int sel = w.app_sel, to = sel + dir;
    if (sel < 0 || to < 0 || to >= app.napps) return;
    int entries[APP_MAX_ITEMS];
    for (int i = 0; i < app.napps; i++) entries[i] = app.apps[i].entry;
    int t = entries[sel];
    entries[sel] = entries[to];
    entries[to] = t;
    if (config_reorder(app.cfg_path, entries, app.napps)) app_reload();
    w.app_sel = to;
}

static void remove_app(void)
{
    int sel = w.app_sel;
    if (sel < 0 || sel >= app.napps) return;
    const AppEntry *item = &app.apps[sel];
    bool ok = item->separator ? config_separator(app.cfg_path, item->entry, true)
                              : config_unpin(app.cfg_path, item->path);
    if (ok) app_reload();
    if (w.app_sel >= app.napps) w.app_sel = app.napps - 1;
}

static float draw_apps(float bx, float y, float bw)
{
    Ui *u = &w.u;
    ui_draw_text(u->c, L"The apps kept in the dock, in order. You can also drag icons in the dock itself.",
                 bx + S(2), y + S(8), (int)lroundf(S(12)), FW_NORMAL, u->th.text2, UI_LEFT, bw);
    y += S(24);
    float rh = S(34), h = fmaxf(1.f, (float)app.napps) * rh;
    card(bx, y, bw, h);
    for (int i = 0; i < app.napps; i++) {
        const AppEntry *e = &app.apps[i];
        float ry = y + (float)i * rh;
        bool sel = i == w.app_sel;
        stop(ID_APP0 + i, bx + S(4), ry + S(2), bw - S(8), rh - S(4));
        bool inside = ui_inside(u, bx, ry, bw, rh);
        if (clicked(ID_APP0 + i, inside)) w.app_sel = i;
        if (sel) canvas_rrect(u->c, bx + S(4), ry + S(2), bw - S(8), rh - S(4), S(UI_RADIUS_CONTROL), u->th.accent, u->th.accent, 0.f);
        else if (i && i - 1 != w.app_sel) ui_separator(u, bx + S(UI_INSET_TEXT), ry, bw - S(2.f * UI_INSET_TEXT));
        Rgba tc = sel ? u->th.on_accent : u->th.text, t2 = sel ? tc : u->th.text2;
        outline(ID_APP0 + i, bx + S(6), ry + S(4), bw - S(12), rh - S(8));
        if (e->separator) {
            ui_draw_text(u->c, L"Separator", bx + S(UI_INSET_TEXT), ry + rh * 0.5f, px13(), FW_NORMAL, t2, UI_LEFT, 0.f);
            continue;
        }
        const wchar_t *name = e->label[0] ? e->label : e->path;
        float nw = ui_draw_text(u->c, name, bx + S(UI_INSET_TEXT), ry + rh * 0.5f, px13(), FW_NORMAL, tc, UI_LEFT, bw * 0.45f);
        ui_draw_text(u->c, e->path, bx + S(UI_INSET_TEXT) + nw + S(10), ry + rh * 0.5f, (int)lroundf(S(11.5f)), FW_NORMAL, t2,
                     UI_LEFT, bw - nw - S(38));
    }
    if (!app.napps)
        ui_draw_text(u->c, L"No apps are kept in the dock.", bx + S(UI_INSET_TEXT), y + rh * 0.5f, px13(), FW_NORMAL, u->th.text2, UI_LEFT, 0.f);
    y += h + S(12);
    float x = bx, cy = y + S(12);
    if (mac_button(ID_APP_ADD, x, cy, L"Add App\x2026", GL_ADD, false, 0.f)) w.act = ACT_ADD_APP;
    x += button_w(L"Add App\x2026", GL_ADD, 0.f) + S(8);
    if (w.app_sel >= 0 && w.app_sel < app.napps && mac_button(ID_APP_DEL, x, cy, NULL, GL_MINUS, false, S(30))) remove_app();
    x += S(38);
    if (w.app_sel > 0 && w.app_sel < app.napps && mac_button(ID_APP_UP, x, cy, NULL, GL_UP, false, S(30))) move_app(-1);
    x += S(38);
    if (w.app_sel >= 0 && w.app_sel+1 < app.napps && mac_button(ID_APP_DOWN, x, cy, NULL, GL_DOWN, false, S(30))) move_app(1);
    x += S(44);
    if (app.napps < APP_MAX_ITEMS && mac_button(ID_APP_SEPARATOR, x, cy, L"Add Separator", NULL, false, 0.f))
        w.act = ACT_ADD_SEPARATOR;
    int sel = w.app_sel;
    if (sel < 0 || sel >= app.napps || app.apps[sel].separator) return y + S(42);
    y += S(32);
    x = bx;
    cy = y + S(12);
    const wchar_t *title = L"Choose Icon\x2026";
    if (mac_button(ID_APP_ICON, x, cy, title, NULL, false, 0.f)) w.act = ACT_CHOOSE_ICON;
    if (app.apps[sel].icon_file[0]) {
        x += button_w(title, NULL, 0.f) + S(8);
        if (mac_button(ID_APP_ICON_RESET, x, cy, L"Use Default Icon", NULL, false, 0.f)) w.act = ACT_RESET_ICON;
    }
    return y + S(42);
}


static void group_icon(int group, float cx, float cy, float size)
{
    static const struct { const wchar_t *glyph; COLORREF color; } icons[GROUP_COUNT] = {
        { GL_BRUSH, RGB(10, 132, 255) }, { GL_DROP, RGB(50, 173, 230) }, { GL_ZOOM, RGB(94, 92, 230) },
        { GL_SPARKLE, RGB(175, 82, 222) }, { GL_POINTER, RGB(142, 142, 147) }, { GL_ROWS, RGB(72, 72, 74) },
        { GL_W_SUNCLOUD, RGB(0, 145, 255) }, { GL_CORNERS, RGB(255, 149, 0) }, { GL_APPS, RGB(255, 55, 95) },
        { GL_ROCKET, RGB(255, 69, 58) }, { GL_CHART, RGB(40, 180, 80) }, { GL_SEARCH, RGB(99, 99, 102) }
    };
    Ui *u = &w.u;
    COLORREF c = icons[group].color;
    Rgba fill = rgb(GetRValue(c) / 255.f, GetGValue(c) / 255.f, GetBValue(c) / 255.f);
    float side = S(size);
    u->c->smooth = true;
    canvas_rrect_shadow(u->c, cx - side * .5f, cy - side * .5f, side, side, side * .28f, side * .12f, side * .04f, .22f);
    canvas_rrect(u->c, cx - side * .5f, cy - side * .5f, side, side, side * .28f, fill,
                 rgba(1.f, 1.f, 1.f, .22f), S(.75f));
    u->c->smooth = false;
    ui_draw_glyph(u->c, icons[group].glyph, cx, cy, (int)lroundf(side * .62f), rgb(1.f, 1.f, 1.f));
}

static float draw_hero(float x, float y, float wide)
{
    static const wchar_t *const about[GROUP_COUNT] = {
        L"Style, theme, size and position of the Dock.",
        L"Blur, tint and refraction of the Liquid Glass material.",
        L"How icons grow under the pointer.",
        L"How menus, panels and the Dock move.",
        L"Hiding, startup and everyday actions.",
        L"Items, layout and notifications of the top bar.",
        L"Date formats and the weather forecast.",
        L"Actions for each corner of the screen.",
        L"The apps kept in the Dock and their order.",
        L"Folders and layout of the app launcher.",
        L"Processor, memory, graphics and network meters.",
        L"What the launcher searches and how.",
    };
    Ui *u = &w.u;
    float tall = S(76), text_x = x + S(72);
    card(x, y, wide, tall);
    group_icon(w.group, x + S(38), y + tall * .5f, 44.f);
    ui_draw_text(u->c, kGroupTitles[w.group], text_x, y + S(29), (int)lroundf(S(15)), FW_SEMIBOLD,
                 u->th.text, UI_LEFT, x + wide - text_x - S(UI_INSET_TEXT));
    ui_draw_text(u->c, about[w.group], text_x, y + S(49), (int)lroundf(S(12)), FW_NORMAL,
                 u->th.text2, UI_LEFT, x + wide - text_x - S(UI_INSET_TEXT));
    return y + tall + S(24);
}

static void traffic_light(int id, float cx, float cy, Rgba col, const wchar_t *glyph, bool group_hover, bool enabled)
{
    Ui *u = &w.u;
    float r = S(6);
    bool inside = enabled && ui_inside(u, cx - r - S(2), cy - r - S(2), 2.f * r + S(4), 2.f * r + S(4));
    if (enabled && clicked(id, inside)) w.act = id == ID_CLOSE ? ACT_CLOSE : ACT_MIN;
    Rgba fill = (w.active && enabled) ? col : (u->th.dark ? rgba(1.f, 1.f, 1.f, 0.18f) : rgba(0.f, 0.f, 0.f, 0.14f));
    canvas_rrect(u->c, cx - r, cy - r, 2.f * r, 2.f * r, r, fill, rgba(0.f, 0.f, 0.f, 0.12f), S(0.5f));
    if (group_hover && enabled && glyph) {
        int gpx = (int)lroundf(S(8));
        int dia = (int)lroundf(2.f * r);
        if ((gpx & 1) != (dia & 1)) gpx += (gpx > 6 ? -1 : 1);
        ui_draw_glyph_centered(u->c, glyph, roundf(cx), roundf(cy), gpx, rgba(0.f, 0.f, 0.f, 0.6f));
    }
}

static void search_field(float x, float y, float wide)
{
    ui_text_field(&w.u, ID_QUERY, x, y, wide, S(30), w.query, ARRAYSIZE(w.query),
                  w.compact ? L"Search settings  (Ctrl+F)" : L"Search", GL_SEARCH, false);
}

static void draw_sidebar(float H)
{
    Ui *u = &w.u;
    float SW = S(SIDE_W), inset = S(8), pw = SW - inset, ph = H - 2.f * inset;
    Rgba bg = u->th.dark ? rgb(0.149f, 0.153f, 0.165f) : rgb(0.992f, 0.992f, 0.996f);
    Rgba edge = u->th.dark ? rgba(1.f, 1.f, 1.f, .09f) : rgba(0.f, 0.f, 0.f, .07f);
    canvas_rrect_shadow(u->c, inset, inset, pw, ph, S(UI_RADIUS_TRAY), S(14), S(3), u->th.dark ? .30f : .09f);
    canvas_rrect(u->c, inset, inset, pw, ph, S(UI_RADIUS_TRAY), bg, edge, fmaxf(1.f, S(.75f)));

    bool hover = ui_inside(u, S(16), S(16), S(60), S(22));
    traffic_light(ID_CLOSE, S(26), S(27), rgb(1.f, 0.37f, 0.34f), GL_CLOSE, hover, true);
    traffic_light(ID_MIN, S(46), S(27), rgb(1.f, 0.74f, 0.18f), GL_MINUS, hover, true);

    float y = S(90), rh = S(29);
    for (int g = 0; g < GROUP_COUNT; g++) {
        if (g == GROUP_BEHAVIOUR || g == GROUP_APPS) y += S(12);
        float x = S(16), wdt = SW - S(24);
        bool inside = ui_inside(u, x, y, wdt, rh);
        stop(ID_SIDE0 + g, x, y, wdt, rh);
        if (clicked(ID_SIDE0 + g, inside) && (g != w.group || w.query[0])) {
            select_group(g);
            w.key_id = ID_SIDE0 + g;
            u->again = true;
        }
        bool sel = g == w.group && !w.query[0];
        if (sel) canvas_rrect(u->c, x, y, wdt, rh, S(UI_RADIUS_CONTROL), u->th.accent, u->th.accent, 0.f);
        else if (inside) canvas_rrect(u->c, x, y, wdt, rh, S(UI_RADIUS_CONTROL), u->th.hover, u->th.hover, 0.f);
        group_icon(g, x + S(18), y + rh * 0.5f, 20.f);
        ui_draw_text(u->c, kGroupTitles[g], x + S(36), y + rh * 0.5f, px13(), FW_NORMAL,
                     sel ? u->th.on_accent : u->th.text, UI_LEFT, wdt - S(44));
        if (!sel) outline(ID_SIDE0 + g, x, y, wdt, rh);
        y += rh + S(1);
    }

    float by = H - S(32), bw = SW - S(32);
    if (mac_button(ID_EDITINI, S(20), by, L"Open dock.ini", GL_FILE, false, bw)) w.act = ACT_EDITINI;
    if (mac_button(ID_DEFAULTS, S(20), by - S(30), L"Restore Defaults", GL_UNDO, false, bw)) w.act = ACT_DEFAULTS;
}


static void frame(void)
{
    if (!w.wnd) return;
    RECT rc;
    GetClientRect(w.wnd, &rc);
    int W = rc.right - rc.left, H = rc.bottom - rc.top;
    if (W <= 0 || H <= 0) return;
    if ((w.cv.w != W || w.cv.h != H) && !canvas_resize(&w.cv, W, H)) return;

    Ui *u = &w.u;
    u->c = &w.cv;
    u->s = w.s;
    ui_theme(&u->th, app.dark);
    u->animate_controls = true;
    u->again = false;
    u->consumed = false;
    u->hot = 0;

    Rgba bg = u->th.dark ? rgb(0.106f, 0.108f, 0.118f) : rgb(0.949f, 0.949f, 0.965f);
    canvas_fill_rect(&w.cv, 0.f, 0.f, (float)W, (float)H, bg);
    w.act = ACT_NONE;
    w.visual_request = NULL;

    w.compact = settings_compact((float)W/w.s, (float)H/w.s);
    w.nstop = 0;
    w.body = false;
    float SW = w.compact ? 0.f : S(SIDE_W), margin = S(w.compact ? 16.f : 28.f), bar = bar_height();
    float room = (float)W - SW - 2.f * margin;
    float bw = fminf(room, S(PAGE_W)), x0 = SW + margin + (room - bw) * .5f;
    float find_x = w.compact ? x0 : S(20), find_y = w.compact ? S(46) : S(48);
    float find_w = w.compact ? bw : S(SIDE_W) - S(32);
    float real_my = u->my;
    wchar_t prior[128]; wcscpy(prior, w.query);
    search_field(find_x, find_y, find_w);
    stop(ID_QUERY, find_x, find_y, find_w, S(30));
    if (wcscmp(prior, w.query)) { w.scroll = 0.f; w.ntext = 0; }
    bool searching = settings_query_active(w.query);
    if (u->my < bar || u->mx < SW) u->my = -1e6f;
    w.body = true;
    float shift = 0.f;
    if (w.stretch.raw != 0.f || w.stretch.velocity != 0.f) {
        if (motion_elastic_settle(&w.stretch, ui_elapsed(&w.stretch_tick))) u->again = true;
        if (!system_reduces_motion()) shift = motion_elastic_offset(&w.stretch, S(48));
    }
    float y = bar + S(8) - w.scroll - shift, top = y;
    if (!searching) {
        y = draw_hero(x0, y, bw);
        if (w.group == GROUP_APPS) y = draw_apps(x0, y, bw);
        y = draw_settings_group(x0, y, bw, w.group, false, NULL);
    } else {
        int matched = 0;
        for (int g = 0; g < GROUP_COUNT; g++) {
            y = draw_settings_group(x0, y, bw, g, true, &matched);
        }
        if (!matched) ui_draw_text(u->c, L"No matching settings. Try a different term.", x0 + S(UI_INSET_TEXT), y + S(16),
                                   px13(), FW_NORMAL, u->th.text2, UI_LEFT, bw);
    }
    w.content_h = y - top;
    w.body = false;
    u->my = real_my;
    canvas_fill_rect(&w.cv, SW, 0.f, (float)W - SW, bar, bg);
    ui_draw_text(&w.cv, searching ? L"Search results" : kGroupTitles[w.group],
                 w.compact ? S(64) : x0 + S(UI_INSET_TEXT), S(w.compact ? 23.f : 34.f), (int)lroundf(S(w.compact ? 19.f : 22.f)),
                 FW_SEMIBOLD, u->th.text, UI_LEFT, w.compact ? (float)W - S(195) : bw - S(UI_INSET_TEXT));
    if (w.scroll > 0.5f) canvas_fill_rect(&w.cv, SW, bar - S(0.75f), (float)W - SW, S(0.75f), u->th.sep);

    float viewport = fmaxf(1.f, (float)H - bar - S(16));
    float max = fmaxf(0.f, w.content_h - viewport);
    float scroll = w.scroll;
    float wanted = w.scroll;
    if (u->mx >= SW && u->wheel != 0.f) wanted -= u->wheel * S(60);
    if (!u->focus && u->key == VK_NEXT) wanted += viewport * 0.85f;
    if (!u->focus && u->key == VK_PRIOR) wanted -= viewport * 0.85f;
    if (wanted != w.scroll && max > 0.f) {
        w.scroll = motion_elastic_push(&w.stretch, wanted, max);
        w.stretch_tick.QuadPart = 0;
        if (w.stretch.raw != 0.f) u->again = true;
    }
    w.scroll = fminf(max, fmaxf(0.f, w.scroll));
    if (fabsf(scroll - w.scroll) > 0.01f) u->again = true;
    if (max > 0.f) {
        float thumb = fmaxf(S(18), viewport * viewport / w.content_h);
        float at = bar + S(8) + (viewport - thumb) * w.scroll / max;
        canvas_rrect(u->c, (float)W-S(5), at, S(2), thumb, S(1), u->th.track, u->th.track, 0.f);
    }
    u->wheel = 0.f;
    if (!w.compact) draw_sidebar((float)H);
    else {
        traffic_light(ID_CLOSE, S(20), S(20), rgb(1.f, 0.37f, 0.34f), GL_CLOSE, true, true);
        traffic_light(ID_MIN, S(40), S(20), rgb(1.f, 0.74f, 0.18f), GL_MINUS, true, true);
        RECT a;
        if (mac_popup(ID_CATEGORY, (float)W - S(UI_INSET_ROW), S(23), L"Categories", NULL, &a)) {
            w.act = ACT_CATEGORY;
            w.act_anchor = a;
        }
    }
    bool was_pressed = u->pressed;
    u->pressed = false;
    search_field(find_x, find_y, find_w);
    u->pressed = was_pressed;

    HDC dc = GetDC(w.wnd);
    BitBlt(dc, 0, 0, W, H, w.cv.dc, 0, 0, SRCCOPY);
    ReleaseDC(w.wnd, dc);

    if (u->pressed && !u->consumed && u->focus && u->hot < ID_FIELD0 && u->hot != ID_QUERY) u->focus = 0;
    if (w.last_focus && w.last_focus != u->focus) commit_field(w.last_focus - ID_FIELD0, true);
    w.last_focus = u->focus;

    u->pressed = u->released = false;
    u->key = 0;
    u->nchars = 0;
    w.animating = u->again || (u->focus && u->down);
    if (!w.animating && u->focus) SetTimer(w.wnd, 1, 530, NULL);
}

typedef struct FontPicker {
    FontFamily *families;
    int count, selected, saved, first, rows;
} FontPicker;

static const wchar_t *picker_font(const FontPicker *picker, int i)
{
    return i == 0 ? L"Automatic" : i == 1 ? FONT_BUILTIN : picker->families[i - 2];
}

static void draw_font_picker(Popup *p, Ui *u)
{
    FontPicker *f = p->ctx;
    const int count = f->count + 2, last_first = count - f->rows;
    const float s = u->s, left = p->ox, top = p->oy, width = p->w * s;
    int next = f->selected;
    switch (u->key) {
    case VK_UP: next--; break;
    case VK_DOWN: next++; break;
    case VK_PRIOR: next -= f->rows; break;
    case VK_NEXT: next += f->rows; break;
    case VK_HOME: next = 0; break;
    case VK_END: next = count - 1; break;
    }
    if (u->nchars == 1 && iswalpha(u->chars[0])) {
        wint_t letter = towlower(u->chars[0]);
        for (int i = 1; i <= count; i++) {
            int index = (f->selected + i) % count;
            if (towlower(picker_font(f, index)[0]) == letter) { next = index; break; }
        }
    }
    next = (int)menu_bound((float)next, 0.f, (float)(count - 1));
    if (next != f->selected) {
        f->selected = next;
        f->first = (int)menu_visible_offset((float)next, 1.f, (float)f->first, (float)f->rows, (float)count);
    }
    if (u->wheel != 0.f)
        f->first = (int)menu_bound((float)f->first - roundf(u->wheel * 3.f), 0.f, (float)last_first);
    float rows_top = top + 34.f * s;
    ui_draw_text(u->c, L"Installed fonts", left + UI_INSET_TEXT*s, top + 18.f*s, (int)roundf(12.f*s),
                 FW_SEMIBOLD, u->th.text2, UI_LEFT, width - 2.f*UI_INSET_TEXT*s);
    if (last_first > 0) {
        float track = (float)f->rows * 28.f*s;
        if (u->pressed && ui_inside(u, left + width - 16.f*s, rows_top, 16.f*s, track)) {
            f->first = (int)roundf(menu_bound((u->my - rows_top)/track, 0.f, 1.f) * (float)last_first);
            u->consumed = true;
        }
        float thumb = fmaxf(16.f*s, track * (float)f->rows / (float)count);
        float y = rows_top + (track - thumb) * (float)f->first / (float)last_first;
        canvas_rrect(u->c, left + width - 9.f*s, y, 3.f*s, thumb, 1.5f*s, u->th.sep, u->th.sep, 0.f);
    }
    for (int i = 0; i < f->rows; i++) {
        int index = f->first + i;
        if (ui_row(u, 10 + index, left + UI_GAP_TIGHT*s, rows_top + (float)i*UI_ROW*s, width - 20.f*s, UI_ROW*s,
                   f->saved == index ? GL_CHECK : NULL, picker_font(f, index), NULL, false, true, index == f->selected)) {
            p->result = index + 1;
            p->done = true;
            return;
        }
    }
    if (u->key == VK_RETURN) { p->result = f->selected + 1; p->done = true; }
}

static void choose_font(const Setting *s, RECT anchor)
{
    FontPicker f = {0};
    f.count = font_family_list(&f.families);
    const wchar_t *current = setting_text(&app.cfg, s);
    for (int i = 1; i < f.count + 2; i++) if (!_wcsicmp(current, picker_font(&f, i))) {
        f.selected = f.saved = i;
        break;
    }
    if (f.saved == 0 && current[0] && _wcsicmp(current, L"auto")) f.saved = -1;
    RECT work;
    popup_work_area(&anchor, &work);
    f.rows = (int)menu_bound(floorf(((float)(work.bottom - work.top)/w.s - 105.f)/28.f), 2.f, 12.f);
    if (f.rows > f.count + 2) f.rows = f.count + 2;
    f.first = (int)menu_visible_offset((float)f.selected, 1.f, 0.f, (float)f.rows, (float)(f.count + 2));
    Popup p = {.draw = draw_font_picker, .ctx = &f, .anchor = anchor, .place = POP_BELOW_RIGHT,
               .w = 294.f, .h = 34.f + UI_GAP_TIGHT + UI_ROW*(float)f.rows, .first_glass = true};
    int result = popup_run(&p);
    if (result > 0 && result <= f.count + 2 && w.wnd) {
        Config cfg = app.cfg;
        setting_put_text(&cfg, s, result == 1 ? L"auto" : picker_font(&f, result - 1));
        apply(&cfg);
    }
    free(f.families);
}

static void run_action(void)
{
    int act = w.act;
    w.act = ACT_NONE;
    switch (act) {
    case ACT_NOTICE_PREVIEW: notice_preview(); break;
    case ACT_ICON_FOLDER: {
        wchar_t root[PATH_CAP], folder[PATH_CAP];
        if (app_data_path(NULL, root) && app_data_path(L"Icons", folder) &&
            (CreateDirectoryW(root, NULL) || GetLastError() == ERROR_ALREADY_EXISTS) &&
            (CreateDirectoryW(folder, NULL) || GetLastError() == ERROR_ALREADY_EXISTS))
            open_uri(folder);
        break;
    }
    case ACT_TRAY_COPY:
        w.tray_copy = tray_mirror_copy_diagnostics(w.wnd) ? 1 : -1;
        InvalidateRect(w.wnd, NULL, FALSE);
        break;
    case ACT_CATEGORY: {
        HMENU m = CreatePopupMenu();
        if (!m) break;
        for (int i = 0; i < GROUP_COUNT; i++)
            AppendMenuW(m, MF_STRING | (i == w.group && !w.query[0] ? MF_CHECKED : 0), i + 1, kGroupTitles[i]);
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, GROUP_COUNT + 1, L"Open dock.ini");
        AppendMenuW(m, MF_STRING, GROUP_COUNT + 2, L"Restore Defaults\x2026");
        int r = menu_track_at(m, w.act_anchor, POP_BELOW_RIGHT);
        DestroyMenu(m);
        if (!w.wnd) break;
        if (r > 0 && r <= GROUP_COUNT) select_group(r - 1);
        else if (r == GROUP_COUNT + 1) app_edit_ini();
        else if (r == GROUP_COUNT + 2) { w.act = ACT_DEFAULTS; run_action(); }
        break;
    }
    case ACT_FONT: choose_font(&kSettings[w.act_setting], w.act_anchor); break;
    case ACT_ENUM: {
        const Setting *s = &kSettings[w.act_setting];
        HMENU m = CreatePopupMenu();
        wchar_t label[64];
        int cur = (int)(setting_get(&app.cfg, s) + 0.5f);
        int n = enum_label(s, 0, label, 64);
        for (int k = 0; k < n; k++) {
            enum_label(s, k, label, 64);
            AppendMenuW(m, MF_STRING | (k == cur ? MF_CHECKED : 0), (UINT_PTR)(k + 1), label);
        }
        int r = menu_track_at(m, w.act_anchor, POP_BELOW);
        DestroyMenu(m);
        if (r > 0 && w.wnd) {
            Config cfg = app.cfg;
            setting_put(&cfg, s, (float)(r - 1));
            apply(&cfg);
        }
        break;
    }
    case ACT_COLOR: {
        const Setting *s = &kSettings[w.act_setting];
        HMENU m = CreatePopupMenu();
        if (!m) break;
        COLORREF color = RGB(36, 89, 201);
        const wchar_t *current = setting_text(&app.cfg, s);
        bool custom = config_color(current, &color);
        bool is_accent = s->offset == offsetof(Config, accent_color);
        AppendMenuW(m, MF_STRING | (!custom ? MF_CHECKED : 0), 1, L"Automatic");
        if (is_accent) {
            static const struct { const wchar_t *name, *hex; } presets[] = {
                { L"Blue", L"#007AFF" }, { L"Purple", L"#AF52DE" }, { L"Pink", L"#FF2D55" },
                { L"Red", L"#FF3B30" }, { L"Orange", L"#FF9500" }, { L"Yellow", L"#FFCC00" },
                { L"Green", L"#34C759" }, { L"Teal", L"#30B0C7" }, { L"Graphite", L"#8E8E93" },
            };
            AppendMenuW(m, MF_SEPARATOR, 0, NULL);
            for (int i = 0; i < (int)ARRAYSIZE(presets); i++)
                AppendMenuW(m, MF_STRING | (custom && !_wcsicmp(current, presets[i].hex) ? MF_CHECKED : 0),
                            (UINT_PTR)(10 + i), presets[i].name);
            AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        }
        AppendMenuW(m, MF_STRING, 2, L"Choose Colour\x2026");
        if (s->offset == offsetof(Config, mb_date_color))
            AppendMenuW(m, MF_STRING | (custom && color == RGB(226, 115, 26) ? MF_CHECKED : 0), 3, L"Orange");
        int selected = menu_track_at(m, w.act_anchor, POP_BELOW);
        DestroyMenu(m);
        wchar_t value[8] = L"";
        bool picked = false;
        if (selected == 1) picked = true;
        else if (selected == 2 && w.wnd) {
            static COLORREF palette[16];
            CHOOSECOLORW cc = {0};
            cc.lStructSize = sizeof cc;
            cc.hwndOwner = w.wnd;
            cc.lpCustColors = palette;
            cc.rgbResult = color;
            cc.Flags = CC_RGBINIT | CC_FULLOPEN;
            if (!ChooseColorW(&cc)) break;
            swprintf(value, ARRAYSIZE(value), L"#%02X%02X%02X", (unsigned)GetRValue(cc.rgbResult),
                     (unsigned)GetGValue(cc.rgbResult), (unsigned)GetBValue(cc.rgbResult));
            picked = true;
        } else if (selected == 3) {
            wcscpy(value, L"#E2731A");
            picked = true;
        } else if (is_accent && selected >= 10 && selected < 19) {
            static const wchar_t *const hexes[] = {
                L"#007AFF", L"#AF52DE", L"#FF2D55", L"#FF3B30", L"#FF9500",
                L"#FFCC00", L"#34C759", L"#30B0C7", L"#8E8E93",
            };
            wcscpy(value, hexes[selected - 10]);
            picked = true;
        }
        if (picked && w.wnd) {
            Config cfg = app.cfg;
            setting_put_text(&cfg, s, value);
            apply(&cfg);
        }
        break;
    }
    case ACT_DISPLAY: {
        wchar_t names[32][CCHDEVICENAME];
        int n = display_list(names, ARRAYSIZE(names));
        HMENU m = CreatePopupMenu();
        if (!m) break;
        const wchar_t *current = app.cfg.monitor;
        UINT flags = MF_STRING | ((!*current || _wcsicmp(current, L"primary") == 0) ? MF_CHECKED : 0);
        AppendMenuW(m, flags, 1, L"Primary display");
        if (n) AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        for (int i = 0; i < n; i++) {
            wchar_t label[64];
            if (_wcsnicmp(names[i], L"\\\\.\\DISPLAY", 11) == 0)
                swprintf(label, ARRAYSIZE(label), L"Display %ls", names[i] + 11);
            else wcscpy(label, names[i]);
            flags = MF_STRING | (_wcsicmp(current, names[i]) == 0 ? MF_CHECKED : 0);
            AppendMenuW(m, flags, (UINT_PTR)(i + 2), label);
        }
        int r = menu_track_at(m, w.act_anchor, POP_BELOW);
        DestroyMenu(m);
        if (r >= 1 && r <= n + 1 && w.wnd) {
            Config cfg = app.cfg;
            wcscpy(cfg.monitor, r == 1 ? L"primary" : names[r - 2]);
            apply(&cfg);
        }
        break;
    }
    case ACT_CHOOSE_ICON:
    case ACT_RESET_ICON: {
        int sel = w.app_sel;
        if (sel < 0 || sel >= app.napps || app.apps[sel].separator) break;
        AppEntry item = app.apps[sel];
        settings_edit_dock_icon(w.wnd, item.entry, item.path, act == ACT_RESET_ICON);
        break;
    }
    case ACT_ADD_SEPARATOR: {
        int sel = w.app_sel;
        if (app.napps >= APP_MAX_ITEMS) break;
        int entry = sel >= 0 && sel < app.napps ? app.apps[sel].entry : -1;
        if (config_separator(app.cfg_path, entry, false)) app_reload();
        break;
    }
    case ACT_ADD_APP: {
        if (settings_pin_picker(w.wnd)) w.app_sel = app.napps - 1;
        break;
    }
    case ACT_ADD_FOLDER:
        launchpad_add_folder(w.wnd, kSettings[w.act_setting].offset == offsetof(Config, lp_game_folders));
        break;
    case ACT_DEFAULTS: {
        if (!menu_confirm(w.wnd, NULL, GL_REFRESH, L"Restore default settings?",
                          L"Your pinned Dock items will be kept.", L"Restore Defaults")) break;
        Config c;
        config_defaults(&c);
        w.u.focus = w.last_focus = 0;
        app_set_config(&c);
        break;
    }
    case ACT_EDITINI: app_edit_ini(); break;
    case ACT_FIND: {
        const wchar_t *q = app.cfg.weather_place;
        for (int i = 0; i < w.ntext; i++)
            if (kSettings[w.text_setting[i]].offset == offsetof(Config, weather_place)) q = w.text[i];
        if (!q[0]) break;
        places_search(q);
        w.geocoding = true;
        wcscpy(w.place_msg, L"Searching\x2026");
        break;
    }
    case ACT_CLOSE: DestroyWindow(w.wnd); return;
    case ACT_MIN: ShowWindow(w.wnd, SW_MINIMIZE); break;
    default: return;
    }
    if (w.wnd) frame();
}

bool settings_busy(void) { return w.wnd && w.animating && !IsIconic(w.wnd); }

void settings_tick(void)
{
    if (settings_busy()) frame();
}

static void step(void)
{
    frame();
    if (!w.u.down) clear_visual(!w.slider_setting);
    else if (!w.visual_timer && w.visual_request &&
             (w.visual_request != w.visual_active || w.visual_value != w.visual_active_value)) {
        UINT delay = visual_targets(w.visual_request) & PREVIEW_BLUR ? 70 : 24;
        w.visual_timer = SetTimer(w.wnd, TIMER_VISUAL_PREVIEW, delay, NULL) != 0;
    }
    if (w.slider_setting) {
        const Setting *s = w.slider_setting;
        float value = w.slider_value;
        w.slider_setting = NULL;
        Config next = app.cfg;
        setting_put(&next, s, value);
        apply(&next);
        trace("settings: slider applied %s", s->key);
    }
    if (w.act) run_action();
}

void settings_system_changed(void)
{
    if (!w.wnd || !w.geocoding) return;
    Place pl[8];
    bool loading = false;
    int n = places_get(pl, 8, &loading);
    if (loading) return;
    w.geocoding = false;
    if (n <= 0) {
        wcscpy(w.place_msg, L"No place was found with that name.");
    } else {
        Config cfg = app.cfg;
        wcsncpy(cfg.weather_place, pl[0].name, 95);
        cfg.weather_place[95] = 0;
        cfg.weather_lat = pl[0].lat;
        cfg.weather_lon = pl[0].lon;
        w.u.focus = w.last_focus = 0;
        app_set_config(&cfg);
        swprintf(w.place_msg, 256, L"Using %ls, %ls (%.3f, %.3f).", pl[0].name, pl[0].detail,
                 (double)pl[0].lat, (double)pl[0].lon);
    }
    frame();
}


static LRESULT CALLBACK settings_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    Ui *u = &w.u;
    switch (msg) {
    case WM_NCCALCSIZE:
        if (wp) return 0;
        break;
    case WM_NCHITTEST: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(h, &pt);
        RECT c;
        GetClientRect(h, &c);
        int edge = (int)fmaxf(5.f, S(6));
        bool l = pt.x < edge, r = pt.x >= c.right - edge;
        bool t = pt.y < edge, b = pt.y >= c.bottom - edge;
        if (t) return l ? HTTOPLEFT : r ? HTTOPRIGHT : HTTOP;
        if (b) return l ? HTBOTTOMLEFT : r ? HTBOTTOMRIGHT : HTBOTTOM;
        if (l) return HTLEFT;
        if (r) return HTRIGHT;
        if (pt.y < (LONG)S(40) && pt.x >= (LONG)S(72) &&
            (!w.compact || pt.x < c.right - (LONG)S(180))) return HTCAPTION;
        return HTCLIENT;
    }
    case WM_GETMINMAXINFO: {
        MINMAXINFO *m = (MINMAXINFO *)lp;
        float scale = w.s > 0.f ? w.s : 1.f;
        m->ptMinTrackSize.x = (LONG)lroundf(MIN_W * scale);
        m->ptMinTrackSize.y = (LONG)lroundf(MIN_H * scale);
        return 0;
    }
    case WM_ACTIVATE:
        w.active = LOWORD(wp) != WA_INACTIVE;
        if (w.wnd) frame();
        return 0;
    case WM_DPICHANGED: {
        const RECT *r = (const RECT *)lp;
        MONITORINFO info = {0};
        info.cbSize = sizeof info;
        if (GetMonitorInfoW(MonitorFromRect(r, MONITOR_DEFAULTTONEAREST), &info)) {
            w.s = fit_scale((float)HIWORD(wp) / 96.f, info.rcWork);
            int ww = (int)fminf((float)(info.rcWork.right - info.rcWork.left), fmaxf(S(MIN_W), (float)(r->right-r->left)));
            int wh = (int)fminf((float)(info.rcWork.bottom - info.rcWork.top), fmaxf(S(MIN_H), (float)(r->bottom-r->top)));
            int x = (int)fmaxf((float)info.rcWork.left, fminf((float)r->left, (float)(info.rcWork.right - ww)));
            int y = (int)fmaxf((float)info.rcWork.top, fminf((float)r->top, (float)(info.rcWork.bottom - wh)));
            SetWindowPos(h, NULL, x, y, ww, wh, SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }
    case WM_SIZE:
        if (w.wnd) frame();
        return 0;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        if (w.cv.dc) BitBlt(dc, 0, 0, w.cv.w, w.cv.h, w.cv.dc, 0, 0, SRCCOPY);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_ERASEBKGND:
        return 1;
    case WM_MOUSEMOVE:
        if (!w.tracking) {
            TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 };
            TrackMouseEvent(&t);
            w.tracking = true;
        }
        u->mx = (float)GET_X_LPARAM(lp);
        u->my = (float)GET_Y_LPARAM(lp);
        step();
        return 0;
    case WM_MOUSELEAVE:
        w.tracking = false;
        if (!u->down) { u->mx = u->my = -1e6f; step(); }
        return 0;
    case WM_LBUTTONDOWN:
    case WM_LBUTTONDBLCLK:
        SetCapture(h);
        u->mx = (float)GET_X_LPARAM(lp);
        u->my = (float)GET_Y_LPARAM(lp);
        u->down = u->pressed = true;
        step();
        return 0;
    case WM_LBUTTONUP:
        u->mx = (float)GET_X_LPARAM(lp);
        u->my = (float)GET_Y_LPARAM(lp);
        u->down = false;
        u->released = true;
        if (GetCapture() == h) ReleaseCapture();
        step();
        return 0;
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
        if (u->down) {
            u->down = u->pressed = u->released = false;
            u->active = 0;
            step();
        }
        if (msg == WM_CANCELMODE && GetCapture() == h) ReleaseCapture();
        return 0;
    case WM_MOUSEWHEEL: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(h, &pt);
        u->mx = (float)pt.x;
        u->my = (float)pt.y;
        u->wheel += (float)GET_WHEEL_DELTA_WPARAM(wp) / (float)WHEEL_DELTA;
        step();
        return 0;
    }
    case WM_KEYDOWN:
        if (wp == VK_TAB) {
            navigate_tab((GetKeyState(VK_SHIFT) & 0x8000) ? -1 : 1); step(); return 0;
        }
        if (wp == 'F' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            change_focus(ID_QUERY); step(); return 0;
        }
        if (wp == VK_ESCAPE && (w.query[0] || u->focus == ID_QUERY)) {
            w.query[0] = 0; w.scroll = 0.f; w.ntext = 0;
            change_focus(0); step(); return 0;
        }
        if (wp == VK_ESCAPE && !u->focus) { DestroyWindow(h); return 0; }
        if (wp == 'V' && w.u.focus && (GetKeyState(VK_CONTROL) & 0x8000))
            w.u.nchars = clipboard_append(w.wnd, w.u.chars, w.u.nchars, 63);
        u->key = (int)wp;
        step();
        return 0;
    case WM_CHAR:
        if (wp >= 32 || wp == 8 || wp == 13 || wp == 27) {
            if (u->nchars < 63) u->chars[u->nchars++] = (wchar_t)wp;
            step();
        }
        return 0;
    case WM_TIMER:
        KillTimer(h, wp);
        if (wp == TIMER_VISUAL_PREVIEW) {
            w.visual_timer = false;
            flush_visual();
            return 0;
        }
        step();
        return 0;
    case WM_CLOSE:
        DestroyWindow(h);
        return 0;
    case WM_DESTROY:
        image_free(&w.logo);
        clear_visual(true);
        if (u->focus) commit_field(u->focus - ID_FIELD0, true);
        canvas_free(&w.cv);
        memset(&w, 0, sizeof w);
        dock_windows_changed();
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

void settings_sync(void)
{
    if (!w.wnd) return;
    set_window_dark_title(w.wnd, app.dark);
    if (w.app_sel >= app.napps) w.app_sel = app.napps - 1;
    frame();
}

bool settings_pin_picker(HWND owner)
{
    if (app.napps >= APP_MAX_ITEMS) return false;
    wchar_t file[MAX_PATH] = L"";
    OPENFILENAMEW of = {0};
    of.lStructSize = sizeof of;
    of.hwndOwner = owner;
    of.lpstrFilter = L"Apps and shortcuts\0*.exe;*.lnk\0All files\0*.*\0";
    of.lpstrFile = file;
    of.nMaxFile = ARRAYSIZE(file);
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NODEREFERENCELINKS | OFN_NOCHANGEDIR;
    if (!GetOpenFileNameW(&of) || app.napps >= APP_MAX_ITEMS) return false;
    for (int i = 0; i < app.napps; i++)
        if (!app.apps[i].separator && !_wcsicmp(app.apps[i].path, file)) return false;
    if (!config_pin(app.cfg_path, file)) return false;
    app_reload();
    return true;
}

void settings_edit_dock_icon(HWND owner, int entry, const wchar_t *path, bool reset)
{
    wchar_t file[MAX_PATH] = L"";
    if (!reset) {
        OPENFILENAMEW of = {0};
        of.lStructSize = sizeof of;
        of.hwndOwner = owner;
        of.lpstrFilter = L"Windows icon files (*.ico)\0*.ico\0";
        of.lpstrFile = file;
        of.nMaxFile = ARRAYSIZE(file);
        of.lpstrDefExt = L"ico";
        of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
        if (!GetOpenFileNameW(&of)) return;
        size_t len = wcslen(file);
        HICON test = len >= 4 && _wcsicmp(file + len - 4, L".ico") == 0
                   ? (HICON)LoadImageW(NULL, file, IMAGE_ICON, 32, 32, LR_LOADFROMFILE) : NULL;
        if (!test) {
            MessageBoxW(owner, L"Choose a valid Windows .ico file.", APP_NAME, MB_OK | MB_ICONWARNING);
            return;
        }
        DestroyIcon(test);
    }
    if (!app_set_pin_icon(entry, path, file))
        MessageBoxW(owner, L"The selected Dock item changed or could not be saved.", APP_NAME, MB_OK | MB_ICONWARNING);
}

void settings_open_group(int page)
{
    settings_open();
    if (!w.wnd || page < 0 || page >= GROUP_COUNT) return;
    select_group(page);
    frame();
}

void settings_open(void)
{
    if (w.wnd) {
        if (IsIconic(w.wnd)) ShowWindow(w.wnd, SW_RESTORE);
        SetWindowPos(w.wnd, HWND_TOP, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetForegroundWindow(w.wnd);
        return;
    }
    static bool registered;
    if (!registered) {
        WNDCLASSEXW wc;
        memset(&wc, 0, sizeof wc);
        wc.cbSize = sizeof wc;
        wc.style = CS_DBLCLKS;
        wc.hInstance = app.inst;
        wc.lpfnWndProc = settings_proc;
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
        app_window_icons(&wc);
        wc.lpszClassName = L"DockSettings";
        RegisterClassExW(&wc);
        registered = true;
    }
    RECT mon, work;
    display_area(&mon, &work);
    w.s = fit_scale((float)win_dpi(NULL) / 96.f, work);
    int ww = (int)fminf(S(WIN_W), (float)(work.right - work.left));
    int wh = (int)fminf(S(WIN_H), (float)(work.bottom - work.top));
    DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_THICKFRAME | WS_CLIPCHILDREN;
    w.u.mx = w.u.my = -1e6f;
    w.app_sel = 0;
    w.wnd = CreateWindowExW(WS_EX_APPWINDOW, L"DockSettings", APP_NAME L" Settings", style,
                            (work.left + work.right - ww) / 2, (work.top + work.bottom - wh) / 2, ww, wh,
                            NULL, NULL, app.inst, NULL);
    if (!w.wnd) return;
    icon_render_hicon((HICON)GetClassLongPtrW(w.wnd, GCLP_HICON), &w.logo);
    float s2 = fit_scale((float)win_dpi(w.wnd) / 96.f, work);
    if (fabsf(s2 - w.s) > 0.01f) {
        w.s = s2;
        ww = (int)fminf(S(WIN_W), (float)(work.right - work.left));
        wh = (int)fminf(S(WIN_H), (float)(work.bottom - work.top));
    }
    MARGINS m = { 0, 0, 1, 0 };
    DwmExtendFrameIntoClientArea(w.wnd, &m);
    DWORD corner = 2;
    DwmSetWindowAttribute(w.wnd, 33, &corner, sizeof corner);
    set_window_dark_title(w.wnd, app.dark);
    SetWindowPos(w.wnd, NULL, (work.left + work.right - ww) / 2, (work.top + work.bottom - wh) / 2, ww, wh,
                 SWP_NOZORDER | SWP_FRAMECHANGED);
    w.group = 0;
    w.active = true;
    frame();
    ShowWindow(w.wnd, SW_SHOWNORMAL);
    SetForegroundWindow(w.wnd);
    dock_windows_changed();
}
