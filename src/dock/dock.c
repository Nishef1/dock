#include "dock.h"
#include "system/system.h"
#include "system/tray_host.h"
#include "hide_policy.h"
#include "bin_model.h"
#include <dwmapi.h>
#include "core/platform.h"
#include "core/motion.h"
#include "render/canvas.h"
#include "render/icon_source.h"
#include "ui/ui.h"
#include "render/glass.h"
#include "shell/shell.h"
#include "shell/app_task.h"
#include "settings/settings.h"
#include "ui/menu.h"
#include "ui/popup.h"
#include "ui/switcher.h"
#include "preview.h"
#include "drop_target.h"
#include "render/thumbnail.h"
#include "search/spotlight.h"
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define WM_APP_APPBAR   (WM_APP + 1)
#define WM_APP_SCALE    (WM_APP + 3)
#define WM_BIN_CHANGED  (WM_APP + 65)
#define WM_BIN_RESULT   (WM_APP + 66)
#define TIMER_SCAN      1
#define TIMER_HIDE      2
#define TIMER_AUTOHIDE0 3
#define TIMER_PREVIEW   4
#define TIMER_BIN_QUERY 5
#define TIMER_BIN_POLL  6
#define TIMER_SPRING    7
#define SPRING_LOAD_MS  500
#define BIN_POLL_MS 45000
#define BIN_DEBOUNCE_MS 180
#define BIN_MIN_QUERY_MS 1200

#define GENIE_STRIPS    128
#define LAUNCHPAD_PATH  L"dock:launchpad"

enum {
    ID_OPEN = 100, ID_SHOWFOLDER, ID_PIN, ID_UNPIN, ID_QUIT_APP, ID_EMPTY_BIN,
    ID_AUTOHIDE, ID_INTELLIHIDE, ID_MAGNIFY, ID_POS_LEFT, ID_POS_BOTTOM, ID_POS_RIGHT,
    ID_SETTINGS, ID_EXIT, ID_TOGGLE_TASKBAR, ID_ADD_SEPARATOR, ID_REMOVE_SEPARATOR,
    ID_PICK_APP, ID_EDIT_ICON, ID_RESET_ICON, ID_RUN_AS_ADMIN, ID_VSCODE_PROJECTS, ID_APP_RECENT, ID_END_TASK,
    ID_VSCODE_ROOT, ID_VSCODE_NEW, ID_PROJECT_PREV, ID_PROJECT_NEXT, ID_ICONS_ORIGINAL, ID_ICONS_TILES, ID_ICONS_DARK, ID_ICONS_TINTED, ID_RESTORE_WINDOW, ID_CLOSE_WINDOW, ID_EXPOSE, ID_SHORTCUT0 = 200,
    ID_WINDOW0 = 300,
    ID_PROJECT0 = 1000
};

typedef struct Slot {
    int   item;
    bool  sep;
    float presence;
    float base_u, base_w;
    float u, w;
    float size;
} Slot;

typedef struct Theme {
    Rgba shelf, border, dot, active_dot, sep, pill, pill_border, text;
    float shadow;
} Theme;

static struct {
    HWND   hwnd, backdrop;
    Item   items[APP_MAX_ITEMS];
    int    count;
    Canvas cv;
    Glass  glass;
    bool   need_capture;

    float scale;
    RECT  mon, work;
    int   pos;
    int   win_x, win_y, win_w, win_h;
    float along, thick;
    int   icon_px;

    float B, M, gap, pad, shelf_h, radius, sep_w, margin, label_h, bounce_h, shadow;

    bool  hovering, on_icon, tracking, menu_open, animating, dirty, edge_hover, fs_revealed;
    bool  settings_listed;
    float mouse_u, mouse_v, icon_v, wave_u, wave_vel;
    float hover_amt, hover_vel, hide_amt, hide_vel, hide_target;
    uint64_t slide_start, slide_draw_max, slide_present_max, slide_first;
    unsigned slide_frames;
    ULONGLONG zoom_until;
    int   hot, pressed;
    int   press_item;
    float press_amt, press_vel;

    bool  drag_armed, dragging, drag_remove, drag_moved;
    int   drag_item;
    float drag_u0, drag_v0, drag_x, drag_y, drag_size;
    float poof_t, poof_x, poof_y, poof_size;
    HWND  front;
    int   spring_item;
    bool  drag_over;

    Slot  slots[APP_MAX_ITEMS + 2];
    int   nslots;
    float shelf_u, shelf_w, rest_w;
    bool overlaps_active;

    Theme theme;

    bool  bd_visible;
    int   bd_x, bd_y, bd_w, bd_h, bd_kind;

    bool  appbar;
    int   appbar_edge;
    RECT  appbar_rc;

    Mask    label;
    wchar_t label_text[128];

    bool  bin_empty, bin_known, bin_alert, bin_wanted;
    ULONG bin_subscription;
    uint64_t bin_next_query;
    BinProbe bin_probe;
    int   preview_wait;
    ULONGLONG preview_due;
    bool preview_label_logged;
    UINT  msg_shellhook, msg_taskbar;

    HWND       min_overlay, min_window, min_quiet;
    HTHUMBNAIL min_strip[GENIE_STRIPS];
    int        min_strips;
    SIZE       min_source;
    RECT       min_from, min_screen;
    float      min_t, min_dur;
    bool       min_active, min_genie;
} d;

static void update_geometry(void);


static bool vertical(void) { return d.pos != POS_BOTTOM; }

static void to_canvas(float u, float v, float du, float dv, float *x, float *y, float *w, float *h)
{
    switch (d.pos) {
    case POS_LEFT:  *x = v;                          *y = u; *w = dv; *h = du; break;
    case POS_RIGHT: *x = (float)d.win_w - v - dv;    *y = u; *w = dv; *h = du; break;
    default:        *x = u; *y = (float)d.win_h - v - dv;    *w = du; *h = dv; break;
    }
}

static void from_canvas(int x, int y, float *u, float *v)
{
    switch (d.pos) {
    case POS_LEFT:  *u = (float)y; *v = (float)x; break;
    case POS_RIGHT: *u = (float)y; *v = (float)(d.win_w - x); break;
    default:        *u = (float)x; *v = (float)(d.win_h - y); break;
    }
}


static const Config *cfg(void) { return settings_visual_config(); }

static float bounce_offset(float t)
{
    float dur = cfg()->bounce_duration / 1000.f;
    int n = (int)(cfg()->bounce_count + 0.5f);
    if (n < 1) n = 1;
    if (t < 0.f || t >= dur) return 0.f;
    float per = dur / (float)n;
    int k = (int)(t / per);
    float f = (t - (float)k * per) / per;
    float amp = powf(0.42f, (float)k);
    return amp * 4.f * f * (1.f - f);
}

static RECT dock_bounds(void)
{
    return (RECT){ d.win_x, d.win_y, d.win_x + d.win_w, d.win_y + d.win_h };
}

static bool dock_has_glass(void)
{
    RECT bounds = dock_bounds();
    return d.glass.src.px && EqualRect(&bounds, &d.glass.rc);
}

static int style(void)
{
    int s = app_surface_style(cfg()->style);
    if ((s == STYLE_GLASS || s == STYLE_FROSTED) && d.glass.when && !d.glass.clean && !dock_has_glass())
        s = STYLE_BLUR;
    return s;
}


static void update_theme(void)
{
    bool dark = app.dark;
    int st = style();
    bool see_through = st != STYLE_SOLID;
    float tint = cfg()->tint / 100.f;
    Theme *t = &d.theme;
    if (dark) {
        t->shelf       = (Rgba){ 0.12f, 0.12f, 0.13f, see_through ? 0.25f + tint * 0.6f : app.transparency ? 0.90f : 1.f };
        t->border      = (Rgba){ 1.f, 1.f, 1.f, 0.14f };
        t->dot         = (Rgba){ 1.f, 1.f, 1.f, 0.82f };
        t->sep         = (Rgba){ 1.f, 1.f, 1.f, 0.24f };
        t->pill        = (Rgba){ 0.16f, 0.16f, 0.17f, 0.92f };
        t->pill_border = (Rgba){ 1.f, 1.f, 1.f, 0.14f };
        t->text        = (Rgba){ 0.96f, 0.96f, 0.97f, 1.f };
        t->shadow      = 0.34f;
    } else {
        t->shelf       = (Rgba){ 1.f, 1.f, 1.f, see_through ? 0.18f + tint * 0.6f : app.transparency ? 0.88f : 1.f };
        t->border      = (Rgba){ 0.f, 0.f, 0.f, 0.08f };
        t->dot         = (Rgba){ 0.10f, 0.10f, 0.11f, 0.70f };
        t->sep         = (Rgba){ 0.f, 0.f, 0.f, 0.16f };
        t->pill        = (Rgba){ 0.98f, 0.98f, 0.98f, 0.94f };
        t->pill_border = (Rgba){ 0.f, 0.f, 0.f, 0.10f };
        t->text        = (Rgba){ 0.09f, 0.09f, 0.10f, 1.f };
        t->shadow      = 0.22f;
    }
    UiTheme ui;
    ui_theme(&ui, dark);
    t->active_dot = ui.select;
    int kind = st == STYLE_ACRYLIC ? 2 : (st == STYLE_BLUR ? 1 : 0);
    if (d.backdrop && kind != d.bd_kind) {
        set_window_backdrop(d.backdrop, kind, dark);
        d.bd_kind = kind;
    }
    d.label_text[0] = 0;
    d.dirty = true;
}


static void compute_metrics(void)
{
    float s = d.scale;
    d.B        = roundf(cfg()->icon_size * s);
    d.M        = cfg()->magnify ? fmaxf(d.B, roundf(cfg()->max_size * s)) : d.B;
    d.gap      = roundf(cfg()->spacing * s);
    d.pad      = roundf(d.B * 0.14f + 3.f * s);
    d.shelf_h  = d.B + 2.f * d.pad;
    d.radius   = roundf(d.shelf_h * 0.5f * cfg()->roundness / 100.f);
    d.sep_w    = roundf(16.f * s);
    d.margin   = roundf(cfg()->margin * s);
    d.label_h  = roundf(26.f * s);
    d.bounce_h = roundf(d.B * cfg()->bounce_height / 100.f);
    d.shadow   = roundf(16.f * s);
    float span = vertical() ? (float)(d.work.bottom - d.work.top) : (float)(d.mon.right - d.mon.left);
    if (d.count > 0 && span > 0.f) {
        float fixed = d.shadow * 2.f + (d.pad + d.gap) * 2.f;
        float budget = fmaxf(1.f, (span - fixed) / (float)(d.count + 1));
        if (d.B + d.gap > budget) {
            float ratio = budget / (d.B + d.gap);
            d.B = fmaxf(1.f, floorf(d.B * ratio));
            d.gap = floorf(d.gap * ratio);
            d.sep_w = fmaxf(d.scale + 1.f, floorf(d.sep_w * ratio));
            d.M = d.B;
            d.pad = roundf(d.B * 0.14f + 3.f * s);
            d.shelf_h = d.B + 2.f * d.pad;
            d.radius = roundf(d.shelf_h * 0.5f * cfg()->roundness / 100.f);
            d.bounce_h = roundf(d.B * cfg()->bounce_height / 100.f);
        }
    }
}

static void append_slot(int item, bool sep, float presence)
{
    Slot *slot = &d.slots[d.nslots++];
    *slot = (Slot){0};
    slot->item = item;
    slot->sep = sep;
    slot->presence = presence;
}

static void build_slots(void)
{
    d.nslots = 0;
    bool any_pinned = false, auto_sep = false;
    float unpinned_presence = 0.f, window_presence = 0.f;
    int tail = -1;
    for (int i = 0; i < d.count; i++) {
        const Item *it = &d.items[i];
        if (it->kind == ITEM_WINDOW) {
            window_presence = fmaxf(window_presence, it->presence);
            continue;
        }
        if (!it->pinned && it->presence > unpinned_presence) unpinned_presence = it->presence;
        if (tail < 0 && cfg()->bin_last && it->recycle_bin && it->presence > 0.001f) tail = i;
    }
    for (int i = 0; i < d.count; i++) {
        const Item *it = &d.items[i];
        if (i == tail || it->kind == ITEM_WINDOW || it->presence <= 0.001f) continue;
        if (!it->pinned && !auto_sep && any_pinned) {
            auto_sep = true;
            if (cfg()->auto_separator && d.nslots > 0 && !d.slots[d.nslots - 1].sep)
                append_slot(-1, true, unpinned_presence);
        }
        if (it->pinned && it->kind == ITEM_APP) any_pinned = true;
        append_slot(i, it->kind == ITEM_SEPARATOR, it->presence);
    }
    if (window_presence > 0.001f && d.nslots > 0 && !d.slots[d.nslots - 1].sep) append_slot(-1, true, window_presence);
    for (int i = 0; i < d.count; i++)
        if (d.items[i].kind == ITEM_WINDOW && d.items[i].presence > 0.001f) append_slot(i, false, d.items[i].presence);
    if (tail >= 0) append_slot(tail, false, d.items[tail].presence);
}

static float falloff(float dist, float range)
{
    float x = dist / range;
    switch (cfg()->magnify_curve) {
    case CURVE_GAUSSIAN:
        return x >= 1.25f ? 0.f : expf(-3.2f * x * x) * clampf((1.25f - x) * 4.f, 0.f, 1.f);
    case CURVE_LINEAR:
        return x >= 1.f ? 0.f : 1.f - x;
    default:
        return x >= 1.f ? 0.f : 0.5f * (1.f + cosf(PI_F * x));
    }
}

static void layout(float center, float hover, float mouse_u, bool clamp, float *shelf_u, float *shelf_w)
{
    float hpad = d.pad - d.gap * 0.5f;
    float inner0 = 0.f;
    for (int i = 0; i < d.nslots; i++) {
        Slot *s = &d.slots[i];
        bool win = !s->sep && s->item >= 0 && d.items[s->item].kind == ITEM_WINDOW && !vertical();
        s->base_w = s->sep ? d.sep_w * s->presence : ((win ? d.B * 1.18f : d.B) + d.gap) * s->presence;
        inner0 += s->base_w;
    }
    float W0 = inner0 + 2.f * hpad;
    float U0 = center - W0 * 0.5f;

    float u = U0 + hpad, inner = 0.f;
    float range = cfg()->magnify_range * (d.B + d.gap);
    bool magnify = hover > 0.f && d.M > d.B;
    for (int i = 0; i < d.nslots; i++) {
        Slot *s = &d.slots[i];
        s->base_u = u;
        u += s->base_w;
        if (s->sep) {
            s->w = s->base_w;
            s->size = 0.f;
        } else {
            float f = magnify ? falloff(fabsf(mouse_u - (s->base_u + s->base_w * 0.5f)), range) * hover : 0.f;
            bool win = s->item >= 0 && d.items[s->item].kind == ITEM_WINDOW && !vertical();
            s->size = (d.B + (d.M - d.B) * f) * s->presence;
            s->w = (win ? s->size * 1.18f : s->size) + d.gap * s->presence;
        }
        inner += s->w;
    }
    float W = inner + 2.f * hpad;

    float start = U0;
    if (magnify) {
        float rel = mouse_u - (U0 + hpad), acc_b = 0.f, acc_m = 0.f, mapped;
        if (rel <= 0.f) {
            mapped = rel;
        } else {
            mapped = acc_m + rel;
            for (int i = 0; i < d.nslots; i++) {
                Slot *s = &d.slots[i];
                if (rel < acc_b + s->base_w) {
                    float t = s->base_w > 0.f ? (rel - acc_b) / s->base_w : 0.f;
                    mapped = acc_m + t * s->w;
                    break;
                }
                acc_b += s->base_w;
                acc_m += s->w;
                mapped = acc_m + (rel - acc_b);
            }
        }
        start = mouse_u - mapped - hpad;
    }
    if (clamp) {
        float lo = d.shadow, hi = d.along - W - d.shadow;
        if (hi < lo) start = (d.along - W) * 0.5f;
        else start = clampf(start, lo, hi);
    }

    u = start + hpad;
    for (int i = 0; i < d.nslots; i++) {
        d.slots[i].u = u;
        u += d.slots[i].w;
    }
    *shelf_u = start;
    *shelf_w = W;
}

static float needed_length(void)
{
    static Slot keep[APP_MAX_ITEMS + 2];
    int keep_n = d.nslots;
    memcpy(keep, d.slots, sizeof(Slot) * (size_t)keep_n);
    float saved[APP_MAX_ITEMS];
    for (int i = 0; i < d.count; i++) {
        saved[i] = d.items[i].presence;
        d.items[i].presence = 1.f;
    }
    build_slots();
    float su, sw;
    layout(0.f, 0.f, 0.f, false, &su, &sw);
    d.rest_w = d.nslots ? sw : 0.f;
    float lo = su, hi = su + sw, overhang = 0.f;
    if (d.M > d.B) {
        float step = d.B * 0.25f;
        for (float u = lo - d.B; u <= hi + d.B; u += step) {
            layout(0.f, 1.f, u, false, &su, &sw);
            overhang = fmaxf(overhang, fmaxf(lo - su, (su + sw) - hi));
        }
    }
    for (int i = 0; i < d.count; i++) d.items[i].presence = saved[i];
    memcpy(d.slots, keep, sizeof(Slot) * (size_t)keep_n);
    d.nslots = keep_n;
    return (hi - lo) + 2.f * overhang + 2.f * d.shadow + 4.f;
}

static int hit_slot(float u, bool separators)
{
    for (int i = 0; i < d.nslots; i++) {
        const Slot *s = &d.slots[i];
        if ((!separators && s->sep) || s->item < 0) continue;
        if (u >= s->u && u < s->u + s->w) return s->item;
    }
    return -1;
}

static void track_icon(void)
{
    bool engaged = d.on_icon;
    d.on_icon = false;
    if (!d.hovering) return;
    float range = cfg()->magnify_range * (d.B + d.gap), top = cfg()->zoom_trigger ? d.B : d.M;
    for (int i = 0; i < d.nslots; i++) {
        const Slot *s = &d.slots[i];
        float along = d.mouse_u - s->u;
        if (along < 0.f || along >= s->w || s->w <= 0.f) continue;
        float away = fabsf(along / s->w - 0.5f) * s->base_w;
        float grown = d.B + (top - d.B) * falloff(away, range);
        if (engaged || !s->sep) d.on_icon = hover_icon(engaged, along, d.mouse_v, s->w, d.icon_v, s->size, grown);
        return;
    }
}

static int pointer_slot(bool separators)
{
    bool on_shelf = d.mouse_v < d.icon_v + d.B + d.pad;
    return d.on_icon || (separators && on_shelf) ? hit_slot(d.mouse_u, separators) : -1;
}

static const Slot *slot_of(int item)
{
    for (int i = 0; i < d.nslots; i++)
        if (d.slots[i].item == item) return &d.slots[i];
    return NULL;
}


static bool is_launchpad(const Item *it)
{
    return it && it->kind == ITEM_APP && !wcscmp(it->path, LAUNCHPAD_PATH);
}

static bool make_launchpad_icon(int px, IconMips *out)
{
    int T = 32;
    while (T < px && T < 512) T *= 2;
    Canvas c;
    memset(&c, 0, sizeof c);
    if (!canvas_resize(&c, T, T)) return false;
    canvas_clear(&c);
    static const Rgba violet = { 0.53f, 0.33f, 0.98f, 1.f }, blue = { 0.20f, 0.45f, 1.00f, 1.f },
                      cyan = { 0.16f, 0.80f, 0.96f, 1.f }, white = { 1.f, 1.f, 1.f, 1.f };
    float t = (float)T, m = t * 0.055f, w = t - 2.f * m, r = w * 0.27f;
    c.smooth = true;
    canvas_rrect(&c, m, m, w, w, r, white, white, 0.f);
    for (int y = 0; y < T; y++)
        for (int x = 0; x < T; x++) {
            uint32_t *px = &c.px[(size_t)y * (size_t)T + (size_t)x];
            float a = (float)(*px >> 24);
            if (a <= 0.f) continue;
            float k = clampf(((float)x * 0.35f + (float)y * 0.65f - m) / w, 0.f, 1.f) * 2.f;
            Rgba col = k < 1.f ? lerp_rgba(violet, blue, k) : lerp_rgba(blue, cyan, k - 1.f);
            *px = (uint32_t)a << 24 | (uint32_t)(col.r * a + 0.5f) << 16 | (uint32_t)(col.g * a + 0.5f) << 8 |
                  (uint32_t)(col.b * a + 0.5f);
        }
    canvas_rrect(&c, m, m, w, w, r, (Rgba){ 0 }, (Rgba){ 1.f, 1.f, 1.f, 0.28f }, fmaxf(1.f, t * 0.012f));
    float cell = w * 0.18f, gap = w * 0.075f, start = m + (w - 3.f * cell - 2.f * gap) * 0.5f;
    for (int i = 0; i < 9; i++) {
        float x = start + (float)(i % 3) * (cell + gap), y = start + (float)(i / 3) * (cell + gap);
        canvas_rrect_shadow(&c, x, y, cell, cell, cell * 0.38f, t * 0.03f, t * 0.012f, 0.22f);
        Rgba tile = { 1.f, 1.f, 1.f, 1.f - 0.07f * (float)(i % 3 + i / 3) };
        canvas_rrect(&c, x, y, cell, cell, cell * 0.38f, tile, tile, 0.f);
    }
    GdiFlush();
    Image base = { 0, 0, NULL };
    bool ok = image_alloc(&base, T, T);
    if (ok) memcpy(base.px, c.px, (size_t)T * (size_t)T * 4u);
    canvas_free(&c);
    return ok && icon_from_image(&base, true, out);
}

static bool wants_tile(const Item *it)
{
    return cfg()->icon_tiles && !it->recycle_bin;
}

static bool load_windows_art_path(Item *it, const wchar_t *path)
{
    int src_px = wants_tile(it) && d.icon_px < 256 ? 256 : d.icon_px;
    return wants_tile(it) ? icon_load_without_shadow(path, src_px, &it->icon) : icon_load(path, d.icon_px, &it->icon);
}

static bool load_windows_art(Item *it)
{
    if (it->match_aumid[0] && _wcsnicmp(it->path, L"shell:AppsFolder", 16) != 0) {
        wchar_t app[512];
        int n = swprintf(app, ARRAYSIZE(app), L"shell:AppsFolder\\%ls", it->match_aumid);
        if (n > 0 && n < (int)ARRAYSIZE(app) && load_windows_art_path(it, app)) return true;
    }
    if (load_windows_art_path(it, it->path)) return true;
    return it->match_exe[0] && _wcsicmp(it->path, it->match_exe) && load_windows_art_path(it, it->match_exe);
}

typedef struct IconArt {
    float center_x, center_y, extent;
    bool fills_tile;
} IconArt;

static bool measure_icon_art(const Image *src, IconArt *art)
{
    int left = src->w, top = src->h, right = 0, bottom = 0;
    uint64_t covered = 0;
    for (int y = 0; y < src->h; y++) for (int x = 0; x < src->w; x++) {
        uint32_t alpha = src->px[(size_t)y * (size_t)src->w + (size_t)x] >> 24;
        if (alpha < 128) continue;
        covered += alpha;
        if (x < left) left = x;
        if (y < top) top = y;
        if (x >= right) right = x + 1;
        if (y >= bottom) bottom = y + 1;
    }
    if (left >= right || top >= bottom) return false;
    float w = (float)(right - left), h = (float)(bottom - top);
    art->center_x = (float)(left + right) * 0.5f;
    art->center_y = (float)(top + bottom) * 0.5f;
    art->extent = fmaxf(w, h);
    art->fills_tile = fminf(w, h) >= art->extent * 0.95f && (float)covered >= 255.f * w * h * 0.90f;
    return true;
}

static void draw_icon_art(Canvas *c, const Image *src, const IconArt *art, float center, float extent)
{
    float scale = extent / art->extent;
    canvas_image(c, src, center - art->center_x * scale, center - art->center_y * scale,
                 (float)src->w * scale, 1.f, 1.f);
}

static void tone_image(Image *image, float saturation, float lift, Rgba tone)
{
    size_t count = (size_t)image->w * (size_t)image->h;
    for (size_t i = 0; i < count; i++) {
        uint32_t p = image->px[i], out = p & 0xff000000u;
        float alpha = (float)(p >> 24);
        float r = (float)((p >> 16) & 255u), g = (float)((p >> 8) & 255u), b = (float)(p & 255u);
        float light = 0.299f * r + 0.587f * g + 0.114f * b;
        float channels[3] = { b, g, r }, tones[3] = { tone.b, tone.g, tone.r };
        out = (uint32_t)lroundf(alpha * tone.a) << 24;
        for (int k = 0; k < 3; k++) {
            float value = clampf(light + (channels[k] - light) * saturation, 0.f, alpha);
            out |= (uint32_t)lroundf((value + (alpha - value) * lift) * tones[k] * tone.a) << (8 * k);
        }
        image->px[i] = out;
    }
}

static bool draw_icon_glow(Canvas *c, const Image *src, const IconArt *art, float tile, float alpha)
{
    enum { GLOW_TILE = 64, GLOW_SIDE = GLOW_TILE * 2 };
    Canvas glow = {0};
    if (!canvas_resize(&glow, GLOW_SIDE, GLOW_SIDE)) return false;
    canvas_clear(&glow);
    draw_icon_art(&glow, src, art, GLOW_SIDE * 0.5f, GLOW_TILE * 1.6f);
    GdiFlush();
    Image soft = { GLOW_SIDE, GLOW_SIDE, glow.px };
    image_blur(&soft, 18);
    tone_image(&soft, 1.1f, 0.f, (Rgba){1.f, 1.f, 1.f, 1.f});
    canvas_image(c, &soft, (float)c->w * 0.5f - tile, (float)c->h * 0.5f - tile, tile * 2.f, alpha, 1.f);
    canvas_free(&glow);
    return true;
}

static void draw_icon_shadow(Canvas *c, const Image *src, const IconArt *art, float extent)
{
    Canvas shade = {0};
    if (!canvas_resize(&shade, c->w, c->h)) return;
    canvas_clear(&shade);
    draw_icon_art(&shade, src, art, (float)c->w * 0.5f, extent);
    GdiFlush();
    size_t count = (size_t)c->w * (size_t)c->h;
    for (size_t i = 0; i < count; i++) shade.px[i] &= 0xff000000u;
    Image soft = { c->w, c->h, shade.px };
    image_blur(&soft, c->w / 28 + 1);
    canvas_image(c, &soft, 0.f, (float)c->h * 0.012f, (float)c->w, 0.35f, 1.f);
    canvas_free(&shade);
}

static bool clip_to_squircle(const Canvas *c, float tile, Image *out)
{
    Canvas shape = {0};
    if (!canvas_resize(&shape, c->w, c->h) || !image_alloc(out, c->w, c->h)) {
        canvas_free(&shape);
        return false;
    }
    canvas_clear(&shape);
    shape.smooth = true;
    float inset = ((float)c->w - tile) * 0.5f;
    Rgba white = {1.f, 1.f, 1.f, 1.f};
    canvas_rrect(&shape, inset, inset, tile, tile, tile * 0.41f, white, white, 0.f);
    GdiFlush();
    size_t count = (size_t)c->w * (size_t)c->h;
    for (size_t i = 0; i < count; i++) {
        uint32_t cover = shape.px[i] >> 24, p = c->px[i], clipped = 0;
        for (int shift = 0; shift < 32; shift += 8)
            clipped |= (((p >> shift) & 255u) * cover + 127u) / 255u << shift;
        out->px[i] = clipped;
    }
    canvas_free(&shape);
    return true;
}

static bool draw_toned_art(Canvas *c, const Image *src, const IconArt *art, float extent)
{
    Canvas layer = {0};
    if (!canvas_resize(&layer, c->w, c->h)) return false;
    canvas_clear(&layer);
    draw_icon_art(&layer, src, art, (float)c->w * 0.5f, extent);
    GdiFlush();
    Image image = { c->w, c->h, layer.px };
    if (cfg()->icon_tiles == ICONS_TINTED)
        tone_image(&image, 0.f, art->fills_tile ? 0.f : 0.40f, (Rgba){0.62f, 0.81f, 1.f, art->fills_tile ? 0.82f : 1.f});
    else if (art->fills_tile)
        tone_image(&image, 0.92f, 0.f, (Rgba){0.66f, 0.66f, 0.68f, 1.f});
    else
        tone_image(&image, 1.f, 0.10f, (Rgba){1.f, 1.f, 1.f, 1.f});
    canvas_image(c, &image, 0.f, 0.f, (float)c->w, 1.f, 1.f);
    canvas_free(&layer);
    return true;
}

static void make_icon_tile(IconMips *target, const Image *src)
{
    IconArt art;
    if (!src->px || src->w != src->h || !measure_icon_art(src, &art)) return;
    int px = 32;
    while (px < d.icon_px && px < 512) px *= 2;
    Canvas cv = {0};
    if (!canvas_resize(&cv, px, px)) return;
    canvas_clear(&cv);
    float side = (float)px, tile = side * 0.91f, extent = tile * (art.fills_tile ? 1.02f : 0.80f);
    bool colour = cfg()->icon_tiles == ICONS_COLOUR;
    Rgba ground = cfg()->icon_tiles == ICONS_TINTED ? (Rgba){0.09f, 0.11f, 0.16f, 0.62f}
                : colour ? (Rgba){0.137f, 0.137f, 0.141f, 1.f} : (Rgba){0.105f, 0.105f, 0.113f, 1.f};
    canvas_fill_rect(&cv, 0.f, 0.f, side, side, ground);
    bool drawn = !colour || draw_icon_glow(&cv, src, &art, tile, art.fills_tile ? 1.f : 0.28f);
    if (drawn && !art.fills_tile) draw_icon_shadow(&cv, src, &art, extent);
    if (drawn && colour) draw_icon_art(&cv, src, &art, side * 0.5f, extent);
    else if (drawn) drawn = draw_toned_art(&cv, src, &art, extent);
    GdiFlush();
    Image image = {0};
    IconMips framed = {0};
    if (drawn && clip_to_squircle(&cv, tile, &image) && icon_from_image(&image, true, &framed)) {
        icon_free(target);
        *target = framed;
    }
    canvas_free(&cv);
    image_free(&image);
}

static void load_missing_icons(void)
{
    for (int i = 0; i < d.count; i++) {
        Item *it = &d.items[i];
        const wchar_t *owner;
        if (it->kind == ITEM_WINDOW && !it->has_icon && !dock_window_art(it->transient_window, &owner))
            it->has_icon = icon_from_window(it->transient_window, &it->icon);
        if (it->kind != ITEM_APP || it->has_icon) continue;
        if (is_launchpad(it)) it->has_icon = make_launchpad_icon(d.icon_px, &it->icon);
        else if (it->icon_file[0] && icon_load_file(it->icon_file, d.icon_px, &it->icon))
            it->has_icon = true;
        else {
            it->has_icon = (it->path[0] && load_windows_art(it)) ||
                           icon_from_window(it->nwin ? it->wins[0] : NULL, &it->icon);
            if (it->has_icon && wants_tile(it)) make_icon_tile(&it->icon, &it->icon.lv[0]);
        }
    }
}

static void reload_all_icons(void)
{
    for (int i = 0; i < d.count; i++) {
        icon_free(&d.items[i].icon);
        d.items[i].has_icon = false;
    }
    load_missing_icons();
}

typedef struct BinRequest {
    HWND window;
    uint32_t generation;
} BinRequest;

static DWORD WINAPI query_bin(void *context)
{
    BinRequest request = *(BinRequest *)context;
    free(context);
    HRESULT apartment = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int state = recycle_bin_state();
    if (SUCCEEDED(apartment)) CoUninitialize();
    PostMessageW(request.window, WM_BIN_RESULT, (WPARAM)request.generation, (LPARAM)state);
    return 0;
}

static void arm_bin_query(void)
{
    uint64_t now = GetTickCount64();
    uint64_t delay = d.bin_next_query > now ? d.bin_next_query-now : 0;
    SetTimer(d.hwnd, TIMER_BIN_QUERY, (UINT)(delay > BIN_DEBOUNCE_MS ? delay : BIN_DEBOUNCE_MS), NULL);
}

static void schedule_bin_query(void)
{
    if (d.bin_wanted && bin_probe_request(&d.bin_probe)) arm_bin_query();
}

static void start_bin_query(void)
{
    uint32_t generation;
    if (!d.bin_wanted || !bin_probe_start(&d.bin_probe, &generation)) return;
    d.bin_next_query = GetTickCount64()+BIN_MIN_QUERY_MS;
    BinRequest *request = malloc(sizeof *request);
    if (request) {
        *request = (BinRequest){d.hwnd, generation};
        if (QueueUserWorkItem(query_bin, request, WT_EXECUTELONGFUNCTION)) return;
        free(request);
    }
    bin_probe_finish(&d.bin_probe, generation);
}

static void finish_bin_query(uint32_t generation, int state)
{
    bool current = bin_probe_finish(&d.bin_probe, generation);
    if (!d.bin_wanted) return;
    if (current && state >= 0) {
        trace("dock: recycle state=%d", state);
        bool empty = state != 0;
        if (!d.bin_known || empty != d.bin_empty) {
            d.bin_known = true;
            d.bin_empty = empty;
            for (int i = 0; i < d.count; i++)
                if (d.items[i].recycle_bin) {
                    icon_free(&d.items[i].icon);
                    d.items[i].has_icon = false;
                }
            load_missing_icons();
            d.dirty = true;
            app_wake();
        }
        if (d.bin_alert && empty) audio_bin_emptied();
        d.bin_alert = false;
    }
    if (d.bin_probe.pending) arm_bin_query();
}

static void watch_bin(bool want)
{
    if (want == d.bin_wanted) return;
    d.bin_wanted = want;
    if (!want) {
        if (d.bin_subscription) SHChangeNotifyDeregister(d.bin_subscription);
        d.bin_subscription = 0;
        KillTimer(d.hwnd, TIMER_BIN_QUERY);
        KillTimer(d.hwnd, TIMER_BIN_POLL);
        bin_probe_cancel(&d.bin_probe);
        d.bin_known = d.bin_alert = false;
        return;
    }
    PIDLIST_ABSOLUTE pidl = NULL;
    if (SUCCEEDED(SHGetKnownFolderIDList(&FOLDERID_RecycleBinFolder, KF_FLAG_DEFAULT, NULL, &pidl)) && pidl) {
        SHChangeNotifyEntry entry = {pidl, TRUE};
        d.bin_subscription = SHChangeNotifyRegister(d.hwnd, SHCNRF_ShellLevel | SHCNRF_NewDelivery,
            SHCNE_CREATE | SHCNE_DELETE | SHCNE_MKDIR | SHCNE_RMDIR | SHCNE_UPDATEITEM | SHCNE_UPDATEDIR,
            WM_BIN_CHANGED, 1, &entry);
        CoTaskMemFree(pidl);
    }
    trace("dock: recycle shell subscription=%d", d.bin_subscription != 0);
    SetTimer(d.hwnd, TIMER_BIN_POLL, BIN_POLL_MS, NULL);
    schedule_bin_query();
}

static void appbar_remove(void)
{
    if (!d.appbar) return;
    APPBARDATA abd;
    memset(&abd, 0, sizeof abd);
    abd.cbSize = sizeof abd;
    abd.hWnd = d.hwnd;
    SHAppBarMessage(ABM_REMOVE, &abd);
    d.appbar = false;
}

static void appbar_update(void)
{
    bool want = cfg()->reserve_space && !cfg()->autohide;
    int edge = d.pos == POS_LEFT ? ABE_LEFT : (d.pos == POS_RIGHT ? ABE_RIGHT : ABE_BOTTOM);
    if (!want || edge != d.appbar_edge) appbar_remove();
    if (!want) return;
    APPBARDATA abd;
    memset(&abd, 0, sizeof abd);
    abd.cbSize = sizeof abd;
    abd.hWnd = d.hwnd;
    if (!d.appbar) {
        abd.uCallbackMessage = WM_APP_APPBAR;
        d.appbar = SHAppBarMessage(ABM_NEW, &abd) != 0;
        d.appbar_edge = edge;
    }
    if (!d.appbar) return;
    int reserve = (int)(d.shelf_h + 2.f * d.margin);
    abd.uEdge = (UINT)edge;
    abd.rc = d.mon;
    for (int pass = 0; pass < 2; pass++) {
        if (edge == ABE_LEFT) abd.rc.right = abd.rc.left + reserve;
        else if (edge == ABE_RIGHT) abd.rc.left = abd.rc.right - reserve;
        else abd.rc.top = abd.rc.bottom - reserve;
        SHAppBarMessage(pass == 0 ? ABM_QUERYPOS : ABM_SETPOS, &abd);
    }
    d.appbar_rc = abd.rc;
}


static void update_geometry_mode(bool preview)
{
    display_area(&d.mon, &d.work);
    d.pos = cfg()->position;
    float scale = (float)win_dpi(d.hwnd) / 96.f;
    if (scale != d.scale) d.label_text[0] = 0;
    d.scale = scale;
    compute_metrics();

    if (!preview) {
        int want_px = (int)ceilf(d.M * 2.f);
        if (want_px < 128) want_px = 128;
        if (want_px != d.icon_px) {
            d.icon_px = want_px;
            reload_all_icons();
        } else {
            load_missing_icons();
        }
        appbar_update();
    }
    if (d.appbar) display_area(NULL, &d.work);

    float s = d.scale;
    float room = vertical() ? 250.f * s : d.label_h + fmaxf(6.f, cfg()->label_gap) * s;
    d.thick = ceilf(d.margin + d.shelf_h + (d.M - d.B) + d.bounce_h + 10.f * s + room);
    RECT area = d.work;
    if (d.appbar) {
        if (d.pos == POS_LEFT) area.left = d.appbar_rc.left;
        else if (d.pos == POS_RIGHT) area.right = d.appbar_rc.right;
        else area.bottom = d.appbar_rc.bottom;
    }
    float span = vertical() ? (float)(area.bottom - area.top) : (float)(d.mon.right - d.mon.left);
    d.along = fminf(ceilf(needed_length()), span);

    int x, y, w, h;
    if (vertical()) {
        w = (int)d.thick;
        h = (int)d.along;
        y = (area.top + area.bottom) / 2 - h / 2;
        x = d.pos == POS_LEFT ? area.left : area.right - w;
    } else {
        w = (int)d.along;
        h = (int)d.thick;
        x = (d.mon.left + d.mon.right) / 2 - w / 2;
        y = area.bottom - h;
    }
    float shift = vertical() ? (float)(y - d.win_y) : (float)(x - d.win_x);
    d.mouse_u -= shift;
    d.wave_u -= shift;
    d.win_x = x;
    d.win_y = y;
    d.win_w = w;
    d.win_h = h;
    canvas_resize(&d.cv, w, h);
    if (!preview) {
        dock_foreground_changed(GetForegroundWindow());
        d.need_capture = true;
    }
    d.dirty = true;
}


static void update_geometry(void) { update_geometry_mode(false); }

void dock_preview_refresh(bool layout, bool blur)
{
    if (!d.hwnd) return;
    if (layout) update_geometry_mode(true);
    if (blur && dock_has_glass()) d.need_capture = true;
    d.dirty = true;
    app_wake();
}

static bool dock_suppressed(void);

static void place_backdrop(float x, float y, float w, float h, bool show)
{
    int st = style();
    if ((st != STYLE_BLUR && st != STYLE_ACRYLIC) || dock_suppressed() || w < 4.f || h < 4.f) show = false;
    if (!show) {
        if (d.bd_visible) {
            ShowWindow(d.backdrop, SW_HIDE);
            d.bd_visible = false;
        }
        return;
    }
    int L = d.win_x + (int)lroundf(x) + 1;
    int T = d.win_y + (int)lroundf(y) + 1;
    int W = (int)lroundf(w) - 2;
    int H = (int)lroundf(h) - 2;
    bool resized = W != d.bd_w || H != d.bd_h;
    if (resized) {
        int dm = (int)(d.radius * 1.1f) - 2;
        if (dm < 0) dm = 0;
        HRGN rgn = CreateRoundRectRgn(0, 0, W + 1, H + 1, dm, dm);
        SetWindowRgn(d.backdrop, rgn, FALSE);
    }
    if (resized || !d.bd_visible || L != d.bd_x || T != d.bd_y) {
        SetWindowPos(d.backdrop, NULL, L, T, W, H,
                     SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER |
                     (d.bd_visible ? 0 : SWP_SHOWWINDOW));
    }
    d.bd_x = L; d.bd_y = T; d.bd_w = W; d.bd_h = H;
    d.bd_visible = true;
}


static void capture_background(bool first_frame)
{
    d.need_capture = false;
    int st = app_surface_style(cfg()->style);
    if (st != STYLE_GLASS && st != STYLE_FROSTED) return;
    if (dock_suppressed() || (!first_frame && !IsWindowVisible(d.hwnd)) ||
        (d.hide_target > 0.5f && d.hide_amt > 0.995f) || popup_covers(d.hwnd)) return;
    RECT rc = dock_bounds();
    float blur = appearance_blur(SURFACE_DOCK, st, cfg()->blur);
    HWND self[8];
    int n = app_windows(self, 8);
    int before = style();
    if (glass_capture_reduced(&d.glass, rc, (int)roundf(blur * d.scale), self, n, 2)) d.dirty = true;
    if (before != style()) update_theme();
}

static void paint_shelf(Canvas *c, float x, float y, float w, float h)
{
    const Theme *t = &d.theme;
    float s = d.scale;
    int st = style();
    float shadow_a = t->shadow * cfg()->shadow / 70.f;
    canvas_rrect_shadow(c, x, y, w, h, d.radius, d.shadow, 4.f * s, shadow_a);

    if ((st == STYLE_GLASS || st == STYLE_FROSTED) && dock_has_glass()) {
        GlassParams p = appearance_glass(SURFACE_DOCK, st, app.dark, s, cfg()->tint,
                                          cfg()->refraction, cfg()->highlight);
        if (d.hovering && d.hover_amt > 0.f) {
            float gw, gh;
            to_canvas(d.wave_u, d.mouse_v, 0.f, 0.f, &p.glow_x, &p.glow_y, &gw, &gh);
            p.glow_radius = d.shelf_h * 1.5f;
            p.glow = 0.5f * appearance_fraction(cfg()->highlight) * clampf(d.hover_amt, 0.f, 1.f);
        }
        glass_rrect(c, &d.glass, d.win_x, d.win_y, x, y, w, h, d.radius, &p);
        return;
    }
    canvas_rrect(c, x, y, w, h, d.radius, t->shelf, t->border, fmaxf(1.f, s));
    float hl = cfg()->highlight / 100.f * (app.dark ? 0.16f : 0.45f);
    if (hl > 0.f) {
        Rgba none = { 0, 0, 0, 0 }, rim = { 1.f, 1.f, 1.f, hl };
        canvas_rrect(c, x + s, y + s, w - 2.f * s, h - 2.f * s, fmaxf(0.f, d.radius - s), none, rim, fmaxf(1.f, s));
    }
}

static void draw_shelf(Canvas *c, float x, float y, float w, float h)
{
    c->smooth = true;
    paint_shelf(c, x, y, w, h);
    c->smooth = false;
}


static void icon_rect(const Slot *s, const Item *it, float v_base, float *x, float *y)
{
    float u = s->u + (s->w - s->size) * 0.5f;
    float v = v_base + bounce_offset(it->bounce_t) * d.bounce_h;
    float w, h;
    to_canvas(u, v, s->size, s->size, x, y, &w, &h);
}

static void draw_icon(Canvas *c, const Item *it, float x, float y, float size, float alpha, float bright)
{
    const IconMips *art = &it->icon;
    const Image *img = icon_pick(art, size);
    if (img && !is_launchpad(it) && cfg()->icon_shadow && art->shadow.px) {
        float pad = art->shadow_pad * size;
        canvas_image(c, &art->shadow, x - pad, y - pad + size * 0.045f, size + 2.f * pad,
                     alpha * (app.dark ? 0.55f : 0.36f), 1.f);
    }
    if (img)
        canvas_image(c, img, x, y, size, alpha, bright);
    else
        canvas_rrect(c, x + size * 0.08f, y + size * 0.08f, size * 0.84f, size * 0.84f, size * 0.22f,
                     (Rgba){ 0.55f, 0.57f, 0.62f, 0.9f * alpha }, (Rgba){ 0, 0, 0, 0 }, 0.f);
    if (!img)
        ui_draw_glyph(c, GL_APPWINDOW, x + size * 0.5f, y + size * 0.5f, (int)roundf(size * 0.49f),
                      (Rgba){1.f, 1.f, 1.f, alpha});
}

static float press_scale(int item)
{
    return item == d.press_item ? 1.f - 0.12f * d.press_amt : 1.f;
}

static void draw_overlay(Canvas *c, const Item *it, float x, float y, float size, float alpha)
{
    uint32_t px[TRAY_PX * TRAY_PX];
    for (int i = 0; i < it->nwin; i++) {
        int side = tray_host_overlay(it->wins[i], px);
        if (!side) continue;
        Image image = {side, side, px};
        float badge = roundf(size * 0.5f);
        canvas_image(c, &image, x + size - badge, y + size - badge, badge, alpha, 1.f);
        return;
    }
}

static bool has_windows(int idx);

static void drop_window_thumb(Item *it)
{
    if (it->thumb) DwmUnregisterThumbnail(it->thumb);
    if (it->thumb_low) DwmUnregisterThumbnail(it->thumb_low);
    it->thumb = it->thumb_low = NULL;
    it->thumb_shown = it->thumb_live = false;
}

static void open_window_thumb(Item *it)
{
    if (it->thumb) return;
    if (FAILED(DwmRegisterThumbnail(d.hwnd, it->transient_window, &it->thumb))) {
        it->thumb = NULL;
        return;
    }
    it->thumb_live = thumbnail_live(it->thumb, it->transient_window);
    if (it->thumb_live && FAILED(DwmRegisterThumbnail(d.hwnd, it->transient_window, &it->thumb_low))) it->thumb_low = NULL;
}

static void place_window_thumb(Item *it, RECT box, POINT notch, bool shown)
{
    shown = shown && it->thumb_live;
    if (shown == it->thumb_shown && (!shown || EqualRect(&box, &it->thumb_box))) return;
    it->thumb_box = box;
    it->thumb_shown = shown;
    SIZE source = { 0, 0 };
    if (!it->thumb || FAILED(DwmQueryThumbnailSourceSize(it->thumb, &source))) return;
    int w = box.right - box.left, h = box.bottom - box.top;
    int nx = (int)clampf((float)(notch.x - box.left), 0.f, (float)w), ny = (int)clampf((float)(notch.y - box.top), 0.f, (float)h);
    bool split = shown && w > 0 && h > 0;
    int sx = split ? MulDiv(source.cx, nx, w) : 0, sy = split ? MulDiv(source.cy, ny, h) : 0;
    thumbnail_crop(it->thumb, (RECT){ 0, 0, source.cx, sy }, (RECT){ box.left, box.top, box.right, box.top + ny },
                   255, split && ny > 0);
    thumbnail_crop(it->thumb_low, (RECT){ 0, sy, sx, source.cy }, (RECT){ box.left, box.top + ny, box.left + nx, box.bottom },
                   255, split && nx > 0 && ny < h);
}

static void hide_window_thumbs(void)
{
    for (int i = 0; i < d.count; i++)
        if (d.items[i].thumb && d.items[i].thumb_shown) place_window_thumb(&d.items[i], d.items[i].thumb_box, (POINT){0}, false);
}

static CanvasBox window_tile_card(const Item *it, float x, float y, float size)
{
    SIZE source = { 0, 0 };
    WINDOWPLACEMENT wp = { .length = sizeof wp };
    if (it->thumb_live) DwmQueryThumbnailSourceSize(it->thumb, &source);
    else if (GetWindowPlacement(it->transient_window, &wp)) {
        source.cx = wp.rcNormalPosition.right - wp.rcNormalPosition.left;
        source.cy = wp.rcNormalPosition.bottom - wp.rcNormalPosition.top;
    }
    float aspect = source.cx > 20 && source.cy > 20 ? clampf((float)source.cx / (float)source.cy, 0.7f, 2.2f) : 1.5f;
    float cell = vertical() ? size : size * 1.18f;
    float w = vertical() ? size * 0.96f : size * 1.14f, h = w / aspect;
    if (h > size * 0.88f) { h = size * 0.88f; w = h * aspect; }
    return (CanvasBox){ x + (cell - w) * 0.5f, y + (size - h) * 0.5f, w, h };
}

static void draw_window_tile(Canvas *c, Item *it, float x, float y, float size, float alpha, float bright)
{
    float s = d.scale;
    bool landing = d.min_active && it->transient_window == d.min_window;
    if (alpha > 0.f) open_window_thumb(it);
    CanvasBox card = window_tile_card(it, x, y, size);
    if (landing) alpha *= clampf(d.min_t / d.min_dur * 4.f - 3.f, 0.f, 1.f);
    float rad = fmaxf(4.f * s, size * 0.13f), pad = fmaxf(1.5f * s, size * 0.04f), badge = size * 0.44f;
    float bx = card.x + card.w - badge * 0.82f, by = card.y + card.h - badge * 0.82f, air = fmaxf(1.f, 1.2f * s);
    RECT box = { (LONG)lroundf(card.x + pad), (LONG)lroundf(card.y + pad),
                 (LONG)lroundf(card.x + card.w - pad), (LONG)lroundf(card.y + card.h - pad) };
    place_window_thumb(it, box, (POINT){ (LONG)floorf(bx - air), (LONG)floorf(by - air) }, alpha > 0.5f && !landing);
    if (alpha <= 0.f) return;

    bool hot = d.hot >= 0 && d.hot < d.count && &d.items[d.hot] == it;
    Rgba plate = app.dark ? (Rgba){ 0.17f, 0.17f, 0.19f, 0.94f * alpha } : (Rgba){ 0.98f, 0.98f, 0.99f, 0.96f * alpha };
    Rgba rim = app.dark ? (Rgba){ 1.f, 1.f, 1.f, (hot ? 0.55f : 0.26f) * alpha }
                        : (Rgba){ 0.f, 0.f, 0.f, (hot ? 0.38f : 0.16f) * alpha };
    canvas_rrect_shadow(c, card.x, card.y, card.w, card.h, rad, 7.f * s, 2.f * s, (app.dark ? 0.45f : 0.26f) * alpha);
    canvas_rrect(c, card.x, card.y, card.w, card.h, rad, plate, rim, fmaxf(1.f, 0.8f * s));

    const wchar_t *owner;
    const IconMips *art = dock_window_art(it->transient_window, &owner);
    if (it->thumb_live) {
        const Image *image = icon_pick(art ? art : &it->icon, badge);
        if (image) canvas_image(c, image, bx, by, badge, alpha, bright);
        return;
    }
    static const Rgba lights[] = { { 1.f, 0.37f, 0.34f, 1.f }, { 1.f, 0.74f, 0.18f, 1.f }, { 0.16f, 0.78f, 0.25f, 1.f } };
    float dot = fmaxf(1.f, size * 0.032f);
    for (int i = 0; i < (int)ARRAYSIZE(lights); i++) {
        Rgba light = lights[i];
        light.a = alpha;
        canvas_rrect(c, card.x + pad * 2.f + (float)i * dot * 3.2f, card.y + pad * 2.f, dot * 2.f, dot * 2.f, dot, light, light, 0.f);
    }
    float side = fminf(card.w, card.h) * 0.62f;
    const Image *image = icon_pick(art ? art : &it->icon, side);
    if (image)
        canvas_image(c, image, card.x + (card.w - side) * 0.5f, card.y + (card.h - side) * 0.5f + dot, side, alpha, bright);
}

static const float INDICATOR_SECONDS = 0.42f;

static void draw_indicators(Canvas *c, const Item *it, const Slot *sl, float v0)
{
    float s = d.scale;
    float front = clampf(it->front, 0.f, 1.f);
    int ndots = it->nwin < 4 ? it->nwin : 4;
    int hollow = it->minimized >= it->nwin ? ndots : it->minimized < ndots ? it->minimized : ndots - 1;
    float r = fmaxf(1.5f, 1.9f * s), gap = r * 2.f + fmaxf(2.f, 2.6f * s), stretch = r * 3.f * fmaxf(-0.2f, it->front);
    float u = sl->u + sl->w * 0.5f - (gap * (float)(ndots - 1) + stretch) * 0.5f - r;
    for (int k = 0; k < ndots; k++) {
        float active = k == 0 ? front : 0.f;
        Rgba fill = lerp_rgba(d.theme.dot, d.theme.active_dot, active), edge;
        fill.a *= sl->presence * (0.85f + 0.15f * front);
        edge = fill;
        if (k >= ndots - hollow) {
            fill.a *= active;
            edge.a *= 0.75f + 0.25f * active;
        }
        float length = 2.f * r + (k == 0 ? stretch : 0.f), x, y, w, h;
        to_canvas(u, v0 + d.pad * 0.42f - r, length, 2.f * r, &x, &y, &w, &h);
        canvas_rrect(c, x, y, w, h, r, fill, edge, k < ndots - hollow || active >= 1.f ? 0.f : fmaxf(1.f, 0.8f * s));
        u += length + gap - 2.f * r;
    }
}

static void draw_poof(Canvas *c)
{
    if (d.poof_t < 0.f) return;
    float size = d.poof_size, cx = d.poof_x + size * 0.5f, cy = d.poof_y + size * 0.5f;
    for (int i = 0; i < MOTION_POOF_PUFFS; i++) {
        MotionPuff puff = motion_poof(i, d.poof_t);
        float r = puff.radius * size, tone = app.dark ? 0.86f : 0.95f;
        canvas_rrect(c, cx + puff.x * size - r, cy + puff.y * size - r, 2.f * r, 2.f * r, r,
                     (Rgba){ tone, tone, tone + 0.03f, puff.alpha }, (Rgba){ 0 }, 0.f);
    }
}

static void start_poof(const Item *it)
{
    if (it->kind != ITEM_APP || it->recycle_bin || system_reduces_motion()) return;
    d.poof_t = 0.f;
    d.poof_x = d.drag_x;
    d.poof_y = d.drag_y;
    d.poof_size = d.drag_size;
    d.animating = true;
    app_wake();
}

static void draw_label(Canvas *c, const Item *it, const Slot *hs, float v_top)
{
    const Theme *t = &d.theme;
    float s = d.scale;
    if (wcscmp(d.label_text, it->label) != 0) {
        mask_free(&d.label);
        wcsncpy(d.label_text, it->label, 127);
        d.label_text[127] = 0;
        text_mask(it->label, ui_font(), (int)roundf(13.f * s), FW_MEDIUM, &d.label);
    }
    if (!d.label.a) return;
    float padx = 11.f * s;
    float pw = (float)d.label.w + 2.f * padx, ph = d.label_h;
    float cu = hs->u + hs->w * 0.5f;
    float gap = cfg()->label_gap * s;
    float px, py;
    if (d.pos == POS_LEFT) {
        px = v_top + gap;
        py = cu - ph * 0.5f;
    } else if (d.pos == POS_RIGHT) {
        px = (float)d.win_w - v_top - gap - pw;
        py = cu - ph * 0.5f;
    } else {
        px = cu - pw * 0.5f;
        py = (float)d.win_h - v_top - gap - ph;
    }
    px = clampf(px, 2.f, (float)d.win_w - pw - 2.f);
    py = clampf(py, 2.f, (float)d.win_h - ph - 2.f);
    float a = cfg()->zoom_trigger ? 1.f : clampf(d.hover_amt * 1.4f - 0.2f, 0.f, 1.f);
    Rgba pill = t->pill, pb = t->pill_border, tx = t->text;
    pill.a *= a; pb.a *= a; tx.a *= a;
    canvas_rrect_shadow(c, px, py, pw, ph, ph * 0.5f, 9.f * s, 2.f * s, 0.20f * a);
    canvas_rrect(c, px, py, pw, ph, ph * 0.5f, pill, pb, fmaxf(1.f, s * 0.75f));
    canvas_mask(c, &d.label, (int)lroundf(px + padx), (int)lroundf(py + (ph - (float)d.label.h) * 0.5f), tx);
}

static void render(void)
{
    Canvas *c = &d.cv;
    if (!c->px) return;
    uint64_t render_started = d.slide_start ? trace_time_us() : 0;
    canvas_clear(c);
    build_slots();

    bool magnification_preview = settings_preview_magnification();
    float hover = magnification_preview ? 1.f : clampf(d.hover_amt, 0.f, 1.06f);
    float su, sw;
    float wave = magnification_preview ? d.along * .5f : d.dragging ? d.mouse_u : d.wave_u;
    layout(d.along * 0.5f, hover, wave, true, &su, &sw);
    d.shelf_u = su;
    d.shelf_w = sw;

    const Theme *t = &d.theme;
    float s = d.scale;
    float hide = clampf(d.hide_amt, 0.f, 1.f);
    bool fade_hide = system_reduces_motion();
    float off = (fade_hide ? (hide > 0.995f ? 1.f : 0.f) : hide) * (d.shelf_h + d.margin + d.shadow);
    int window_alpha = fade_hide && hide <= 0.995f ? (int)lroundf(255.f * (1.f - hide)) : 255;
    float v0 = d.margin - off;
    float v_icon = v0 + d.pad;
    d.icon_v = v_icon;
    bool hidden = hide > 0.995f;

    d.hot = d.dragging ? -1 : pointer_slot(false);

    float shx = 0, shy = 0, shw = 0, shh = 0;
    if (!hidden && d.nslots > 0) {
        to_canvas(su, v0, sw, d.shelf_h, &shx, &shy, &shw, &shh);
        draw_shelf(c, shx, shy, shw, shh);

        if ((d.on_icon || d.dragging) && d.M > d.B) {
            float bx, by, bw, bh;
            to_canvas(su, v0 + d.shelf_h, sw, d.M - d.B + d.pad + 4.f * s, &bx, &by, &bw, &bh);
            canvas_fill_rect(c, bx, by, bw, bh, (Rgba){ 0.f, 0.f, 0.f, 1.f / 255.f });
        }

        for (int i = 0; i < d.nslots; i++) {
            const Slot *sl = &d.slots[i];
            if (sl->sep) {
                if (d.dragging && sl->item >= 0 && sl->item == d.drag_item) continue;
                float lh = d.shelf_h - 2.f * d.pad * 1.15f;
                float lw = fmaxf(1.f, s);
                float lx, ly, lww, lhh;
                to_canvas(sl->u + sl->w * 0.5f - lw * 0.5f, v0 + (d.shelf_h - lh) * 0.5f, lw, lh,
                          &lx, &ly, &lww, &lhh);
                Rgba col = t->sep;
                col.a *= sl->presence;
                canvas_fill_rect(c, lx, ly, lww, lhh, col);
                continue;
            }
            Item *it = &d.items[sl->item];
            float ix, iy;
            icon_rect(sl, it, v_icon, &ix, &iy);
            if (!(d.dragging && sl->item == d.drag_item)) {
                float bright = (d.pressed == sl->item && d.hot == sl->item && !d.dragging) ? 0.72f : 1.f;
                float scale = press_scale(sl->item), shift = sl->size * (1.f - scale) * 0.5f;
                if (it->kind == ITEM_WINDOW)
                    draw_window_tile(c, it, ix + shift, iy + shift, sl->size * scale,
                                     window_alpha > 127 ? sl->presence : 0.f, bright);
                else draw_icon(c, it, ix + shift, iy + shift, sl->size * scale, sl->presence, bright);
                draw_overlay(c, it, ix, iy, sl->size, sl->presence);
            }

            if (cfg()->indicators && it->nwin > 0) draw_indicators(c, it, sl, v0);
            if (it->attention) {
                float r = fmaxf(4.f * s, sl->size * 0.11f);
                float bx = ix + sl->size * 0.86f - r, by = iy + sl->size * 0.12f - r;
                canvas_rrect(c, bx, by, 2.f * r, 2.f * r, r, (Rgba){ 1.f, 0.23f, 0.19f, sl->presence },
                             (Rgba){ 1.f, 1.f, 1.f, 0.9f * sl->presence }, fmaxf(1.f, 1.2f * s));
            }
        }

        if (d.dragging && d.drag_item >= 0 && d.drag_item < d.count) {
            const Item *it = &d.items[d.drag_item];
            float size = d.B * 1.05f;
            float x, y, w, h;
            float held = d.mouse_u;
            if (!d.drag_remove && !system_reduces_motion())
                held = motion_rubber_band(held, su + d.pad + d.B * 0.5f, su + sw - d.pad - d.B * 0.5f, d.B);
            to_canvas(held - size * 0.5f, fmaxf(v_icon, d.mouse_v - size * 0.5f), size, size, &x, &y, &w, &h);
            x = clampf(x, 0.f, (float)d.win_w - size);
            y = clampf(y, 0.f, (float)d.win_h - size);
            d.drag_x = x;
            d.drag_y = y;
            d.drag_size = size;
            if (it->kind == ITEM_SEPARATOR) {
                float lx, ly, lw, lh;
                to_canvas(d.mouse_u - d.scale, v_icon, fmaxf(1.f, d.scale), d.B, &lx, &ly, &lw, &lh);
                Rgba col = t->sep;
                col.a *= d.drag_remove ? 0.45f : 1.f;
                canvas_fill_rect(c, lx, ly, lw, lh, col);
            } else draw_icon(c, it, x, y, size, d.drag_remove ? 0.45f : 0.95f, 1.f);
        }

        if (cfg()->labels && d.hot >= 0 && d.pressed < 0 && !d.menu_open && !preview_visible()) {
            const Slot *hs = slot_of(d.hot);
            if (hs) {
                const Item *it = &d.items[d.hot];
                float top = v_icon + hs->size + bounce_offset(it->bounce_t) * d.bounce_h;
                draw_label(c, it, hs, top);
                if (d.preview_wait == d.hot && !d.preview_label_logged) {
                    d.preview_label_logged = true;
                    trace("dock: name before preview for %ls", it->label);
                }
            }
        }
    }

    if (hidden) hide_window_thumbs();
    draw_poof(c);

    if (cfg()->autohide || (cfg()->intellihide && !cfg()->reserve_space)) {
        float bw = fmaxf(sw, d.B * 3.f), x, y, w, h;
        to_canvas(d.along * 0.5f - bw * 0.5f, 0.f, bw, 2.f, &x, &y, &w, &h);
        canvas_fill_rect(c, x, y, w, h, (Rgba){ 0.f, 0.f, 0.f, 1.f / 255.f });
    }

    uint64_t rendered = render_started ? trace_time_us() : 0;
    app_frame_submission(d.hwnd, canvas_present_alpha(c, d.hwnd, d.win_x, d.win_y, window_alpha));
    place_backdrop(shx, shy, shw, shh, !hidden && d.nslots > 0 && off < d.shelf_h && window_alpha > 127);
    if (rendered) {
        uint64_t finished = trace_time_us();
        uint64_t draw = rendered - render_started, present = finished - rendered;
        if (draw > d.slide_draw_max) d.slide_draw_max = draw;
        if (present > d.slide_present_max) d.slide_present_max = present;
        if (d.slide_frames++ == 0) d.slide_first = finished - d.slide_start;
        if (d.hide_amt == d.hide_target && fabsf(d.hide_vel) < 0.02f) {
            trace("dock slide: %s frames=%u first=%llu us total=%llu us draw_max=%llu us submit_max=%llu us",
                  d.hide_target > 0.5f ? "hide" : "show", d.slide_frames,
                  (unsigned long long)d.slide_first, (unsigned long long)(finished - d.slide_start),
                  (unsigned long long)d.slide_draw_max, (unsigned long long)d.slide_present_max);
            d.slide_start = 0;
        }
    }
    d.dirty = false;
}

static bool fs_can_reveal(void)
{
    return cfg()->autohide || (cfg()->intellihide && !cfg()->reserve_space);
}

static bool dock_suppressed(void)
{
    return app.fullscreen && !d.fs_revealed;
}

static bool fs_allows_popup(void)
{
    QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
    return FAILED(SHQueryUserNotificationState(&state)) || state != QUNS_RUNNING_D3D_FULL_SCREEN;
}

static bool wants_hide(void)
{
    return (app.fullscreen && fs_can_reveal()) ||
           hide_requested(cfg()->autohide, cfg()->intellihide, cfg()->reserve_space, d.overlaps_active);
}

static bool dock_interacting(void)
{
    return d.hovering || d.edge_hover || d.dragging || d.drag_armed || d.drag_over || d.pressed >= 0 ||
           d.menu_open || preview_visible();
}

static void set_hide_target(float fraction)
{
    if (d.hide_target == fraction) return;
    d.hide_target = fraction;
    if (fraction == 0.f && !dock_has_glass()) d.need_capture = true;
    d.slide_start = trace_time_us();
    d.slide_frames = 0;
    d.slide_draw_max = d.slide_present_max = 0;
    d.animating = true;
    app_wake();
}

bool dock_edge_hit(POINT point)
{
    if (!d.hwnd || (app.fullscreen ? !fs_can_reveal() : !wants_hide()) || d.rest_w <= 0.f) return false;
    RECT r = dock_bounds();
    HideRect bounds = {r.left, r.top, r.right, r.bottom};
    HideRect screen = {d.mon.left, d.mon.top, d.mon.right, d.mon.bottom};
    HideEdge edge = d.pos == POS_LEFT ? HIDE_EDGE_LEFT :
                    d.pos == POS_RIGHT ? HIDE_EDGE_RIGHT : HIDE_EDGE_BOTTOM;
    return hide_edge_hit(bounds, screen, edge, point.x, point.y, (long)ceilf(3.f * d.scale));
}

static void dock_edge_update(void)
{
    POINT point;
    bool active = GetCursorPos(&point) && dock_edge_hit(point);
    if (active == d.edge_hover) return;
    d.edge_hover = active;
    if (active) {
        if (app.fullscreen && !d.fs_revealed) {
            if (!fs_allows_popup()) {
                d.edge_hover = false;
                return;
            }
            d.fs_revealed = true;
            d.hide_amt = d.hide_target = 1.f;
            d.hide_vel = 0.f;
            ShowWindow(d.hwnd, SW_SHOWNOACTIVATE);
            SetWindowPos(d.hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                         SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
            d.need_capture = true;
        }
        KillTimer(d.hwnd, TIMER_HIDE);
        KillTimer(d.hwnd, TIMER_AUTOHIDE0);
        set_hide_target(0.f);
        trace("dock: edge reveal");
    } else if (wants_hide() && !dock_interacting() && WindowFromPoint(point) != d.hwnd) {
        SetTimer(d.hwnd, TIMER_HIDE, (UINT)cfg()->hide_delay, NULL);
    }
}

static RECT shelf_rect(void)
{
    float x, y, w, h, length = fminf(d.rest_w, d.along);
    to_canvas((d.along - length)*0.5f, d.margin, length, d.shelf_h, &x, &y, &w, &h);
    return (RECT){d.win_x + (LONG)floorf(x), d.win_y + (LONG)floorf(y),
                  d.win_x + (LONG)ceilf(x+w), d.win_y + (LONG)ceilf(y+h)};
}

bool dock_bottom_shelf(RECT *out)
{
    if (!d.hwnd || vertical() || d.rest_w <= 0.f) return false;
    *out = shelf_rect();
    return true;
}

static bool foreground_overlaps(HWND fg)
{
    if (window_is_desktop(fg) || window_is_taskbar(fg) || app_owns(fg) ||
        !IsWindowVisible(fg) || IsIconic(fg) || d.rest_w <= 0.f) return false;
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(fg, DWMWA_CLOAKED, &cloaked, sizeof cloaked)) && cloaked) return false;
    RECT r;
    if (FAILED(DwmGetWindowAttribute(fg, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof r)) && !GetWindowRect(fg, &r))
        return false;
    RECT shelf = shelf_rect();
    HideRect visible = {shelf.left, shelf.top, shelf.right, shelf.bottom};
    long threshold = (long)fmaxf(1.f, roundf((d.overlaps_active ? 1.f : 2.f)*d.scale));
    return hide_intersects(visible, (HideRect){r.left,r.top,r.right,r.bottom}, threshold);
}

static void quiet_system_minimize(HWND window)
{
    if (cfg()->minimize_effect == MINIMIZE_NONE || system_reduces_motion() || window_is_desktop(window) ||
        window_is_taskbar(window)) window = NULL;
    if (window == d.min_quiet) return;
    BOOL off = FALSE, on = TRUE;
    if (d.min_quiet) DwmSetWindowAttribute(d.min_quiet, DWMWA_TRANSITIONS_FORCEDISABLED, &off, sizeof off);
    if (window) DwmSetWindowAttribute(window, DWMWA_TRANSITIONS_FORCEDISABLED, &on, sizeof on);
    d.min_quiet = window;
}

void dock_foreground_changed(HWND active)
{
    if (!d.hwnd) return;
    bool own = app_owns(active);
    if (!own) quiet_system_minimize(active);
    if ((!own || active == settings_hwnd()) && active != d.front) {
        d.front = active;
        d.dirty = true;
        app_wake();
    }
    if (app.fullscreen || own) return;
    bool previous = d.overlaps_active;
    d.overlaps_active = cfg()->intellihide && !cfg()->autohide && !cfg()->reserve_space &&
                        foreground_overlaps(active);
    if (previous != d.overlaps_active)
        trace("dock: IntelliHide overlap=%d", (int)d.overlaps_active);
    if (cfg()->autohide) return;
    if (!wants_hide()) {
        KillTimer(d.hwnd, TIMER_HIDE);
        set_hide_target(0.f);
    } else if (!dock_interacting() && d.hide_target == 0.f) {
        KillTimer(d.hwnd, TIMER_HIDE);
        set_hide_target(1.f);
    }
}

void dock_preview_closed(void)
{
    if (d.hwnd && !dock_suppressed() && wants_hide() && !dock_interacting())
        SetTimer(d.hwnd, TIMER_HIDE, (UINT)cfg()->hide_delay, NULL);
}


static void press_clear(void)
{
    d.press_item = -1;
    d.press_amt = d.press_vel = 0.f;
}

static void press_start(int item)
{
    press_clear();
    if (item < 0 || system_reduces_motion()) return;
    d.press_item = item;
    d.press_amt = 1.f;
}

static bool press_step(float dt)
{
    if (d.press_item < 0) return false;
    if (d.pressed == d.press_item && !d.dragging) return false;
    MotionPreset preset = cfg()->easing == EASE_SMOOTH ? MOTION_UI : MOTION_ELASTIC;
    d.dirty = true;
    if (motion_spring_preset(&d.press_amt, &d.press_vel, 0.f, dt, 0.24f, preset, 0.004f)) return true;
    d.press_item = -1;
    return false;
}

static Item *window_item(HWND window);
static void scan_apps(bool animate_in);

static void min_anim_stop(void)
{
    for (int i = 0; i < d.min_strips; i++) DwmUnregisterThumbnail(d.min_strip[i]);
    d.min_strips = 0;
    if (d.min_overlay) DestroyWindow(d.min_overlay);
    d.min_overlay = NULL;
    d.min_active = false;
    d.min_window = NULL;
    d.dirty = true;
}

static RECT min_anim_target(bool *tile)
{
    Item *it = window_item(d.min_window);
    const Slot *sl = it ? slot_of((int)(it - d.items)) : NULL;
    *tile = sl != NULL;
    for (int i = 0; !sl && i < d.count; i++)
        if (d.items[i].kind == ITEM_APP && apps_owns_window(&d.items[i], d.min_window)) sl = slot_of(i);
    float x, y, w, h;
    if (*tile) {
        to_canvas(sl->u + (sl->w - sl->size) * 0.5f, d.margin + d.pad, sl->size, sl->size, &x, &y, &w, &h);
        CanvasBox card = window_tile_card(it, x, y, sl->size);
        x = card.x;
        y = card.y;
        w = card.w;
        h = card.h;
    } else if (sl) to_canvas(sl->u + (sl->w - d.B * 0.7f) * 0.5f, d.margin + d.pad + d.B * 0.15f, d.B * 0.7f, d.B * 0.7f, &x, &y, &w, &h);
    else {
        RECT shelf = shelf_rect();
        x = (float)(shelf.left + shelf.right) * 0.5f - d.B * 0.35f - (float)d.win_x;
        y = (float)(shelf.top + shelf.bottom) * 0.5f - d.B * 0.35f - (float)d.win_y;
        w = h = d.B * 0.7f;
    }
    RECT to = { d.win_x + (LONG)lroundf(x), d.win_y + (LONG)lroundf(y),
                d.win_x + (LONG)lroundf(x + w), d.win_y + (LONG)lroundf(y + h) };
    return to;
}

static float smooth_step(float x)
{
    x = clampf(x, 0.f, 1.f);
    return x * x * (3.f - 2.f * x);
}

typedef struct GeniePath { float start, end, target_start, target_end, bend, pull; } GeniePath;

static float genie_flow(const GeniePath *path, float v)
{
    float at = path->start + v * (path->end - path->start);
    at += path->bend * v * v * fmaxf(0.f, path->target_start - path->end);
    at += path->pull * (path->target_start - path->start);
    float limit = path->target_start + v * (path->target_end - path->target_start);
    return at > limit ? at + (limit - at) * path->bend : at;
}

static void genie_place(float p, RECT to, BYTE opacity)
{
    RECT from = d.min_from;
    bool left = d.pos == POS_LEFT, side = vertical();
    GeniePath path = { .bend = smooth_step(p / 0.45f), .pull = smooth_step((p - 0.14f) / 0.86f) };
    path.start = (float)(left ? -from.right : side ? from.left : from.top);
    path.end = (float)(left ? -from.left : side ? from.right : from.bottom);
    path.target_start = (float)(left ? -to.right : side ? to.left : to.top);
    path.target_end = (float)(left ? -to.left : side ? to.right : to.bottom);
    float a0 = (float)(side ? from.top : from.left), b0 = (float)(side ? from.bottom : from.right);
    float a1 = (float)(side ? to.top : to.left), b1 = (float)(side ? to.bottom : to.right);
    float run = fmaxf(1.f, path.target_start - path.start), far_edge = genie_flow(&path, 1.f);
    int depth = side ? d.min_source.cx : d.min_source.cy, breadth = side ? d.min_source.cy : d.min_source.cx;
    for (int i = d.min_strips - 1; i >= 0; i--) {
        float near_edge = genie_flow(&path, (float)i / (float)d.min_strips);
        float pinch = smooth_step(((near_edge + far_edge) * 0.5f - path.start) / run) * path.bend;
        LONG a = lroundf(a0 + (a1 - a0) * pinch), b = lroundf(b0 + (b1 - b0) * pinch);
        LONG m0 = lroundf(near_edge), m1 = lroundf(far_edge);
        LONG s0 = depth * i / d.min_strips, s1 = depth * (i + 1) / d.min_strips;
        RECT box = left ? (RECT){ -m1, a, -m0, b } : side ? (RECT){ m0, a, m1, b } : (RECT){ a, m0, b, m1 };
        RECT source = left ? (RECT){ depth - s1, 0, depth - s0, breadth }
                    : side ? (RECT){ s0, 0, s1, breadth } : (RECT){ 0, s0, breadth, s1 };
        OffsetRect(&box, -d.min_screen.left, -d.min_screen.top);
        thumbnail_crop(d.min_strip[i], source, box, opacity, m1 > m0);
        far_edge = near_edge;
    }
}

static void min_anim_apply(void)
{
    bool tile;
    RECT to = min_anim_target(&tile), from = d.min_from;
    float p = clampf(d.min_t / d.min_dur, 0.f, 1.f);
    BYTE opacity = (BYTE)lroundf(255.f * (tile ? 1.f : 1.f - smooth_step(p * 4.f - 3.f)));
    if (d.min_genie) {
        genie_place(p, to, opacity);
        return;
    }
    float e = smooth_step(p);
    RECT box = { from.left + lroundf((float)(to.left - from.left) * e), from.top + lroundf((float)(to.top - from.top) * e),
                 from.right + lroundf((float)(to.right - from.right) * e),
                 from.bottom + lroundf((float)(to.bottom - from.bottom) * e) };
    OffsetRect(&box, -d.min_screen.left, -d.min_screen.top);
    thumbnail_crop(d.min_strip[0], (RECT){ 0, 0, d.min_source.cx, d.min_source.cy }, box, opacity, true);
}

static bool min_anim_step(float dt)
{
    if (!d.min_active) return false;
    d.min_t += dt;
    d.dirty = true;
    if (d.min_t >= d.min_dur || !IsWindow(d.min_window) || !IsIconic(d.min_window)) {
        min_anim_stop();
        return false;
    }
    min_anim_apply();
    return true;
}

static bool window_rest_bounds(HWND window, RECT *out)
{
    WINDOWPLACEMENT wp = { .length = sizeof wp };
    if (!GetWindowPlacement(window, &wp)) return false;
    MONITORINFO info = { .cbSize = sizeof info };
    if (!GetMonitorInfoW(MonitorFromRect(&wp.rcNormalPosition, MONITOR_DEFAULTTONEAREST), &info)) return false;
    *out = wp.flags & WPF_RESTORETOMAXIMIZED ? info.rcWork : wp.rcNormalPosition;
    if (!(wp.flags & WPF_RESTORETOMAXIMIZED) && !(GetWindowLongW(window, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
        OffsetRect(out, info.rcWork.left - info.rcMonitor.left, info.rcWork.top - info.rcMonitor.top);
    return out->right - out->left >= 40 && out->bottom - out->top >= 40;
}

void dock_window_minimized(HWND window)
{
    if (!d.hwnd || app.fullscreen || cfg()->minimize_effect == MINIMIZE_NONE || system_reduces_motion() ||
        !IsWindow(window) || !IsIconic(window) || app_owns(window) || window_is_desktop(window) ||
        window_is_taskbar(window)) return;
    uint64_t began = trace_time_us();
    min_anim_stop();
    RECT from;
    if (!window_rest_bounds(window, &from)) return;
    d.min_overlay = win_overlay(L"DockMinAnim", WS_EX_NOREDIRECTIONBITMAP);
    if (!d.min_overlay) return;
    d.min_genie = cfg()->minimize_effect == MINIMIZE_GENIE;
    if (SUCCEEDED(DwmRegisterThumbnail(d.min_overlay, window, &d.min_strip[0]))) d.min_strips = 1;
    if (!d.min_strips || !thumbnail_live(d.min_strip[0], window) ||
        FAILED(DwmQueryThumbnailSourceSize(d.min_strip[0], &d.min_source))) {
        min_anim_stop();
        return;
    }
    from.left += (from.right - from.left - d.min_source.cx) / 2;
    from.right = from.left + d.min_source.cx;
    from.bottom = from.top + d.min_source.cy;
    MONITORINFO info = { .cbSize = sizeof info };
    GetMonitorInfoW(MonitorFromRect(&from, MONITOR_DEFAULTTONEAREST), &info);
    UnionRect(&d.min_screen, &info.rcMonitor, &(RECT){ d.win_x, d.win_y, d.win_x + d.win_w, d.win_y + d.win_h });
    d.min_window = window;
    d.min_from = from;
    d.min_t = 0.f;
    d.min_dur = d.min_genie ? 0.46f : 0.24f;
    d.min_active = true;
    SetLayeredWindowAttributes(d.min_overlay, 0, 255, LWA_ALPHA);
    OffsetRect(&from, -d.min_screen.left, -d.min_screen.top);
    thumbnail_crop(d.min_strip[0], (RECT){ 0, 0, d.min_source.cx, d.min_source.cy }, from, 255, true);
    SetWindowPos(d.min_overlay, HWND_TOPMOST, d.min_screen.left, d.min_screen.top,
                 d.min_screen.right - d.min_screen.left, d.min_screen.bottom - d.min_screen.top,
                 SWP_NOACTIVATE | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
    while (d.min_genie && d.min_strips < GENIE_STRIPS &&
           SUCCEEDED(DwmRegisterThumbnail(d.min_overlay, window, &d.min_strip[d.min_strips]))) d.min_strips++;
    d.min_genie = d.min_strips == GENIE_STRIPS;
    scan_apps(true);
    trace("dock: minimize genie=%d strips=%d setup=%u us", (int)d.min_genie, d.min_strips,
          (unsigned)(trace_time_us() - began));
    d.animating = true;
    app_wake();
}

static void tick(float dt)
{
    const Config *c = cfg();
    bool reduced = system_reduces_motion();
    bool spring = c->easing != EASE_SMOOTH && !reduced;
    bool fluid = c->easing == EASE_FLUID && !reduced;
    bool moving = false;
    track_icon();
    float mag = c->magnify_speed / 1000.f;
    bool magnify = c->zoom_trigger ? d.pressed >= 0 || d.dragging || GetTickCount64() < d.zoom_until
                                   : d.on_icon || d.dragging;
    if (magnify && !d.dragging && d.M > d.B) {
        float old = d.wave_u;
        moving |= motion_spring(&d.wave_u, &d.wave_vel, d.mouse_u, dt,
                                8.f / clampf(mag*0.37f, 0.045f, 0.14f), fluid ? 0.78f : 1.f, 0.15f*d.scale);
        if (old != d.wave_u) d.dirty = true;
    } else if (d.dragging || d.hover_amt <= 0.f) {
        d.wave_u = d.mouse_u;
        d.wave_vel = 0.f;
    }
    moving |= animate(&d.hover_amt, &d.hover_vel, magnify ? 1.f : 0.f, dt,
                      d.on_icon ? mag : mag * 2.f, spring);
    float before = d.hide_amt;
    float slide = c->hide_speed / 1000.f;
    moving |= animate(&d.hide_amt, &d.hide_vel, d.hide_target, dt, reduced ? fminf(slide, 0.12f) : slide, spring);
    if (before != d.hide_amt) d.dirty = true;
    if (d.fs_revealed && d.hide_target >= 1.f && d.hide_amt >= 0.995f) {
        d.fs_revealed = false;
        d.hovering = d.on_icon = d.tracking = false;
        ShowWindow(d.hwnd, SW_HIDE);
        place_backdrop(0, 0, 0, 0, false);
    }
    moving |= press_step(dt);
    moving |= min_anim_step(dt);
    if (d.poof_t >= 0.f) {
        d.poof_t += dt;
        if (d.poof_t >= MOTION_POOF_SECONDS) d.poof_t = -1.f;
        d.dirty = moving = true;
    }

    bool removed = false;
    int w = 0;
    for (int i = 0; i < d.count; i++) {
        Item *it = &d.items[i];
        moving |= animate(&it->presence, NULL, it->presence_target, dt, c->fade_speed / 1000.f, false);
        moving |= animate(&it->front, &it->front_vel, it->nwin && apps_owns_window(it, d.front) ? 1.f : 0.f, dt,
                          reduced ? 0.01f : INDICATOR_SECONDS, spring);
        if (it->bounce_t >= 0.f) {
            it->bounce_t += dt;
            if (it->bounce_t >= c->bounce_duration / 1000.f) it->bounce_t = -1.f;
            else moving = true;
        }
        if (!it->pinned && !it->alive && it->presence <= 0.f) {
            icon_free(&it->icon);
            drop_window_thumb(it);
            removed = true;
            if (d.drag_item == i) d.drag_item = -1;
            continue;
        }
        if (w != i) d.items[w] = *it;
        w++;
    }
    d.count = w;
    if (removed) {
        d.hot = d.pressed = -1;
        press_clear();
        update_geometry();
    }
    d.animating = moving;
}


static Item *window_item(HWND window)
{
    for (int i = 0; i < d.count; i++)
        if (d.items[i].kind == ITEM_WINDOW && d.items[i].transient_window == window) return &d.items[i];
    return NULL;
}

static bool sync_minimized(void)
{
    bool changed = false, added = false;
    for (int i = 0; i < d.count; i++) d.items[i].seen = false;
    int apps = d.count;
    for (int i = 0; cfg()->minimized_windows && i < apps; i++) {
        if (d.items[i].kind != ITEM_APP || !d.items[i].minimized) continue;
        for (int k = 0; k < d.items[i].nwin; k++) {
            HWND window = d.items[i].wins[k];
            if (!IsIconic(window)) continue;
            Item *it = window_item(window);
            if (!it) {
                if (d.count >= APP_MAX_ITEMS) break;
                it = &d.items[d.count++];
                *it = (Item){ .kind = ITEM_WINDOW, .transient_window = window, .entry = -1, .bounce_t = -1.f };
                added = true;
            }
            if (!GetWindowTextW(window, it->label, ARRAYSIZE(it->label))) wcscpy(it->label, d.items[i].label);
            it->seen = true;
        }
    }
    for (int i = 0; i < d.count; i++) {
        Item *it = &d.items[i];
        if (it->kind != ITEM_WINDOW || it->alive == it->seen) continue;
        it->alive = it->seen;
        it->presence_target = it->seen ? 1.f : 0.f;
        if (!it->seen) drop_window_thumb(it);
        changed = true;
    }
    if (added && d.icon_px > 0) {
        load_missing_icons();
        update_geometry();
    }
    return changed;
}

static void scan_apps(bool animate_in)
{
    HWND self[8];
    int nself = app_windows(self, 8);
    if (d.backdrop && nself < 8) self[nself++] = d.backdrop;
    HWND settings = settings_hwnd();
    ScanResult r = apps_scan(d.items, &d.count, APP_MAX_ITEMS, cfg()->show_running, self, nself, settings);
    if (r.added && d.icon_px > 0) {
        load_missing_icons();
        update_geometry();
    }
    r.changed |= sync_minimized();
    if (!animate_in)
        for (int i = 0; i < d.count; i++) d.items[i].presence = d.items[i].presence_target;
    if (r.changed) {
        d.dirty = true;
        d.animating = true;
    }
    bool listed = false;
    for (int i = 0; settings && i < d.count && !listed; i++)
        listed = d.items[i].alive && d.items[i].transient_window == settings && d.items[i].nwin > 0;
    if (listed != d.settings_listed) {
        d.settings_listed = listed;
        trace("dock: settings listed=%d", (int)listed);
    }
    app_wake();
}

void dock_windows_changed(void)
{
    if (d.hwnd) SetTimer(d.hwnd, TIMER_SCAN, 150, NULL);
}

static void start_bounce(Item *it)
{
    if (!cfg()->bounce || system_reduces_motion()) return;
    it->bounce_t = 0.f;
    d.animating = true;
    app_wake();
}

static void rebuild_items(void)
{
    int oldn = d.count;
    Item *old = oldn ? malloc(sizeof(Item) * (size_t)oldn) : NULL;
    if (oldn && !old) return;
    if (old) memcpy(old, d.items, sizeof(Item) * (size_t)oldn);
    press_clear();
    bool used[APP_MAX_ITEMS];
    memset(used, 0, sizeof used);

    int n = 0;
    if (cfg()->launchpad_icon) {
        Item *it = &d.items[n++];
        memset(it, 0, sizeof *it);
        it->kind = ITEM_APP;
        it->pinned = true;
        it->alive = true;
        it->entry = -1;
        it->bounce_t = -1.f;
        it->presence_target = 1.f;
        wcscpy(it->path, LAUNCHPAD_PATH);
        wcscpy(it->label, L"Launcher");
        for (int j = 0; j < oldn; j++)
            if (!used[j] && is_launchpad(&old[j])) {
                used[j] = true;
                it->icon = old[j].icon;
                it->has_icon = old[j].has_icon;
                it->presence = old[j].presence;
                it->front = old[j].front;
                it->front_vel = old[j].front_vel;
                old[j].has_icon = false;
                break;
            }
    }
    for (int i = 0; i < app.napps && n < APP_MAX_ITEMS; i++) {
        const AppEntry *e = &app.apps[i];
        Item *it = &d.items[n];
        memset(it, 0, sizeof *it);
        it->kind = e->separator ? ITEM_SEPARATOR : ITEM_APP;
        it->pinned = true;
        it->alive = true;
        it->entry = e->entry;
        it->bounce_t = -1.f;
        it->presence = 0.f;
        it->presence_target = 1.f;
        wcsncpy(it->path, e->path, PATH_CAP - 1);
        wcsncpy(it->label, e->label, 127);
        wcsncpy(it->args, e->args, 511);
        wcscpy(it->icon_file, e->icon_file);
        it->recycle_bin = !e->separator && is_recycle_bin(it->path);
        item_resolve(it);
        for (int j = 0; j < oldn; j++) {
            if (used[j] || old[j].kind != it->kind) continue;
            bool same = it->kind == ITEM_SEPARATOR ? old[j].entry == it->entry && old[j].pinned
                                                   : !_wcsicmp(old[j].path, it->path);
            if (!same) continue;
            used[j] = true;
            if (_wcsicmp(it->icon_file, old[j].icon_file) == 0) {
                it->icon = old[j].icon;
                it->has_icon = old[j].has_icon;
                old[j].has_icon = false;
            }
            memcpy(it->wins, old[j].wins, sizeof it->wins);
            memcpy(it->order, old[j].order, sizeof it->order);
            it->nwin = old[j].nwin;
            it->attention = old[j].attention;
            it->presence = old[j].presence;
            it->front = old[j].front;
            it->front_vel = old[j].front_vel;
            it->bounce_t = old[j].bounce_t;
            break;
        }
        n++;
    }
    HWND settings = settings_hwnd();
    for (int j = 0; j < oldn && n < APP_MAX_ITEMS; j++) {
        if (old[j].kind == ITEM_WINDOW) {
            d.items[n++] = old[j];
            used[j] = true;
            old[j].has_icon = false;
            old[j].thumb = old[j].thumb_low = NULL;
            continue;
        }
        if (!cfg()->show_running && (!settings || old[j].transient_window != settings)) continue;
        if (used[j] || old[j].kind != ITEM_APP || is_launchpad(&old[j]) || old[j].nwin == 0) continue;
        bool pinned_now = false;
        for (int i = 0; i < n; i++)
            if (d.items[i].kind == ITEM_APP && !_wcsicmp(d.items[i].path, old[j].path)) pinned_now = true;
        if (pinned_now) continue;
        d.items[n] = old[j];
        d.items[n].pinned = false;
        d.items[n].entry = -1;
        old[j].has_icon = false;
        if (d.items[n].icon_file[0]) {
            d.items[n].icon_file[0] = 0;
            icon_free(&d.items[n].icon);
            d.items[n].has_icon = false;
        }
        n++;
    }
    for (int j = 0; j < oldn; j++) {
        if (old[j].has_icon) icon_free(&old[j].icon);
        drop_window_thumb(&old[j]);
    }
    free(old);
    d.count = n;
    bool has_bin = false;
    for (int i = 0; i < n && !has_bin; i++) has_bin = d.items[i].recycle_bin;
    watch_bin(has_bin);
}


static void drag_update(void)
{
    if (!d.dragging || d.drag_item < 0) return;
    float far_v = d.margin + d.shelf_h + d.M * 1.1f;
    d.drag_remove = d.items[d.drag_item].pinned &&
                    (d.mouse_v > far_v || d.mouse_v < -d.B || d.mouse_u < 0.f || d.mouse_u > d.along);
    if (d.drag_remove) return;
    int from = d.drag_item, to = from;
    for (int i = 0; i < d.nslots; i++) {
        const Slot *s = &d.slots[i];
        if (s->item < 0 || is_launchpad(&d.items[s->item]) || d.items[s->item].kind == ITEM_WINDOW ||
            (cfg()->bin_last && d.items[s->item].recycle_bin)) continue;
        float mid = s->u + s->w * 0.5f;
        if (s->item < from && d.mouse_u < mid) { to = s->item; break; }
        if (s->item > from && d.mouse_u > mid) to = s->item;
    }
    if (to == from) return;
    Item moving = d.items[from];
    if (to > from) memmove(&d.items[from], &d.items[from + 1], sizeof(Item) * (size_t)(to - from));
    else memmove(&d.items[to + 1], &d.items[to], sizeof(Item) * (size_t)(from - to));
    d.items[to] = moving;
    d.drag_item = to;
    d.drag_moved = true;
    d.dirty = true;
}

static void drag_finish(void)
{
    d.dragging = false;
    d.drag_armed = false;
    if (d.drag_item < 0 || d.drag_item >= d.count) return;
    Item *it = &d.items[d.drag_item];
    if (d.drag_remove && it->pinned) {
        if (it->kind == ITEM_SEPARATOR) config_separator(app.cfg_path, it->entry, true);
        else {
            it->presence_target = 0.f;
            start_poof(it);
            config_unpin(app.cfg_path, it->path);
        }
    } else if (it->pinned || d.drag_moved) {
        int entries[APP_MAX_ITEMS], n = 0;
        bool pin_new = it->kind == ITEM_APP && !it->pinned && it->path[0];
        wchar_t (*paths)[PATH_CAP] = pin_new ? calloc(APP_MAX_ITEMS, sizeof *paths) : NULL;
        for (int i = 0; i < d.count; i++) {
            const Item *x = &d.items[i];
            if (is_launchpad(x) || !(x->pinned || x == it)) continue;
            entries[n] = x->pinned ? x->entry : -1;
            if (paths) {
                wcsncpy(paths[n], x->path, PATH_CAP - 1);
                paths[n][PATH_CAP - 1] = 0;
            }
            n++;
        }
        if (pin_new && config_pin(app.cfg_path, it->path)) {
            app_reload();
            if (paths) {
                for (int k = 0; k < n; k++) {
                    if (entries[k] >= 0) continue;
                    for (int j = 0; j < app.napps; j++)
                        if (!app.apps[j].separator && !_wcsicmp(app.apps[j].path, paths[k])) entries[k] = app.apps[j].entry;
                }
            }
        }
        free(paths);
        int m = 0;
        for (int k = 0; k < n; k++)
            if (entries[k] >= 0) entries[m++] = entries[k];
        config_reorder(app.cfg_path, entries, m);
    }
    d.drag_item = -1;
    d.drag_remove = false;
    app_reload();
}


static void set_and_sync(Config *c)
{
    app_set_config(c);
    settings_sync();
}

static RECT item_anchor(int idx, int *place)
{
    float cu = d.along * 0.5f, cw = 0.f, reach = d.margin + d.shelf_h;
    const Slot *s = idx >= 0 ? slot_of(idx) : NULL;
    if (s) {
        cu = s->u + s->w * 0.5f;
        cw = s->w;
        reach = fmaxf(reach, d.icon_v + (d.on_icon && !s->sep && !cfg()->zoom_trigger ? d.M : s->size));
    }
    float v0 = d.margin, v1 = reach + 4.f * d.scale;
    float x0, y0, x1, y1, w, h;
    to_canvas(cu - cw * 0.5f, v0, 0.f, 0.f, &x0, &y0, &w, &h);
    to_canvas(cu + cw * 0.5f, v1, 0.f, 0.f, &x1, &y1, &w, &h);
    RECT r = { d.win_x + (int)fminf(x0, x1), d.win_y + (int)fminf(y0, y1),
               d.win_x + (int)fmaxf(x0, x1), d.win_y + (int)fmaxf(y0, y1) };
    *place = d.pos == POS_LEFT ? POP_RIGHT : d.pos == POS_RIGHT ? POP_LEFT : POP_ABOVE;
    if (d.pos == POS_LEFT || d.pos == POS_RIGHT) {
        int mid = (r.top + r.bottom) / 2;
        r.top = r.bottom = mid;
    }
    return r;
}

static int run_menu_opts(HMENU m, int idx, const MenuOpts *extra)
{
    MenuOpts opts = extra ? *extra : (MenuOpts){0};
    opts.anchor = item_anchor(idx, &opts.place);
    HWND prev = GetForegroundWindow();
    d.menu_open = true;
    int cmd = menu_track(m, &opts, NULL);
    d.menu_open = false;
    if (prev && IsWindow(prev) && !cmd && !app_owns(prev)) SetForegroundWindow(prev);
    app_wake();
    return cmd;
}

static int run_menu(HMENU m, int idx)
{
    return run_menu_opts(m, idx, NULL);
}

typedef struct StackFile {
    wchar_t  name[MAX_PATH];
    FILETIME t;
    bool     dir;
    bool     tried;
    IconMips icon;
} StackFile;

typedef struct StackPopup {
    wchar_t    dir[MAX_PATH];
    wchar_t    label[128];
    StackFile *files;
    int        count, cols, open_idx;
    float      scroll;
    bool       open_folder;
} StackPopup;

static int cmp_newest(const void *a, const void *b)
{
    return CompareFileTime(&((const StackFile *)b)->t, &((const StackFile *)a)->t);
}

static void draw_stack_grid(Popup *p, Ui *u)
{
    StackPopup *st = p->ctx;
    float s = u->s, pad = 14.f * s, ox = p->ox, oy = p->oy, W = p->w * s, H = p->h * s;
    float header_h = 34.f * s, footer_h = 38.f * s;
    ui_draw_text(u->c, st->label, ox + pad, oy + header_h * 0.5f, (int)lroundf(13.f * s),
                 FW_SEMIBOLD, u->th.text, UI_LEFT, W - 96.f * s);
    wchar_t meta[32];
    swprintf(meta, ARRAYSIZE(meta), st->count == 1 ? L"1 item" : L"%d items", st->count);
    ui_draw_text(u->c, meta, ox + W - pad, oy + header_h * 0.5f, (int)lroundf(11.f * s),
                 FW_NORMAL, u->th.text3, UI_RIGHT, 80.f * s);
    ui_separator(u, ox + pad, oy + header_h, W - 2.f * pad);

    float grid_top = oy + header_h + 6.f * s;
    float footer_top = oy + H - footer_h;
    float grid_h = footer_top - grid_top - 4.f * s;
    float cell_w = (W - 2.f * pad) / (float)st->cols;
    float cell_h = 84.f * s;
    int vis_rows = (int)fmaxf(1.f, floorf(grid_h / cell_h));
    int total_rows = (st->count + st->cols - 1) / st->cols;
    int max_scroll = total_rows > vis_rows ? total_rows - vis_rows : 0;
    if (u->wheel != 0.f && max_scroll > 0) {
        st->scroll -= u->wheel;
        st->scroll = clampf(st->scroll, 0.f, (float)max_scroll);
        u->wheel = 0.f;
    }

    if (!st->count) {
        ui_draw_text(u->c, L"Empty folder", ox + W * 0.5f, grid_top + grid_h * 0.5f,
                     (int)lroundf(12.f * s), FW_NORMAL, u->th.text2, UI_CENTER, W - 2.f * pad);
    } else {
        int first_row = (int)floorf(st->scroll + 0.001f);
        int icon_budget = 6;
        int icon_px = (int)lroundf(44.f * s);
        for (int r = 0; r < vis_rows; r++) {
            int row = first_row + r;
            for (int col = 0; col < st->cols; col++) {
                int i = row * st->cols + col;
                if (i >= st->count) break;
                StackFile *f = &st->files[i];
                float cx = ox + pad + (float)col * cell_w;
                float cy = grid_top + (float)r * cell_h;
                bool inside = ui_inside(u, cx + 2.f * s, cy + 2.f * s, cell_w - 4.f * s, cell_h - 4.f * s);
                if (inside)
                    canvas_rrect(u->c, cx + 2.f * s, cy + 2.f * s, cell_w - 4.f * s, cell_h - 4.f * s,
                                 UI_RADIUS_CARD * s, u->th.hover, u->th.hover, 0.f);
                if (!f->tried && icon_budget > 0) {
                    wchar_t full[MAX_PATH * 2];
                    swprintf(full, ARRAYSIZE(full), L"%ls\\%ls", st->dir, f->name);
                    icon_load_without_shadow(full, icon_px, &f->icon);
                    f->tried = true;
                    icon_budget--;
                } else if (!f->tried) {
                    u->again = true;
                }
                const Image *img = f->icon.levels ? icon_pick(&f->icon, (float)icon_px) : NULL;
                float icx = cx + cell_w * 0.5f, icy = cy + 30.f * s;
                if (img) canvas_image(u->c, img, icx - (float)icon_px * 0.5f, icy - (float)icon_px * 0.5f, (float)icon_px, 1.f, 1.f);
                else ui_draw_glyph(u->c, f->dir ? GL_FOLDER : GL_FILE, icx, icy, (int)lroundf(30.f * s), u->th.accent);
                ui_draw_text(u->c, f->name, icx, cy + 67.f * s, (int)lroundf(11.f * s), FW_NORMAL,
                             u->th.text, UI_CENTER, cell_w - 8.f * s);
                if (inside && u->released && !u->consumed) {
                    u->consumed = true;
                    st->open_idx = i;
                    p->done = true;
                    return;
                }
            }
        }
    }

    ui_separator(u, ox + pad, footer_top, W - 2.f * pad);
    if (ui_row(u, 900, ox + pad, footer_top + 5.f * s, W - 2.f * pad, 28.f * s,
               GL_FOLDER_OPEN, L"Open in File Explorer", NULL, false, true, false)) {
        st->open_folder = true;
        p->done = true;
    }
}

static bool show_stack(Item *it)
{
    wchar_t dir[MAX_PATH], pattern[MAX_PATH + 4];
    if (is_recycle_bin(it->path) || !folder_path(it->path, dir, MAX_PATH)) return false;
    StackFile *files = calloc(256, sizeof *files);
    if (!files) return false;
    int n = 0;
    swprintf(pattern, MAX_PATH + 4, L"%ls\\*", dir);
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(pattern, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.cFileName[0] == L'.' || (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)))
                continue;
            if (n < 256) {
                wcsncpy(files[n].name, fd.cFileName, MAX_PATH - 1);
                files[n].name[MAX_PATH - 1] = 0;
                files[n].t = fd.ftLastWriteTime;
                files[n].dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
                n++;
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    qsort(files, (size_t)n, sizeof files[0], cmp_newest);
    if (n > 60) n = 60;

    StackPopup st = {0};
    wcscpy(st.dir, dir);
    wcsncpy(st.label, it->label, ARRAYSIZE(st.label) - 1);
    st.files = files;
    st.count = n;
    st.cols = 4;
    st.open_idx = -1;
    int rows = n ? (n + st.cols - 1) / st.cols : 1;
    if (rows > 3) rows = 3;

    int place = POP_ABOVE;
    RECT anchor = item_anchor((int)(it - d.items), &place);
    Popup p = {0};
    p.draw = draw_stack_grid;
    p.ctx = &st;
    p.place = place;
    p.anchor = anchor;
    p.w = 28.f + (float)st.cols * 84.f;
    p.h = 34.f + 10.f + (float)rows * 84.f + 38.f;
    p.radius = UI_RADIUS_PANEL;
    p.first_glass = true;
    d.menu_open = true;
    popup_run(&p);
    d.menu_open = false;

    if (st.open_folder) {
        launch_item(it);
    } else if (st.open_idx >= 0 && st.open_idx < n) {
        wchar_t full[MAX_PATH * 2];
        swprintf(full, MAX_PATH * 2, L"%ls\\%ls", dir, files[st.open_idx].name);
        ShellExecuteW(NULL, L"open", full, NULL, dir, SW_SHOWNORMAL);
    }
    for (int i = 0; i < n; i++) icon_free(&files[i].icon);
    free(files);
    app_wake();
    return true;
}


enum { APP_RECENT_MAX = 64, APP_RECENT_INLINE = 10, WINDOWS_RECENT_MAX = 15 };

typedef struct RecentProjects {
    ProjectPath *entries;
    Item app_item;
    int count, source;
    bool busy;
    ULONGLONG checked;
} RecentProjects;

static SRWLOCK recent_lock = SRWLOCK_INIT;
static RecentProjects project_recents[3];

static int project_recent_source(const Item *it)
{
    bool insiders;
    if (vscode_app(it, &insiders)) return insiders ? 1 : 0;
    return it->match_aumid[0] || (it->nwin && it->path[0]) ? 2 : -1;
}

static bool project_recent_matches(const RecentProjects *cache, int source, const Item *it)
{
    return source != 2 || (cache->checked && !wcscmp(cache->app_item.path, it->path) &&
           !wcscmp(cache->app_item.match_aumid, it->match_aumid) &&
           cache->app_item.nwin == (it->nwin > 0) &&
           (!it->nwin || cache->app_item.wins[0] == it->wins[0]));
}

static int read_recent_projects(const Item *it, int source, ProjectPath *entries, int cap)
{
    if (source == 2) return apps_recent(it, entries, cap < WINDOWS_RECENT_MAX ? cap : WINDOWS_RECENT_MAX);
    return source < 0 ? 0 : vscode_recent(source == 1, entries, cap);
}

static DWORD WINAPI project_recent_read(void *arg)
{
    RecentProjects *cache = arg;
    int cap = cache->source == 2 ? WINDOWS_RECENT_MAX : APP_RECENT_MAX;
    ProjectPath *entries = calloc((size_t)cap, sizeof *entries);
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    int count = entries && SUCCEEDED(co) ? read_recent_projects(&cache->app_item, cache->source, entries, cap) : 0;
    if (SUCCEEDED(co)) CoUninitialize();
    AcquireSRWLockExclusive(&recent_lock);
    if (entries) {
        free(cache->entries);
        cache->entries = entries;
        cache->count = count;
    }
    cache->busy = false;
    ReleaseSRWLockExclusive(&recent_lock);
    return 0;
}

static void project_recent_refresh(const Item *it, int source)
{
    if (source < 0) return;
    ULONGLONG now = GetTickCount64();
    AcquireSRWLockExclusive(&recent_lock);
    RecentProjects *cache = &project_recents[source];
    bool same = project_recent_matches(cache, source, it);
    if (!cache->busy && (!same || !cache->checked || now - cache->checked >= 3000)) {
        if (!same) {
            free(cache->entries);
            cache->entries = NULL;
            cache->count = 0;
        }
        cache->app_item = *it;
        cache->app_item.nwin = it->nwin > 0;
        cache->source = source;
        cache->checked = now;
        cache->busy = QueueUserWorkItem(project_recent_read, cache, WT_EXECUTEDEFAULT) != 0;
    }
    ReleaseSRWLockExclusive(&recent_lock);
}

static int project_recent_copy(const Item *it, int source, ProjectPath *out)
{
    int count = -1;
    if (source < 0) return count;
    AcquireSRWLockShared(&recent_lock);
    RecentProjects *cache = &project_recents[source];
    if (cache->entries && project_recent_matches(cache, source, it)) {
        count = cache->count;
        if (count > 0) memcpy(out, cache->entries, (size_t)count * sizeof *out);
    }
    ReleaseSRWLockShared(&recent_lock);
    return count;
}

typedef struct ProjectMenu {
    const ProjectPath *entries;
    int count;
    Image folder, file, type_icons[APP_RECENT_INLINE];
} ProjectMenu;

static const Image *project_icon(UINT id, void *ctx)
{
    const ProjectMenu *list = ctx;
    if (id < ID_PROJECT0 || id - ID_PROJECT0 >= (unsigned)list->count) return NULL;
    unsigned row = id - ID_PROJECT0;
    if (row < APP_RECENT_INLINE && list->type_icons[row].px) return &list->type_icons[row];
    const Image *icon = list->entries[row].folder ? &list->folder : &list->file;
    return icon->px ? icon : NULL;
}

static void project_stock_icon(SHSTOCKICONID id, Image *out)
{
    SHSTOCKICONINFO info = {0};
    info.cbSize = sizeof info;
    if (SUCCEEDED(SHGetStockIconInfo(id, SHGSI_ICON | SHGSI_SMALLICON, &info)) && info.hIcon) {
        icon_render_hicon(info.hIcon, out);
        DestroyIcon(info.hIcon);
    }
}

static ProjectMenu project_menu(const ProjectPath *entries, int count, bool documents)
{
    ProjectMenu list = {0};
    list.entries = entries;
    list.count = count;
    if (count) {
        project_stock_icon(SIID_FOLDER, &list.folder);
        project_stock_icon(SIID_DOCNOASSOC, &list.file);
        if (documents) for (int i = 0; i < count && i < APP_RECENT_INLINE; i++) {
            SHFILEINFOW file = {0};
            if (!entries[i].folder &&
                SHGetFileInfoW(entries[i].path, FILE_ATTRIBUTE_NORMAL, &file, sizeof file,
                               SHGFI_ICON | SHGFI_SMALLICON | SHGFI_USEFILEATTRIBUTES) && file.hIcon) {
                icon_render_hicon(file.hIcon, &list.type_icons[i]);
                DestroyIcon(file.hIcon);
            }
        }
    }
    return list;
}

static void project_menu_free(ProjectMenu *list)
{
    image_free(&list->folder);
    image_free(&list->file);
    for (int i = 0; i < APP_RECENT_INLINE; i++) image_free(&list->type_icons[i]);
}

static const wchar_t *project_glyph(UINT id, void *ctx)
{
    const ProjectMenu *list = ctx;
    if (id < ID_PROJECT0 || id - ID_PROJECT0 >= (unsigned)list->count) return NULL;
    return list->entries[id - ID_PROJECT0].folder ? GL_FOLDER : GL_FILE;
}

static void dock_menu_label(const wchar_t *title, bool editor, wchar_t out[MAX_PATH * 2])
{
    size_t len = wcslen(title);
    if (editor) {
        static const wchar_t *const suffixes[] = {L" - Visual Studio Code", L" - Visual Studio Code Insiders"};
        for (size_t i = 0; i < ARRAYSIZE(suffixes); i++) {
            size_t n = wcslen(suffixes[i]);
            if (len > n && !wcscmp(title + len - n, suffixes[i])) {
                len -= n;
                break;
            }
        }
    }
    size_t n = 0;
    for (size_t i = 0; i < len && n < MAX_PATH * 2 - 2; i++) {
        wchar_t ch = title[i];
        if (ch == L'&') out[n++] = L'&';
        out[n++] = ch == L'\t' || ch == L'\r' || ch == L'\n' ? L' ' : ch;
    }
    out[n] = 0;
}

static void project_label(const wchar_t *path, wchar_t out[MAX_PATH * 2])
{
    size_t len = wcslen(path);
    while (len > 3 && path[len - 1] == L'\\') len--;
    size_t start = len;
    while (start > 0 && path[start - 1] != L'\\') start--;
    if (start == len) start = 0;
    wchar_t name[MAX_PATH];
    wmemcpy(name, path + start, len - start);
    name[len - start] = 0;
    dock_menu_label(name, false, out);
}

static void append_projects(HMENU menu, const ProjectPath *entries, int first, int end)
{
    for (int i = first; i < end; i++) {
        wchar_t label[MAX_PATH * 2];
        project_label(entries[i].path, label);
        AppendMenuW(menu, MF_STRING, (UINT_PTR)(ID_PROJECT0 + i), label);
    }
}

static void append_recent_groups(HMENU menu, const ProjectPath *entries, int count)
{
    for (int first = 0; first < count;) {
        int end = first + 1;
        while (end < count && entries[end].frequent == entries[first].frequent) end++;
        AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, entries[first].frequent ? L"Frequent" : L"Recent");
        append_projects(menu, entries, first, end);
        first = end;
    }
}

static void launch_recent_document(const wchar_t *path)
{
    Item target = {0};
    if (wcslen(path) >= ARRAYSIZE(target.path)) return;
    wcscpy(target.path, path);
    if (launch_item(&target)) dock_windows_changed();
}

static void launch_vscode_project(const Item *editor, const wchar_t *path)
{
    Item target = {0};
    if (!editor->match_exe[0]) return;
    wcscpy(target.path, editor->match_exe);
    if (path) {
        size_t length = wcslen(path);
        int n = swprintf(target.args, ARRAYSIZE(target.args), L"--new-window \"%ls%ls\"", path,
                         length && path[length - 1] == L'\\' ? L"\\" : L"");
        if (n <= 0 || n >= (int)ARRAYSIZE(target.args)) return;
    } else {
        wcscpy(target.args, L"--new-window");
    }
    if (launch_item(&target)) dock_windows_changed();
}

static bool vscode_project_root(void)
{
    Config config = app.cfg;
    if (!folder_pick(d.hwnd, L"Choose your main VS Code projects folder", config.vscode_projects)) return false;
    set_and_sync(&config);
    return true;
}

static void app_projects(const Item *editor, int idx, bool recent)
{
    int source = project_recent_source(editor);
    if (source < 0 || (!recent && source == 2)) return;
    enum { PAGE_SIZE = 48 };
    ProjectPath *entries = NULL;
    int count = 0;
    if (recent) {
        entries = calloc(APP_RECENT_MAX, sizeof *entries);
        if (entries) count = read_recent_projects(editor, source, entries, APP_RECENT_MAX);
    } else {
        if (!cfg()->vscode_projects[0] && !vscode_project_root()) return;
        count = project_folders(cfg()->vscode_projects, &entries);
    }
    ProjectMenu list = project_menu(entries, count, source == 2);
    MenuOpts opts = {0};
    opts.item_glyph = project_glyph;
    opts.item_icon = project_icon;
    opts.item_ctx = &list;
    opts.max_width = 280.f;
    for (int page = 0; page >= 0;) {
        HMENU menu = CreatePopupMenu();
        if (!menu) break;
        if (source != 2 || !count)
            AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, source == 2 ? L"Recent && Frequent" :
                        recent ? L"Recent Folders && Workspaces" : L"Projects by last changed");
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        if (!count) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0,
                                source == 2 ? L"No documents published by Windows" :
                                recent ? L"No local workspaces available" : L"No project folders found");
        int first = page * PAGE_SIZE, end = first + PAGE_SIZE;
        if (end > count) end = count;
        if (source == 2) append_recent_groups(menu, entries, count);
        else append_projects(menu, entries, first, end);
        if (count > PAGE_SIZE) {
            AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
            if (page > 0) AppendMenuW(menu, MF_STRING, ID_PROJECT_PREV, L"Previous page");
            if (end < count) AppendMenuW(menu, MF_STRING, ID_PROJECT_NEXT, L"Next page");
        }
        int command = run_menu_opts(menu, idx, &opts);
        DestroyMenu(menu);
        if (command == ID_PROJECT_NEXT && end < count) { page++; continue; }
        if (command == ID_PROJECT_PREV && page > 0) { page--; continue; }
        if (command >= ID_PROJECT0 && command - ID_PROJECT0 < count) {
            if (source == 2) launch_recent_document(entries[command - ID_PROJECT0].path);
            else launch_vscode_project(editor, entries[command - ID_PROJECT0].path);
        }
        break;
    }
    project_menu_free(&list);
    free(entries);
}

static void show_launchpad_menu(int idx)
{
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, ID_OPEN, L"Open Launcher");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_UNPIN, L"Remove from Dock");
    AppendMenuW(m, MF_STRING, ID_SETTINGS, L"Launchpad Settings\x2026");
    int cmd = run_menu(m, idx);
    DestroyMenu(m);
    Config c = app.cfg;
    if (cmd == ID_OPEN) spotlight_apps();
    else if (cmd == ID_UNPIN) { c.launchpad_icon = false; set_and_sync(&c); }
    else if (cmd == ID_SETTINGS) settings_open_group(GROUP_LAUNCHPAD);
}

static const struct {
    const wchar_t *label, *path;
} shortcuts[] = {
    { L"Downloads", L"shell:Downloads" },
    { L"This PC", L"shell:MyComputerFolder" },
    { L"Control Panel", L"shell:ControlPanelFolder" },
    { L"Recycle Bin", L"shell:RecycleBinFolder" },
};

static bool has_shortcut(const wchar_t *path)
{
    for (int i = 0; i < app.napps; i++)
        if (!app.apps[i].separator && !_wcsicmp(app.apps[i].path, path)) return true;
    return false;
}

static void show_window_menu(int idx)
{
    HWND window = d.items[idx].transient_window;
    HMENU m = CreatePopupMenu();
    if (!m) return;
    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, d.items[idx].label);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_RESTORE_WINDOW, L"Restore Window");
    AppendMenuW(m, MF_STRING, ID_CLOSE_WINDOW, L"Close Window");
    int cmd = run_menu(m, idx);
    DestroyMenu(m);
    if (!IsWindow(window)) return;
    if (cmd == ID_RESTORE_WINDOW) apps_activate(window);
    else if (cmd == ID_CLOSE_WINDOW) PostMessageW(window, WM_CLOSE, 0, 0);
}

static void show_menu(int idx)
{
    preview_hide();
    if (idx >= 0 && idx < d.count && d.items[idx].kind == ITEM_WINDOW) { show_window_menu(idx); return; }
    if (idx >= 0 && idx < d.count && is_launchpad(&d.items[idx])) { show_launchpad_menu(idx); return; }
    HMENU m = CreatePopupMenu();
    Item *it = (idx >= 0 && idx < d.count && d.items[idx].kind == ITEM_APP) ? &d.items[idx] : NULL;
    if (!m) return;
    Item selected = {0};
    AppTaskTarget end_task = {0};
    if (it) selected = *it;
    int source = it ? project_recent_source(&selected) : -1;
    bool editor = source == 0 || source == 1;
    ProjectPath *recent = source >= 0 ? calloc((size_t)(editor ? APP_RECENT_MAX : WINDOWS_RECENT_MAX), sizeof *recent) : NULL;
    if (recent) project_recent_refresh(&selected, source);
    int loaded = recent ? project_recent_copy(&selected, source, recent) : -1;
    int recent_count = loaded > 0 ? loaded : 0;
    if (it) {
        wchar_t title[256];
        AppendMenuW(m, MF_STRING | MF_GRAYED, 0, selected.label);
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        bool bin = is_recycle_bin(selected.path);
        if (editor) {
            if (recent_count) {
                AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"Recent Folders && Workspaces");
                int end = recent_count < APP_RECENT_INLINE ? recent_count : APP_RECENT_INLINE;
                append_projects(m, recent, 0, end);
                if (recent_count > end) AppendMenuW(m, MF_STRING, ID_APP_RECENT, L"All recent workspaces...");
            }
            if (loaded < 0) AppendMenuW(m, MF_STRING, ID_APP_RECENT, L"Recent Folders && Workspaces...");
            if (recent_count || loaded < 0) AppendMenuW(m, MF_SEPARATOR, 0, NULL);
            AppendMenuW(m, MF_STRING, ID_VSCODE_NEW, L"New Window");
            if (cfg()->vscode_projects[0]) AppendMenuW(m, MF_STRING, ID_VSCODE_PROJECTS, L"Project folders...");
            AppendMenuW(m, MF_SEPARATOR, 0, NULL);
            AppendMenuW(m, MF_STRING, ID_VSCODE_ROOT, L"Choose projects folder...");
        } else if (selected.path[0]) {
            if (source == 2 && recent_count > 0) {
                int end = recent_count < APP_RECENT_INLINE ? recent_count : APP_RECENT_INLINE;
                append_recent_groups(m, recent, end);
                if (recent_count > end) AppendMenuW(m, MF_STRING, ID_APP_RECENT, L"All recent items...");
                AppendMenuW(m, MF_SEPARATOR, 0, NULL);
            } else if (source == 2 && loaded < 0) {
                AppendMenuW(m, MF_STRING, ID_APP_RECENT, L"Recent && Frequent...");
                AppendMenuW(m, MF_SEPARATOR, 0, NULL);
            }
            AppendMenuW(m, MF_STRING, ID_OPEN, bin ? L"Open Recycle Bin" : selected.nwin ? L"Open Again" : L"Open");
        }
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        HWND fg = GetForegroundWindow();
        int windows = 0;
        for (int i = 0; i < selected.nwin && i < 20; i++) {
            if (!GetWindowTextW(selected.wins[i], title, ARRAYSIZE(title)) || !title[0]) continue;
            wchar_t label[MAX_PATH * 2];
            dock_menu_label(title, editor, label);
            AppendMenuW(m, MF_STRING | (fg == selected.wins[i] ? MF_CHECKED : 0),
                        (UINT_PTR)(ID_WINDOW0 + i), label);
            windows++;
        }
        if (windows >= 2) AppendMenuW(m, MF_STRING, ID_EXPOSE, L"Show All Windows");
        if (windows) AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        if (apps_can_run_as_admin(&selected)) AppendMenuW(m, MF_STRING, ID_RUN_AS_ADMIN, L"Run as administrator");
        if (!is_shell_path(selected.path) && GetFileAttributesW(selected.path) != INVALID_FILE_ATTRIBUTES)
            AppendMenuW(m, MF_STRING, ID_SHOWFOLDER, L"Show in File Explorer");
        if (selected.nwin) AppendMenuW(m, MF_STRING, ID_QUIT_APP,
                                      selected.nwin == 1 ? L"Close Window" : L"Close App Windows");
        if (!bin && apps_task_target(&selected, &end_task))
            AppendMenuW(m, MF_STRING, ID_END_TASK, L"End Task");
        if (selected.pinned || (selected.path[0] && app.napps < APP_MAX_ITEMS)) {
            AppendMenuW(m, MF_SEPARATOR, 0, NULL);
            if (selected.pinned) {
                HMENU options = CreatePopupMenu();
                if (options) {
                    AppendMenuW(options, MF_STRING, ID_EDIT_ICON, L"Choose Icon\x2026");
                    if (selected.icon_file[0]) AppendMenuW(options, MF_STRING, ID_RESET_ICON, L"Use Default Icon");
                    AppendMenuW(options, MF_SEPARATOR, 0, NULL);
                    AppendMenuW(options, MF_STRING, ID_UNPIN, L"Remove from Dock");
                    AppendMenuW(m, MF_POPUP, (UINT_PTR)options, L"Dock Options");
                } else AppendMenuW(m, MF_STRING, ID_UNPIN, L"Remove from Dock");
            } else AppendMenuW(m, MF_STRING, ID_PIN, L"Pin to Dock");
        }
        if (bin) {
            AppendMenuW(m, MF_SEPARATOR, 0, NULL);
            AppendMenuW(m, MF_STRING | (d.bin_known && d.bin_empty ? MF_GRAYED : 0), ID_EMPTY_BIN, L"Empty Recycle Bin");
        }
    }
    int separator = idx >= 0 && idx < d.count && d.items[idx].kind == ITEM_SEPARATOR
                  ? d.items[idx].entry : -1;
    int at = -1;
    for (int i = 0; i < d.nslots; i++) {
        const Slot *slot = &d.slots[i];
        if (slot->item < 0) continue;
        const Item *x = &d.items[slot->item];
        if (x->pinned && x->entry >= 0 && !(cfg()->bin_last && x->recycle_bin) &&
            d.mouse_u < slot->u + slot->w * 0.5f) { at = x->entry; break; }
    }
    if (separator >= 0) AppendMenuW(m, MF_STRING, ID_REMOVE_SEPARATOR, L"Remove Separator");
    if (!it && separator < 0) {
        if (app.napps < APP_MAX_ITEMS) {
            AppendMenuW(m, MF_STRING, ID_PICK_APP, L"Add App or File\x2026");
            HMENU shortcuts_menu = CreatePopupMenu();
            if (shortcuts_menu) {
                for (int i = 0; i < (int)ARRAYSIZE(shortcuts); i++)
                    AppendMenuW(shortcuts_menu, MF_STRING | (has_shortcut(shortcuts[i].path) ? MF_GRAYED : 0),
                                ID_SHORTCUT0 + i, shortcuts[i].label);
                AppendMenuW(m, MF_POPUP, (UINT_PTR)shortcuts_menu, L"Add System Shortcut");
            }
            AppendMenuW(m, MF_STRING, ID_ADD_SEPARATOR, L"Add Separator Here");
            AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        }
        HMENU posm = CreatePopupMenu();
        if (posm) {
            AppendMenuW(posm, MF_STRING | (d.pos == POS_LEFT ? MF_CHECKED : 0), ID_POS_LEFT, L"Left");
            AppendMenuW(posm, MF_STRING | (d.pos == POS_BOTTOM ? MF_CHECKED : 0), ID_POS_BOTTOM, L"Bottom");
            AppendMenuW(posm, MF_STRING | (d.pos == POS_RIGHT ? MF_CHECKED : 0), ID_POS_RIGHT, L"Right");
            AppendMenuW(m, MF_POPUP, (UINT_PTR)posm, L"Position on Screen");
        }
        HMENU styles = CreatePopupMenu();
        if (styles) {
            static const wchar_t *const kinds[] = { L"Original", L"Colour Tiles", L"Dark", L"Tinted" };
            for (int kind = 0; kind < (int)ARRAYSIZE(kinds); kind++)
                AppendMenuW(styles, MF_STRING | (cfg()->icon_tiles == kind ? MF_CHECKED : 0),
                            (UINT_PTR)(ID_ICONS_ORIGINAL + kind), kinds[kind]);
            AppendMenuW(m, MF_POPUP, (UINT_PTR)styles, L"Icon Style");
        }
        AppendMenuW(m, MF_STRING | (cfg()->autohide ? MF_CHECKED : 0), ID_AUTOHIDE, L"Automatically Hide Dock\tCtrl+Alt+D");
        AppendMenuW(m, MF_STRING | (cfg()->intellihide ? MF_CHECKED : 0), ID_INTELLIHIDE, L"IntelliHide on Overlap");
        AppendMenuW(m, MF_STRING | (cfg()->magnify ? MF_CHECKED : 0), ID_MAGNIFY, L"Magnification");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, ID_SETTINGS, L"Dock Settings\x2026");
        AppendMenuW(m, MF_STRING, ID_TOGGLE_TASKBAR, app_taskbar_action());
        AppendMenuW(m, MF_STRING, ID_EXIT, L"Quit " APP_NAME);
    }
    ProjectMenu list = project_menu(recent, recent_count, source == 2);
    MenuOpts opts = {0};
    if (editor || recent_count) {
        opts.item_glyph = project_glyph;
        opts.item_icon = project_icon;
        opts.item_ctx = &list;
        opts.max_width = 280.f;
    }
    int cmd = editor || recent_count ? run_menu_opts(m, idx, &opts) : run_menu(m, idx);
    project_menu_free(&list);
    DestroyMenu(m);
    if (source >= 0 && cmd >= ID_PROJECT0 && cmd - ID_PROJECT0 < recent_count) {
        if (editor) launch_vscode_project(&selected, recent[cmd - ID_PROJECT0].path);
        else launch_recent_document(recent[cmd - ID_PROJECT0].path);
        free(recent);
        return;
    }
    free(recent);

    Config c = app.cfg;
    it = NULL;
    if (selected.path[0]) {
        for (int i = 0; i < d.count; i++) {
            Item *candidate = &d.items[i];
            if (candidate->kind == ITEM_APP && candidate->entry == selected.entry &&
                !_wcsicmp(candidate->path, selected.path)) { it = candidate; break; }
        }
        if (!it) return;
    }
    if (it && cmd >= ID_WINDOW0 && cmd < ID_WINDOW0 + selected.nwin) {
        HWND target = selected.wins[cmd - ID_WINDOW0];
        if (IsWindow(target) && apps_owns_window(it, target)) apps_activate(target);
        return;
    }
    if (cmd >= ID_SHORTCUT0 && cmd < ID_SHORTCUT0 + (int)ARRAYSIZE(shortcuts)) {
        const wchar_t *path = shortcuts[cmd - ID_SHORTCUT0].path;
        if (app.napps < APP_MAX_ITEMS && !has_shortcut(path) && config_pin(app.cfg_path, path)) app_reload();
        return;
    }
    switch (cmd) {
    case ID_PICK_APP: settings_pin_picker(d.hwnd); break;
    case ID_EDIT_ICON:
    case ID_RESET_ICON:
        if (it && it->pinned) settings_edit_dock_icon(d.hwnd, selected.entry, selected.path, cmd == ID_RESET_ICON);
        break;
    case ID_OPEN:
        if (it && launch_item(it)) start_bounce(it);
        break;
    case ID_EXPOSE:
        if (it && selected.nwin >= 2 && IsWindow(selected.wins[0])) switcher_expose(selected.wins[0]);
        break;
    case ID_RUN_AS_ADMIN:
        if (it && apps_run_as_admin(&selected, d.hwnd)) dock_windows_changed();
        break;
    case ID_VSCODE_NEW:
        if (it) launch_vscode_project(&selected, NULL);
        break;
    case ID_APP_RECENT:
    case ID_VSCODE_PROJECTS:
        if (it) app_projects(&selected, idx, cmd == ID_APP_RECENT);
        break;
    case ID_VSCODE_ROOT:
        if (it && vscode_project_root()) app_projects(&selected, idx, false);
        break;
    case ID_SHOWFOLDER:
        if (it) {
            reveal_in_explorer(it->path);
        }
        break;
    case ID_EMPTY_BIN: {
        if (!it || !is_recycle_bin(it->path)) break;
        SHQUERYRBINFO bin = {sizeof bin, 0, 0};
        if (FAILED(SHQueryRecycleBinW(NULL, &bin)) || bin.i64NumItems <= 0) { schedule_bin_query(); break; }
        wchar_t detail[96];
        swprintf(detail, ARRAYSIZE(detail), bin.i64NumItems == 1
                 ? L"%lld item will be permanently deleted."
                 : L"%lld items will be permanently deleted.", (long long)bin.i64NumItems);
        if (!menu_confirm(d.hwnd, NULL, GL_TRASH, L"Empty the Recycle Bin?", detail, L"Empty Bin")) break;
        HRESULT emptied = SHEmptyRecycleBinW(d.hwnd, NULL, SHERB_NOSOUND | SHERB_NOCONFIRMATION);
        if (emptied == S_OK) d.bin_alert = true;
        schedule_bin_query();
        break;
    }
    case ID_PIN:
        if (it && config_pin(app.cfg_path, it->path)) app_reload();
        break;
    case ID_UNPIN:
        if (it && config_unpin(app.cfg_path, it->path)) app_reload();
        break;
    case ID_QUIT_APP:
        if (it) apps_close(it);
        break;
    case ID_END_TASK: {
        HANDLE process = apps_task_open(&end_task);
        if (!process) break;
        wchar_t title[176];
        swprintf(title, ARRAYSIZE(title), L"End task for %ls?", selected.label);
        if (menu_confirm(d.hwnd, NULL, GL_FORCE_QUIT, title,
                         L"This immediately stops the app. Unsaved work may be lost.", L"End Task")) {
            if (apps_task_terminate(process, &end_task)) dock_windows_changed();
            else MessageBoxW(d.hwnd, L"The selected task is no longer available or could not be ended.",
                             L"End Task", MB_OK | MB_ICONWARNING);
        }
        CloseHandle(process);
        break;
    }
    case ID_ADD_SEPARATOR:
        if (config_separator(app.cfg_path, at, false)) app_reload();
        break;
    case ID_REMOVE_SEPARATOR:
        if (config_separator(app.cfg_path, separator, true)) app_reload();
        break;
    case ID_AUTOHIDE:  c.autohide = !c.autohide; set_and_sync(&c); break;
    case ID_INTELLIHIDE: c.intellihide = !c.intellihide; set_and_sync(&c); break;
    case ID_MAGNIFY:   c.magnify = !c.magnify;   set_and_sync(&c); break;
    case ID_POS_LEFT:  c.position = POS_LEFT;    set_and_sync(&c); break;
    case ID_POS_BOTTOM:c.position = POS_BOTTOM;  set_and_sync(&c); break;
    case ID_POS_RIGHT: c.position = POS_RIGHT;   set_and_sync(&c); break;
    case ID_ICONS_ORIGINAL: case ID_ICONS_TILES: case ID_ICONS_DARK: case ID_ICONS_TINTED:
        c.icon_tiles = cmd - ID_ICONS_ORIGINAL;
        set_and_sync(&c);
        break;
    case ID_TOGGLE_TASKBAR: app_toggle_taskbar(); break;
    case ID_SETTINGS:  app_open_settings(); break;
    case ID_EXIT:      app_quit(); break;
    default: break;
    }
}


static void on_drop(HDROP drop)
{
    POINT pt;
    DragQueryPoint(drop, &pt);
    float u, v;
    from_canvas(pt.x, pt.y, &u, &v);
    int idx = hit_slot(u, false);
    UINT n = DragQueryFileW(drop, 0xFFFFFFFF, NULL, 0);
    wchar_t file[PATH_CAP];
    Item *target = (idx >= 0 && d.items[idx].kind == ITEM_APP) ? &d.items[idx] : NULL;
    bool pinned_any = false;

    for (UINT i = 0; i < n; i++) {
        if (!DragQueryFileW(drop, i, file, PATH_CAP)) continue;
        size_t tl = target ? wcslen(target->path) : 0;
        bool app_target = target && !is_shell_path(target->path) && tl > 4 &&
                          (!_wcsicmp(target->path + tl - 4, L".exe") || !_wcsicmp(target->path + tl - 4, L".lnk"));
        wchar_t dir[MAX_PATH];
        if (app_target) {
            wchar_t args[PATH_CAP + 4];
            swprintf(args, PATH_CAP + 4, L"\"%ls\"", file);
            ShellExecuteW(NULL, L"open", target->path, args, NULL, SW_SHOWNORMAL);
            start_bounce(target);
        } else if (target && folder_path(target->path, dir, MAX_PATH) && !is_recycle_bin(target->path)) {
            wchar_t from[PATH_CAP + 2], to[MAX_PATH + 2];
            memset(from, 0, sizeof from);
            memset(to, 0, sizeof to);
            wcsncpy(from, file, PATH_CAP - 1);
            wcsncpy(to, dir, MAX_PATH - 1);
            SHFILEOPSTRUCTW op;
            memset(&op, 0, sizeof op);
            op.hwnd = d.hwnd;
            op.wFunc = FO_COPY;
            op.pFrom = from;
            op.pTo = to;
            op.fFlags = FOF_ALLOWUNDO;
            SHFileOperationW(&op);
        } else if (target && is_recycle_bin(target->path)) {
            wchar_t from[PATH_CAP + 2];
            memset(from, 0, sizeof from);
            wcsncpy(from, file, PATH_CAP - 1);
            SHFILEOPSTRUCTW op;
            memset(&op, 0, sizeof op);
            op.hwnd = d.hwnd;
            op.wFunc = FO_DELETE;
            op.pFrom = from;
            op.fFlags = FOF_ALLOWUNDO;
            SHFileOperationW(&op);
            schedule_bin_query();
        } else if (wcslen(file)) {
            config_pin(app.cfg_path, file);
            pinned_any = true;
        }
    }
    DragFinish(drop);
    if (pinned_any) app_reload();
}


static void on_click(int idx, bool new_instance)
{
    if (idx < 0 || idx >= d.count) return;
    Item *it = &d.items[idx];
    if (it->kind == ITEM_WINDOW) apps_activate(it->transient_window);
    if (it->kind != ITEM_APP) return;
    preview_hide();
    if (is_launchpad(it)) { spotlight_apps(); return; }
    if (!new_instance && it->nwin == 0 && show_stack(it)) return;
    if (it->nwin > 0 && !new_instance) {
        apps_click(it);
        it->attention = false;
    } else if (it->path[0] && launch_item(it)) {
        start_bounce(it);
        SetTimer(d.hwnd, TIMER_SCAN, 700, NULL);
    }
}


static bool has_windows(int idx)
{
    return idx >= 0 && idx < d.count && d.items[idx].kind == ITEM_APP && d.items[idx].nwin > 0 &&
           !is_launchpad(&d.items[idx]);
}

static void open_preview(int idx)
{
    int place;
    RECT a = item_anchor(idx, &place);
    preview_show(&d.items[idx], a, place);
    if (preview_visible() && trace_time_us()) {
        for (int i = 0; i < d.count; ++i) {
            if (!is_launchpad(&d.items[i]) || !slot_of(i)) continue;
            int edge;
            RECT target = item_anchor(i, &edge);
            const Slot *source = slot_of(idx);
            LONG rest_x = !vertical() && source
                ? d.win_x + lroundf(source->base_u + source->base_w * .5f)
                : (a.left + a.right) / 2;
            trace("dock: preview handoff test x=%ld return=%ld", (target.left + target.right) / 2, rest_x);
            break;
        }
    }
    d.dirty = true;
}

static void preview_cancel_wait(void)
{
    KillTimer(d.hwnd, TIMER_PREVIEW);
    d.preview_wait = -1;
    d.preview_due = 0;
    d.preview_label_logged = false;
}

static bool preview_blocked(void)
{
    return !cfg()->previews || d.dragging || d.pressed >= 0 || d.menu_open ||
           (GetKeyState(VK_RBUTTON) & 0x8000) != 0;
}

static void preview_hover(int hot)
{
    if (preview_blocked()) { preview_cancel_wait(); return; }
    bool over_item = hot >= 0 && hot < d.count;
    bool visible = preview_visible();
    bool same = visible && over_item && preview_is_for(&d.items[hot]);
    if (hover_preview_dismiss(visible, over_item, same)) {
        preview_hide();
        preview_cancel_wait();
        d.dirty = true;
    }
    if (!has_windows(hot) || same) {
        if (d.preview_wait >= 0) preview_cancel_wait();
    } else if (hot != d.preview_wait) {
        UINT delay = (UINT)fmaxf(cfg()->preview_delay, 10.f);
        d.preview_wait = hot;
        d.preview_due = GetTickCount64() + delay;
        SetTimer(d.hwnd, TIMER_PREVIEW, delay, NULL);
    }
}

static void scroll_windows(int idx, int delta)
{
    if (!cfg()->scroll_cycle || !has_windows(idx)) return;
    Item *it = &d.items[idx];
    HWND fg = GetForegroundWindow();
    int at = -1;
    for (int i = 0; i < it->nwin; i++)
        if (it->wins[i] == fg) at = i;
    int next;
    if (at < 0) next = 0;
    else next = (at + (delta > 0 ? -1 : 1) + it->nwin) % it->nwin;
    if (next == at && !IsIconic(it->wins[next])) return;
    preview_hide();
    apps_activate(it->wins[next]);
}

static void end_hover(HWND h)
{
    preview_cancel_wait();
    d.hovering = d.on_icon = false;
    d.pressed = -1;
    if (wants_hide() && !d.menu_open)
        SetTimer(h, TIMER_HIDE, (UINT)cfg()->hide_delay, NULL);
    d.animating = true;
    app_wake();
}

static void recheck_hover(HWND h)
{
    POINT pt;
    GetCursorPos(&pt);
    if (WindowFromPoint(pt) != h) {
        d.tracking = false;
        end_hover(h);
    }
}

static void spring_cancel(void)
{
    KillTimer(d.hwnd, TIMER_SPRING);
    d.spring_item = -1;
}

static void drag_hover(POINT screen)
{
    ScreenToClient(d.hwnd, &screen);
    float u = d.mouse_u, v = d.mouse_v;
    from_canvas(screen.x, screen.y, &d.mouse_u, &d.mouse_v);
    if (!d.drag_over) {
        d.drag_over = d.hovering = true;
        d.wave_u = d.mouse_u;
        d.wave_vel = 0.f;
        preview_cancel_wait();
        preview_hide();
        KillTimer(d.hwnd, TIMER_HIDE);
        set_hide_target(0.f);
    } else if (u == d.mouse_u && v == d.mouse_v) return;
    track_icon();
    int item = pointer_slot(false);
    if (item != d.spring_item) {
        spring_cancel();
        bool window = item >= 0 && d.items[item].kind == ITEM_WINDOW;
        if (window || has_windows(item)) {
            d.spring_item = item;
            SetTimer(d.hwnd, TIMER_SPRING, SPRING_LOAD_MS, NULL);
        }
    }
    d.dirty = true;
    app_wake();
}

static void drag_away(void)
{
    spring_cancel();
    d.drag_over = d.tracking = false;
    end_hover(d.hwnd);
}

static void spring_open(void)
{
    int item = d.spring_item;
    if (!d.drag_over || item < 0 || item >= d.count || pointer_slot(false) != item) return;
    const Item *it = &d.items[item];
    HWND window = it->kind == ITEM_WINDOW ? it->transient_window : it->nwin ? it->wins[0] : NULL;
    if (!window || apps_owns_window(it, GetForegroundWindow())) return;
    trace("dock: spring-loaded %ls", it->label);
    apps_activate(window);
}

static void set_mouse(LPARAM lp)
{
    from_canvas(GET_X_LPARAM(lp), GET_Y_LPARAM(lp), &d.mouse_u, &d.mouse_v);
    d.hovering = true;
    track_icon();
}

static LRESULT CALLBACK dock_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == d.msg_shellhook && d.msg_shellhook) {
        UINT code = (UINT)(wp & 0x7FFF);
        if ((wp & 0x8000) && code == HSHELL_REDRAW) {
            for (int i = 0; i < d.count; i++)
                if (apps_owns_window(&d.items[i], (HWND)lp) && GetForegroundWindow() != (HWND)lp) {
                    d.items[i].attention = true;
                    if (!cfg()->zoom_trigger) start_bounce(&d.items[i]);
                }
        } else if (code == HSHELL_WINDOWACTIVATED || code == HSHELL_RUDEAPPACTIVATED) {
            for (int i = 0; i < d.count; i++)
                if (d.items[i].attention && apps_owns_window(&d.items[i], (HWND)lp)) {
                    d.items[i].attention = false;
                    d.dirty = true;
                    app_wake();
                }
            dock_windows_changed();
        } else if (code == HSHELL_WINDOWCREATED || code == HSHELL_WINDOWDESTROYED ||
                   code == HSHELL_WINDOWREPLACED) {
            dock_windows_changed();
        }
        return 0;
    }
    if (msg == d.msg_taskbar && d.msg_taskbar) {
        RegisterShellHookWindow(h);
        d.appbar = false;
        update_geometry();
        app_wake();
        return 0;
    }

    switch (msg) {
    case WM_DOCK_OVERLAY:
        d.dirty = true;
        app_wake();
        return 0;

    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;

    case WM_MOUSEMOVE:
        if (!d.tracking) {
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, h, 0 };
            TrackMouseEvent(&tme);
            d.tracking = true;
        }
        set_mouse(lp);
        if (d.drag_armed && !d.dragging &&
            hypotf(d.mouse_u - d.drag_u0, d.mouse_v - d.drag_v0) > 8.f * d.scale) {
            d.dragging = true;
            d.drag_moved = false;
            d.pressed = -1;
            press_clear();
            preview_hide();
        }
        if (d.dragging) drag_update();
        if (d.hover_amt <= 0.002f) {
            d.wave_u = d.mouse_u;
            d.wave_vel = 0.f;
        }
        int recent_item = pointer_slot(false);
        if (!d.dragging && recent_item >= 0 && recent_item < d.count &&
            d.items[recent_item].kind == ITEM_APP)
            project_recent_refresh(&d.items[recent_item], project_recent_source(&d.items[recent_item]));
        preview_hover(recent_item);
        if (wants_hide()) {
            KillTimer(h, TIMER_HIDE);
            KillTimer(h, TIMER_AUTOHIDE0);
            set_hide_target(0.f);
        }
        if (!cfg()->zoom_trigger || d.dragging || d.pressed >= 0 || recent_item != d.hot ||
            d.hide_amt > 0.f || d.animating) {
            d.dirty = true;
            app_wake();
        }
        return 0;

    case WM_MOUSELEAVE:
        d.tracking = false;
        if (GetCapture() == h) return 0;
        end_hover(h);
        return 0;

    case WM_LBUTTONDOWN:
        set_mouse(lp);
        if (d.hover_amt <= 0.002f) {
            d.wave_u = d.mouse_u;
            d.wave_vel = 0.f;
        }
        KillTimer(h, TIMER_PREVIEW);
        d.pressed = pointer_slot(false);
        press_start(d.pressed);
        if (cfg()->zoom_trigger && d.pressed >= 0) d.zoom_until = GetTickCount64() + 170;
        int item = pointer_slot(true);
        if (item >= 0 && !is_launchpad(&d.items[item]) && d.items[item].kind != ITEM_WINDOW &&
            !(cfg()->bin_last && d.items[item].recycle_bin)) {
            d.drag_armed = true;
            d.drag_item = item;
            d.drag_u0 = d.mouse_u;
            d.drag_v0 = d.mouse_v;
        }
        SetCapture(h);
        d.dirty = true;
        app_wake();
        return 0;

    case WM_LBUTTONUP: {
        set_mouse(lp);
        bool near_press = hypotf(d.mouse_u - d.drag_u0, d.mouse_v - d.drag_v0) < d.B * 0.5f;
        if (d.dragging && (d.drag_moved || d.drag_remove || !near_press)) {
            d.dragging = false;
            ReleaseCapture();
            drag_finish();
            d.pressed = -1;
            recheck_hover(h);
            return 0;
        }
        int idx = d.drag_armed && near_press ? d.drag_item : pointer_slot(false);
        int was = d.dragging ? d.drag_item : d.pressed;
        d.dragging = d.drag_armed = false;
        d.pressed = -1;
        ReleaseCapture();
        if (was >= 0 && was == idx) on_click(idx, (wp & (MK_SHIFT | MK_CONTROL)) != 0);
        recheck_hover(h);
        d.dirty = true;
        app_wake();
        return 0;
    }

    case WM_CAPTURECHANGED:
        if (d.dragging && (HWND)lp != h) {
            d.dragging = false;
            d.drag_armed = false;
            app_reload();
        }
        return 0;

    case WM_MBUTTONUP:
        set_mouse(lp);
        on_click(pointer_slot(false), true);
        return 0;

    case WM_RBUTTONDOWN:
        preview_cancel_wait();
        preview_hide();
        return 0;

    case WM_RBUTTONUP:
        preview_cancel_wait();
        set_mouse(lp);
        show_menu(pointer_slot(true));
        recheck_hover(h);
        return 0;

    case WM_DROPFILES:
        on_drop((HDROP)wp);
        return 0;

    case WM_MOUSEWHEEL: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ScreenToClient(h, &pt);
        from_canvas(pt.x, pt.y, &d.mouse_u, &d.mouse_v);
        track_icon();
        scroll_windows(pointer_slot(false), GET_WHEEL_DELTA_WPARAM(wp));
        return 0;
    }

    case WM_BIN_CHANGED: {
        PIDLIST_ABSOLUTE *items = NULL;
        LONG event = 0;
        HANDLE change = SHChangeNotification_Lock((HANDLE)wp, (DWORD)lp, &items, &event);
        if (change) {
            SHChangeNotification_Unlock(change);
            trace("dock: recycle shell event");
            schedule_bin_query();
        }
        return 0;
    }
    case WM_BIN_RESULT:
        finish_bin_query((uint32_t)wp, (int)lp);
        return 0;
    case WM_TIMER:
        KillTimer(h, wp);
        if (wp == TIMER_PREVIEW) {
            if (d.hovering && d.preview_wait >= 0 && pointer_slot(false) == d.preview_wait &&
                has_windows(d.preview_wait) && !preview_blocked()) {
                uint64_t left = hover_preview_delay_left(d.preview_due, GetTickCount64());
                if (left) {
                    SetTimer(h, TIMER_PREVIEW, (UINT)left, NULL);
                    return 0;
                }
                POINT cursor;
                if (GetCursorPos(&cursor) && WindowFromPoint(cursor) == h && ScreenToClient(h, &cursor)) {
                    float u, v;
                    from_canvas(cursor.x, cursor.y, &u, &v);
                    if (hit_slot(u, false) == d.preview_wait) open_preview(d.preview_wait);
                }
            }
            preview_cancel_wait();
        } else if (wp == TIMER_SPRING) {
            spring_open();
        } else if (wp == TIMER_SCAN) {
            scan_apps(true);
        } else if (wp == TIMER_BIN_QUERY) {
            start_bin_query();
        } else if (wp == TIMER_BIN_POLL && d.bin_wanted) {
            SetTimer(h, TIMER_BIN_POLL, BIN_POLL_MS, NULL);
            schedule_bin_query();
        } else if (wp == TIMER_HIDE || wp == TIMER_AUTOHIDE0) {
            if (wants_hide() && !dock_interacting()) set_hide_target(1.f);
        }
        return 0;

    case WM_DOCK_EDGE:
        dock_edge_update();
        return 0;

    case WM_APP_APPBAR:
        if (wp == ABN_POSCHANGED) { update_geometry(); app_wake(); }
        return 0;

    case WM_DPICHANGED:
        PostMessageW(h, WM_APP_SCALE, 0, 0);
        return 0;
    case WM_APP_SCALE:
        update_geometry();
        app_wake();
        return 0;

    case WM_SETTINGCHANGE:
        if (wp == SPI_SETWORKAREA) { update_geometry(); app_wake(); }
        return 0;

    case WM_CLOSE:
        app_quit();
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

HWND dock_hwnd(void) { return d.hwnd; }

bool dock_show_app(const wchar_t *app_id, const wchar_t *name)
{
    for (int i = 0; i < d.count; i++) {
        const Item *it = &d.items[i];
        if (!it->nwin || !IsWindow(it->wins[0])) continue;
        if ((!app_id[0] || _wcsicmp(it->match_aumid, app_id)) && (!name[0] || _wcsicmp(it->label, name))) continue;
        apps_activate(it->wins[0]);
        return true;
    }
    return false;
}

const IconMips *dock_window_art(HWND window, const wchar_t **label)
{
    for (int i = 0; i < d.count; i++) {
        const Item *it = &d.items[i];
        if (it->kind != ITEM_APP || !it->has_icon || !apps_owns_window(it, window)) continue;
        *label = it->label;
        return &it->icon;
    }
    return NULL;
}

bool dock_busy(void) { return d.dirty || d.animating || d.need_capture; }

bool dock_sliding(void)
{
    return d.hwnd && (d.hide_amt != d.hide_target || fabsf(d.hide_vel) >= 0.02f);
}

bool dock_animating(void) { return d.animating; }

bool dock_frame(float dt)
{
    if (!d.hwnd) return false;
    if (d.need_capture) {
        if (!hide_defer_capture(dock_sliding(), d.hide_target > 0.5f, dock_has_glass()))
            capture_background(false);
    }
    tick(dt);
    if (d.dirty || d.animating) render();
    return d.animating;
}

void dock_background_changed(void)
{
    int st = app_surface_style(cfg()->style);
    if (st != STYLE_GLASS && st != STYLE_FROSTED) return;
    d.need_capture = true;
    app_wake();
}

UINT dock_glass_poll(UINT base, ULONGLONG now)
{
    int st = app_surface_style(cfg()->style);
    if (!d.hwnd || dock_suppressed() || (st != STYLE_GLASS && st != STYLE_FROSTED) ||
        !IsWindowVisible(d.hwnd) || (d.hide_target > 0.5f && d.hide_amt > 0.995f) || popup_covers(d.hwnd)) return 0;
    if (glass_due(&d.glass, base, now)) {
        d.need_capture = true;
        app_wake();
    }
    return glass_period_for(&d.glass, base);
}

void dock_theme_changed(void)
{
    update_theme();
    app_wake();
}

void dock_fullscreen_changed(void)
{
    if (app.fullscreen) {
        d.edge_hover = d.fs_revealed = d.hovering = d.on_icon = d.tracking = false;
        d.pressed = -1;
        d.hide_amt = d.hide_target = 1.f;
        d.hide_vel = 0.f;
        KillTimer(d.hwnd, TIMER_HIDE);
        KillTimer(d.hwnd, TIMER_AUTOHIDE0);
        KillTimer(d.hwnd, TIMER_BIN_POLL);
        preview_hide();
        ShowWindow(d.hwnd, SW_HIDE);
        place_backdrop(0, 0, 0, 0, false);
    } else {
        d.fs_revealed = d.hovering = d.on_icon = d.tracking = false;
        d.pressed = -1;
        d.overlaps_active = cfg()->intellihide && !cfg()->autohide && !cfg()->reserve_space &&
                            foreground_overlaps(GetForegroundWindow());
        if (wants_hide()) {
            d.hide_amt = d.hide_target = 1.f;
            d.hide_vel = 0.f;
        } else {
            d.hide_target = 0.f;
        }
        ShowWindow(d.hwnd, SW_SHOWNOACTIVATE);
        d.need_capture = true;
        d.dirty = true;
        if (d.bin_wanted) {
            SetTimer(d.hwnd, TIMER_BIN_POLL, BIN_POLL_MS, NULL);
            schedule_bin_query();
        }
        dock_edge_update();
    }
}

void dock_apply(bool apps_changed)
{
    static int last_style = -1;
    static int last_lp = -1, last_tiles = -1;
    if (last_lp != (int)cfg()->launchpad_icon) {
        last_lp = (int)cfg()->launchpad_icon;
        apps_changed = true;
    }
    if (apps_changed) rebuild_items();
    quiet_system_minimize(d.front);
    if (last_tiles != cfg()->icon_tiles) {
        last_tiles = cfg()->icon_tiles;
        d.icon_px = 0;
    }
    if (cfg()->style != last_style) {
        last_style = cfg()->style;
        if (last_style != STYLE_GLASS && last_style != STYLE_FROSTED) glass_free(&d.glass);
    }
    scan_apps(!apps_changed || d.count > 0);
    update_theme();
    update_geometry();
    dock_edge_update();
    if (cfg()->autohide) {
        if (!d.hovering) SetTimer(d.hwnd, TIMER_AUTOHIDE0, 1200, NULL);
    } else {
        KillTimer(d.hwnd, TIMER_HIDE);
        KillTimer(d.hwnd, TIMER_AUTOHIDE0);
        if (!wants_hide()) set_hide_target(0.f);
    }
    d.need_capture = true;
    d.dirty = true;
    app_wake();
}

bool dock_create(void)
{
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.hInstance = app.inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpfnWndProc = dock_proc;
    app_window_icons(&wc);
    wc.lpszClassName = L"Dock";
    RegisterClassExW(&wc);

    RECT mon;
    display_area(&mon, NULL);
    int cx = (mon.left + mon.right) / 2, cy = mon.bottom - 40;
    d.hot = d.pressed = d.drag_item = d.preview_wait = d.press_item = d.spring_item = -1;
    d.poof_t = -1.f;
    d.bd_kind = -1;
    d.backdrop = win_backdrop(L"DockBackdrop", cx, cy);
    d.hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_ACCEPTFILES,
                             L"Dock", APP_NAME, WS_POPUP, cx, cy, 1, 1, d.backdrop, NULL, app.inst, NULL);
    if (!d.hwnd || !d.backdrop) return false;
    set_window_plain(d.backdrop);
    d.win_x = cx;

    trace("dock: windows made");
    dock_apply(true);
    trace("dock: %d items, window %d,%d %dx%d", d.count, d.win_x, d.win_y, d.win_w, d.win_h);
    for (int i = 0; i < d.count; i++) d.items[i].presence = d.items[i].presence_target;
    capture_background(true);
    trace("dock: background captured, clean %d", (int)d.glass.clean);
    bool first_glass = dock_has_glass();
    if (first_glass) render();
    ShowWindow(d.hwnd, SW_SHOWNOACTIVATE);
    if (!first_glass) render();
    trace("dock: first frame drawn, visible %d", (int)IsWindowVisible(d.hwnd));

    d.msg_shellhook = RegisterWindowMessageW(L"SHELLHOOK");
    d.msg_taskbar = RegisterWindowMessageW(L"TaskbarCreated");
    RegisterShellHookWindow(d.hwnd);
    trace("dock: drop target %d", (int)drop_target_register(d.hwnd, drag_hover, drag_away));
    return true;
}

void dock_destroy(void)
{
    if (!d.hwnd) return;
    min_anim_stop();
    quiet_system_minimize(NULL);
    watch_bin(false);
    appbar_remove();
    DeregisterShellHookWindow(d.hwnd);
    drop_target_revoke(d.hwnd);
    for (int i = 0; i < d.count; i++) {
        icon_free(&d.items[i].icon);
        drop_window_thumb(&d.items[i]);
    }
    mask_free(&d.label);
    glass_free(&d.glass);
    canvas_free(&d.cv);
    DestroyWindow(d.hwnd);
    if (d.backdrop) DestroyWindow(d.backdrop);
    d.hwnd = d.backdrop = NULL;
}
