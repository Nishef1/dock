#include "menubar.h"
#include "dock/hide_policy.h"
#include "dock/dock.h"
#include "dock/drop_target.h"
#include "ui/icons.h"
#include "ui/shelf.h"
#include "ui/clipboard_hist.h"
#include "ui/volume_hud.h"
#include "ui/flags.h"
#include "panels.h"
#include "system/sound_motion.h"
#include "system/media.h"
#include "system/ai_usage.h"
#include "app/app.h"
#include "settings/settings.h"
#include "core/platform.h"
#include "core/motion.h"
#include "core/calendar.h"
#include "render/canvas.h"
#include "render/glass.h"
#include "render/glass_geometry.h"
#include "render/font.h"
#include "render/icon_source.h"
#include "shell/shell.h"
#include "window_layout.h"
#include "app_menus.h"
#include "layouts.h"
#include "shell/workspace_policy.h"
#include "system/system.h"
#include "system/tray_mirror.h"
#include "system/tray_input.h"
#include "ui/menu.h"
#include "ui/notice.h"
#include "ui/timer_panel.h"
#include "ui/menu_geometry.h"
#include "search/spotlight.h"
#include <windowsx.h>
#include <commctrl.h>
#include <objbase.h>
#include <shellapi.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <wchar.h>

#define WM_APP_APPBAR (WM_APP + 2)
#define WM_APP_SCALE    (WM_APP + 4)
#define WM_APP_WORKSPACE (WM_APP + 5)
#define WM_APP_VOLUME (WM_APP + 6)
#define WM_APP_MENUS (WM_APP + 7)
#define TIMER_TICK    1
#define TIMER_WEATHER 2
#define WEATHER_EVERY (15u * 60u * 1000u)
#define TIMER_HIDE    3
#define TIMER_TRAY    4
#define TIMER_WORKSPACE_MOVE 5
#define TIMER_TRAY_CHANGE 6
#define TIMER_AI_USAGE 7
#define TIMER_MEDIA_TITLE 8
#define TIMER_LANGUAGE 9
#define MAX_EL        64
#define WORKSPACE_BUTTONS 6
#ifndef DWM_CLOAKED_SHELL
#define DWM_CLOAKED_SHELL 2
#endif

typedef enum {
    EL_SYSTEM, EL_APPNAME, EL_MENU, EL_INPUT, EL_WEATHER, EL_BATTERY, EL_WIFI, EL_VOLUME,
    EL_SEARCH, EL_CONTROL, EL_CLOCK, EL_STATS, EL_DATE, EL_DATE_SOLAR, EL_TRAY_APP, EL_TRAY_OVERFLOW,
    EL_WORKSPACE, EL_WORKSPACE_ADD, EL_MEDIA, EL_AI_USAGE, EL_NOTICE, EL_ACCESSORY, EL_SHELF, EL_CLIPBOARD, EL_TIMER
} ElKind;

typedef WorkspaceApps WorkspaceSnapshot;

static SRWLOCK workspace_lock = SRWLOCK_INIT;
static struct {
    HWND target;
    unsigned generation;
    bool busy;
    ULONGLONG requested;
    WorkspaceSnapshot snapshot;
} workspace_job;

typedef struct El {
    ElKind  kind;
    wchar_t text[96];
    int     index, band;
    bool    right;
    bool    glyph, compact;
    float   x, w, icon_w, leading, pad;
    Mask    mask;
} El;

enum {
    ID_ABOUT = 100, ID_SYSSETTINGS, ID_DOCKSETTINGS, ID_TASKMGR, ID_SLEEP, ID_RESTART, ID_SHUTDOWN,
    ID_LOCK, ID_SIGNOUT, ID_QUIT_DOCK, ID_TOGGLE_TASKBAR, ID_LAUNCHPAD, ID_HIBERNATE,
    ID_MINIMIZE, ID_ZOOM, ID_CLOSEWIN, ID_QUITAPP, ID_HIDE, ID_HIDEOTHERS,
    ID_CHROME_NEW, ID_CHROME_PRIVATE, ID_CHROME_DOWNLOADS,
    ID_SHUT_PRESET = 900, ID_SHUT_CUSTOM = 906, ID_SHUT_CANCEL = 907,
    ID_APP_WINDOW = 1000,
    ID_LAYOUT = 1200, ID_ARRANGE = 1220, ID_NEXT_DISPLAY = 1230, ID_SHOW_DESKTOP, ID_TASK_VIEW,
    ID_MINIMIZED = 1300,
    ID_LAYOUTS_SAVE = 1400, ID_LAYOUTS_FORGET, ID_LAYOUTS = 1410,
    ID_GENERIC = 2000
};

static struct {
    HWND   hwnd, backdrop, tray_tip;
    RECT   tray_tip_rect;
    Canvas cv;
    Glass  glass;
    bool   need_capture, dirty, shown;
    float  s;
    RECT   mon;
    int    win_x, win_y, win_w, win_h;
    bool   appbar;
    El     el[MAX_EL];
    int    nel;
    int    hot, open;
    bool   tracking;
    int    bd_kind;
    HWND   fg;
    wchar_t app_name[128], app_icon_source[MAX_PATH];
    IconMips app_icon;
    wchar_t clock[96], date[96], solar[96];
    wchar_t lang[96];
    wchar_t country[4];
    int    battery, accessories[3], accessory_count;
    unsigned accessory_class[3];
    bool   charging;
    float  volume, volume_drawn;
    bool   volume_ready;
    AiUsage ai;
    MediaState media;
    bool   media_want;
    uint64_t media_dismissed;
    double media_title_since;
    bool   media_title_timer, media_title_moving;
    struct { RECT box; float left, right, cy; Rgba ink; Image under; } title;
    float  media_amount, media_velocity;
    TrayMirrorEntry tray[TRAY_MIRROR_MAX];
    int    tray_n;
    int    tray_hidden, tray_pref[TRAY_MIRROR_MAX];
    bool   tray_panel[TRAY_MIRROR_MAX];
    uint64_t tray_drag;
    POINT  tray_press;
    int    order_drag, order_target;
    HWND   fly_hwnd;
    Canvas fly_cv;
    uint64_t fly_id;
    bool   fly_active, fly_held;
    float  fly_x, fly_y, fly_size, fly_vx, fly_vy, fly_vs, fly_to_x, fly_to_y, fly_to_size;
    struct { uint64_t key; float offset, velocity; } slide[MAX_EL];
    int    nslide;
    wchar_t tray_path[PATH_CAP];
    HWND   tray_shell;
    HWINEVENTHOOK tray_watch;
    bool   tray_change_pending;
    ULONGLONG tray_changed_at;
    int    workspace_count, workspace_current;
    WorkspaceApps workspace_apps;
    bool   workspace_close_after;
    int    workspace_move_target, workspace_move_expected, workspace_move_count;
    ULONGLONG workspace_move_deadline;
    ULONGLONG device_poll;
    NetState net;
    Stats  st;
    uint64_t st_sig;
    wchar_t weather[24];
    int    weather_code;
    bool   weather_day;
    float  wx_lat, wx_lon;
    UINT   wx_retry;
    bool   wx_retry_armed;
    int    wx_units;
    bool   log_layout;
    float  reveal, reveal_v;
    bool   reveal_want;
    int    y_now;
    float  system_open, system_velocity, system_click;
    float  pill_x, pill_w, pill_vx, pill_vw;
    bool   pill_on, pill_moving, moving_only;
    Image  bands;
    bool   bands_dark[3];
} b;

HWND menubar_hwnd(void) { return b.shown ? b.hwnd : NULL; }

static const Config *cfg(void) { return settings_visual_config(); }
static bool hiding(void) { return cfg()->mb_autohide; }

static bool fly_moving(void);

static float system_icon_target(void)
{
    return b.open >= 0 && b.open < b.nel && b.el[b.open].kind == EL_SYSTEM ? 1.f : 0.f;
}

static bool system_icon_moving(void)
{
    return cfg()->mb_system && (b.system_click < 1.f || b.system_open != system_icon_target());
}

static bool media_title_scrolling(void)
{
    return b.media_title_moving && !app.fullscreen && (!hiding() || b.reveal > 0.01f);
}

static double title_clock_ms(void)
{
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    return (double)now.QuadPart * 1000.0 / (double)frequency.QuadPart;
}

bool menubar_busy(void)
{
    if (!b.shown) return false;
    float target = b.reveal_want ? 1.f : 0.f;
    return b.dirty || b.need_capture || notice_badge_busy() || (cfg()->mb_volume && b.volume_drawn != b.volume) ||
           b.media_amount != (b.media_want ? 1.f : 0.f) || b.nslide || fly_moving() || b.pill_moving || system_icon_moving() || media_title_scrolling() ||
           (hiding() && fabsf(b.reveal - target) > 0.001f);
}


static void app_name_of(HWND h, const wchar_t *exe, wchar_t *out, int cap)
{
    out[0] = 0;
    if (!h) return;
    const wchar_t *base = wcsrchr(exe, L'\\');
    base = base ? base + 1 : exe;
    if (!_wcsicmp(base, L"explorer.exe")) {
        wcsncpy(out, L"File Explorer", (size_t)cap - 1);
        return;
    }
    if (!_wcsicmp(base, L"ApplicationFrameHost.exe") || !exe[0] || !exe_description(exe, out, cap)) {
        GetWindowTextW(h, out, cap);
        wchar_t *dash = wcsrchr(out, L'-');
        if (dash && dash[1] == L' ') memmove(out, dash + 2, (wcslen(dash + 2) + 1) * sizeof(wchar_t));
    }
    if (!out[0] && exe[0]) {
        wcsncpy(out, base, (size_t)cap - 1);
        wchar_t *dot = wcsrchr(out, L'.');
        if (dot) *dot = 0;
    }
}

static void refresh_app_icon(const wchar_t *path)
{
    if (!cfg()->mb_app_icon) path = L"";
    if (_wcsicmp(b.app_icon_source, path) == 0) return;
    icon_free(&b.app_icon);
    wcscpy(b.app_icon_source, path);
    if (*path) icon_load(path, 64, &b.app_icon);
}

static void read_clock(wchar_t *time, wchar_t *date, wchar_t *solar, int cap)
{
    time[0] = date[0] = solar[0] = 0;
    const Config *c = cfg();
    SYSTEMTIME now;
    GetLocalTime(&now);
    if (c->mb_clock) {
        const wchar_t *pattern = NULL;
        if (c->mb_clock_mode == 1) pattern = c->mb_seconds ? L"h:mm:ss tt" : L"h:mm tt";
        if (c->mb_clock_mode == 2) pattern = c->mb_seconds ? L"HH:mm:ss" : L"HH:mm";
        GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, !pattern && !c->mb_seconds ? TIME_NOSECONDS : 0,
                        &now, pattern, time, cap);
    }
    if (c->mb_date && c->mb_calendar != 1) {
        const wchar_t *pattern;
        if (c->mb_date_format == CAL_NUMERIC) pattern = c->mb_weekday ? L"ddd yyyy/MM/dd" : L"yyyy/MM/dd";
        else if (c->mb_date_format == CAL_LONG) pattern = c->mb_weekday ? L"dddd, MMMM d, yyyy" : L"MMMM d, yyyy";
        else pattern = c->mb_weekday ? L"ddd MMM d" : L"MMM d";
        CalDate d = {now.wYear, now.wMonth, now.wDay};
        if (!calendar_template(c->mb_date_template, d, now.wDayOfWeek, false, false, date, cap))
            GetDateFormatEx(L"en-US", 0, &now, pattern, date, cap, NULL);
    }
    if (c->mb_date && c->mb_calendar != 0) {
        CalDate d = solar_from_gregorian((CalDate){now.wYear, now.wMonth, now.wDay});
        solar_bar_label(c->mb_solar_template, d, now.wDayOfWeek, c->mb_date_format,
                        c->mb_weekday, c->mb_date_digits != 1, solar, cap);
    }
    if (c->mb_date_digits == 2 || (c->mb_date_digits == 0 && calendar_grid_is_persian(c->calendar_grid, c->mb_calendar))) solar_digits(time);
    if (c->mb_date_digits == 2) solar_digits(date);
}

static void read_lang(wchar_t *out, int cap, wchar_t country[4])
{
    HWND fg = b.fg ? b.fg : GetForegroundWindow();
    KbLayout layout;
    keyboard_describe(keyboard_current(fg), &layout);
    wcsncpy(out, cfg()->mb_input_name ? layout.name : layout.code, (size_t)cap - 1);
    out[cap - 1] = 0;
    wcscpy(country, layout.country);
}

static void rebuild(void);
static void schedule_tick(void);

static void language_check(void)
{
    static DWORD thread;
    static HKL current;
    HWND fg = GetForegroundWindow();
    wchar_t cls[64] = L"";
    if (!fg || !GetClassNameW(fg, cls, ARRAYSIZE(cls)) || !_wcsicmp(cls, L"Windows.UI.Core.CoreWindow")) return;
    DWORD owner = GetWindowThreadProcessId(fg, NULL);
    HKL hkl = GetKeyboardLayout(owner);
    bool changed = owner == thread && current && hkl && hkl != current;
    thread = owner;
    current = hkl;
    if (!changed) return;
    KbLayout layout;
    keyboard_describe(hkl, &layout);
    volume_hud_show_layout(layout.country, layout.name);
    if (b.shown) {
        read_lang(b.lang, ARRAYSIZE(b.lang), b.country);
        rebuild();
    }
    app_wake();
}

void menubar_layout_key(bool up)
{
    if (up && b.hwnd) SetTimer(b.hwnd, TIMER_LANGUAGE, 60, NULL);
    else language_check();
}

static void read_weather(wchar_t *out, int cap, int *code, bool *day)
{
    out[0] = 0;
    *code = -1;
    *day = true;
    if (!cfg()->weather || !config_has_place(cfg())) return;
    Weather w;
    weather_get(&w);
    if (!w.valid) return;
    swprintf(out, (size_t)cap, L"%d\x00B0", (int)lroundf(w.temp));
    *code = w.code;
    *day = w.is_day;
}


static float font_px(void) { return roundf(cfg()->mb_text * b.s); }
static int ai_text_px(void) { return (int)lroundf(fmaxf(11.f*b.s, font_px()*.88f)); }

static void add(ElKind kind, const wchar_t *text, bool right, int index, bool glyph)
{
    if (b.nel >= MAX_EL) return;
    El *e = &b.el[b.nel++];
    memset(e, 0, sizeof *e);
    e->kind = kind;
    e->right = right;
    e->band = right ? BAR_POSITION_RIGHT : BAR_POSITION_LEFT;
    e->index = index;
    e->glyph = glyph;
    wcsncpy(e->text, text, 95);
}

static void free_elements(void)
{
    for (int i = 0; i < b.nel; i++) mask_free(&b.el[i].mask);
    b.nel = 0;
}

static void clean_menu_text(const wchar_t *raw, wchar_t *clean, int cap)
{
    int k = 0;
    for (int j = 0; raw[j] && k < cap - 1; j++) {
        if (raw[j] == L'\t') break;
        if (raw[j] == L'&') {
            if (raw[j + 1] == L'&') { clean[k++] = L'&'; j++; }
            continue;
        }
        clean[k++] = raw[j];
    }
    clean[k] = 0;
}

enum { REAL_MENU = 1000 };

static HMENU app_menu(void)
{
    if (!cfg()->mb_app_menus || !b.fg || !IsWindow(b.fg)) return NULL;
    HMENU m = GetMenu(b.fg);
    return m && IsMenu(m) && GetMenuItemCount(m) > 0 ? m : NULL;
}


enum { USAGE_PCT = 1, USAGE_AMOUNT = 2, USAGE_BAR = 4, USAGE_METER = 8, USAGE_GRAPH = 16 };
enum { ST_NETWORK = STAT_COUNT };

static bool gpu_temp_on(int kind) { return kind == STAT_GPU && cfg()->st_gpu_temp && stats_has_nv(); }

static int usage_style(int kind)
{
    const int local[] = { 0, USAGE_PCT, USAGE_AMOUNT, USAGE_PCT | USAGE_AMOUNT, USAGE_BAR, USAGE_METER, USAGE_GRAPH };
    const int fallback[] = { USAGE_BAR, USAGE_PCT, USAGE_BAR | USAGE_PCT, USAGE_METER };
    int mode = cfg()->st_display[kind];
    int style = mode > 0 && mode < (int)ARRAYSIZE(local) ? local[mode] : fallback[cfg()->st_style];
    if (gpu_temp_on(kind)) {
        if (!cfg()->st_gpu) return USAGE_PCT;
        if (!(style & USAGE_METER)) style |= USAGE_PCT;
    }
    return style;
}

static float app_icon_size(void) { return roundf(font_px() * 1.22f); }
static float tray_icon_size(void) { return fmaxf(roundf(17.f*b.s), roundf(font_px() * 1.38f)); }
static float status_icon_size(void) { return roundf(font_px() * 1.30f); }

static float bar_gap(void) { return roundf(cfg()->mb_gap * b.s); }

static const Rgba bar_alert = { 1.f, 0.27f, 0.23f, 1.f };

static bool status_control(ElKind kind)
{
    return kind == EL_TRAY_OVERFLOW || kind == EL_WIFI || kind == EL_VOLUME ||
           kind == EL_SEARCH || kind == EL_CONTROL || kind == EL_NOTICE || kind == EL_SHELF || kind == EL_CLIPBOARD;
}

static int bar_text_size(ElKind kind)
{
    int px = (int)font_px();
    if (kind == EL_CLOCK) return px + (int)fmaxf(1.f, roundf(b.s));
    return px;
}

static int bar_text_weight(ElKind kind)
{
    if (kind == EL_DATE || kind == EL_MENU) return FW_NORMAL;
    return kind == EL_CLOCK || kind == EL_WORKSPACE ? FW_SEMIBOLD : FW_MEDIUM;
}

static int stats_font(void) { return (int)roundf(font_px()); }
static void stats_percent(int kind, wchar_t text[8])
{
    float v = b.st.pct[kind];
    if (b.st.valid && isfinite(v) && v >= 0.f) swprintf(text, 8, L"%.0f%%", fminf(v, 100.f));
    else wcscpy(text, L"\x2014");
}

static void gpu_temperature(wchar_t text[16])
{
    if (b.st.valid && b.st.gpu_celsius >= 0) swprintf(text, 16, L"%d°C", b.st.gpu_celsius);
    else wcscpy(text, L"\x2014");
}

static void network_label(bool upload, wchar_t text[32])
{
    wchar_t value[24] = L"\x2014";
    if (b.st.valid && b.st.net_valid) {
        if (cfg()->st_net_mode == 1)
            stats_size_text(upload ? b.st.net_bytes_out : b.st.net_bytes_in, value, ARRAYSIZE(value));
        else stats_rate_text(upload ? b.st.net_up : b.st.net_down, value, ARRAYSIZE(value));
    }
    swprintf(text, 32, upload ? L"\x2191 %ls" : L"\x2193 %ls", value);
}

static float metric_width(const wchar_t *text)
{
    return ceilf(ui_text_w(text, stats_font(), FW_SEMIBOLD));
}

static float reserved_width(const wchar_t *text, const wchar_t *widest, const wchar_t *other)
{
    return fmaxf(metric_width(text), fmaxf(metric_width(widest), metric_width(other)));
}

static float percent_width(const wchar_t *text, int style)
{
    return reserved_width(text, (style & USAGE_METER) ? L"100%" : L"88%", L"88%");
}

static float temperature_width(const wchar_t *text) { return reserved_width(text, L"88\x00B0" L"C", L"\x2014"); }

static float network_width(bool upload, const wchar_t *text)
{
    bool total = cfg()->st_net_mode == 1;
    if (upload) return reserved_width(text, total ? L"\x2191 888 GB" : L"\x2191 888.8 MB/s",
                                      total ? L"\x2191 8.8 GB" : L"\x2191 888 KB/s");
    return reserved_width(text, total ? L"\x2193 888 GB" : L"\x2193 888.8 MB/s",
                          total ? L"\x2193 8.8 GB" : L"\x2193 888 KB/s");
}

static float amount_width(int kind, const wchar_t *text)
{
    if (kind == STAT_CPU) return reserved_width(text, L"88.8 cores", L"8.8 cores");
    return reserved_width(text, L"888 GB", L"8.8 GB");
}

static Rgba metric_color(int k, float value, Rgba fallback)
{
    COLORREF color;
    if (config_color(cfg()->st_color[k], &color))
        return (Rgba){GetRValue(color) / 255.f, GetGValue(color) / 255.f, GetBValue(color) / 255.f, 1.f};
    return value >= 0.f ? panel_load_color(value, fallback) : fallback;
}

static void metric_amount(int k, wchar_t *out, int cap)
{
    wcscpy(out, L"\x2014");
    if (!b.st.valid) return;
    if (k == STAT_CPU && b.st.pct[k] >= 0.f && b.st.cores > 0)
        swprintf(out, (size_t)cap, L"%.1f cores", (double)b.st.pct[k] * b.st.cores / 100.0);
    else if (k == STAT_RAM && b.st.ram_total) stats_size_text(b.st.ram_used, out, cap);
    else if (k == STAT_GPU && b.st.vram_total) stats_size_text(b.st.vram_used, out, cap);
    else if (k == STAT_DISK && b.st.disk_total) stats_size_text(b.st.disk_total - b.st.disk_free, out, cap);
}

static float gpu_percent_width(int style)
{
    wchar_t text[8];
    stats_percent(STAT_GPU, text);
    return percent_width(text, style) + ((style & USAGE_METER) ? 7.f*b.s : 0.f);
}

static float gpu_metrics_width(int style, bool compact)
{
    float percent = cfg()->st_gpu ? gpu_percent_width(style) : 0.f;
    wchar_t text[16];
    gpu_temperature(text);
    float temp = compact ? 0.f : temperature_width(text);
    return menu_bar_pair_width(percent, temp, 6.f*b.s);
}

static const wchar_t *stats_label(int kind)
{
    static const wchar_t *names[STAT_COUNT] = {L"CPU", L"MEM", L"GPU", L"DISK"};
    return names[kind];
}

static int stats_marker(int kind)
{
    return (kind == STAT_CPU || kind == STAT_RAM) ? cfg()->st_marker[kind] : 1;
}

static int stats_label_font(void) { return (int)roundf(font_px() * 0.93f); }

static float stats_marker_width(int kind)
{
    float icon = roundf(font_px() * 1.05f);
    const wchar_t *label = stats_label(kind);
    int style = stats_marker(kind);
    float text = ui_text_w(label, stats_label_font(), FW_SEMIBOLD);
    return (style == 1 ? icon : style == 2 ? icon + 3.f*b.s + text : text) + 5.f*b.s;
}

static float stats_width(int kind, bool compact)
{
    float s = b.s;
    wchar_t text[32];
    if (kind == ST_NETWORK) {
        network_label(false, text);
        float down = network_width(false, text);
        if (!compact) network_label(true, text);
        return menu_bar_pair_width(down, compact ? 0.f : network_width(true, text), 6.f*s);
    }
    float w = stats_marker_width(kind);
    int style = usage_style(kind);
    if (style & USAGE_BAR) w += 8.f * s;
    if (!gpu_temp_on(kind) && (style & (USAGE_PCT | USAGE_METER))) {
        stats_percent(kind, text);
        w += percent_width(text, style) + (style == USAGE_METER ? 8.f : 1.f) * s;
    }
    if (style & USAGE_AMOUNT) {
        metric_amount(kind, text, ARRAYSIZE(text));
        w += amount_width(kind, text) + 2.f * s;
    }
    if (style & USAGE_GRAPH) w += 30.f * s;
    if (gpu_temp_on(kind)) w += gpu_metrics_width(style, compact);
    return w;
}

static void draw_stats_item(Canvas *c, const El *e, float H, Rgba text)
{
    float s = b.s, px = font_px(), x = e->x + menu_bar_metric_padding(bar_gap(), b.s) * 0.5f, cy = H * 0.5f;
    int kind = e->index, text_px = stats_font();
    const wchar_t *glyphs[STAT_COUNT] = { GL_CPU, GL_MEMORY, GL_GPU, GL_DISK };
    float bh = roundf(px * 1.02f), by = cy - bh * 0.5f, iz = roundf(px * 1.05f);
    if (kind < STAT_COUNT) {
        int style = usage_style(kind);
        float measured = b.st.valid ? b.st.pct[kind] : -1.f;
        bool known = isfinite(measured) && measured >= 0.f;
        float v = known ? fminf(measured, 100.f) : 0.f;
        Rgba lc = metric_color(kind, known ? v : -1.f, text);
        Rgba number = metric_color(kind, -1.f, text);
        const wchar_t *label = stats_label(kind);
        int marker = stats_marker(kind);
        if (marker != 0) ui_draw_glyph(c, glyphs[kind], x + iz * 0.5f, cy, (int)iz, number);
        if (label && marker != 1)
            ui_draw_text(c, label, x + (marker == 2 ? iz + 3.f*s : 0.f), cy, stats_label_font(),
                         FW_SEMIBOLD, number, UI_LEFT, 0.f);
        x += stats_marker_width(kind);
        if (style & USAGE_BAR) {
            Rgba track = text;
            track.a *= 0.22f;
            canvas_rrect(c, x, by, 5.f * s, bh, 1.5f * s, track, track, 0.f);
            float fh = bh * v / 100.f;
            if (fh > 0.f) canvas_rrect(c, x, by + bh - fh, 5.f * s, fh, 1.5f * s, lc, lc, 0.f);
            x += 8.f * s;
        }
        if (!gpu_temp_on(kind) && (style & (USAGE_PCT | USAGE_METER))) {
            wchar_t t[8];
            stats_percent(kind, t);
            float tw = percent_width(t, style);
            if (style == USAGE_METER) {
                float mw = tw + 7.f * s;
                Rgba track = text, fill = lc;
                track.a *= 0.12f;
                fill.a *= 0.35f;
                canvas_rrect(c, x, by, mw, bh, 3.f * s, track, track, 0.f);
                if (v > 0.f) canvas_rrect(c, x, by, mw * v / 100.f, bh, 3.f * s, fill, fill, 0.f);
                ui_draw_text(c, t, x + mw * 0.5f, cy, text_px, FW_SEMIBOLD, number, UI_CENTER, 0.f);
                x += mw + s;
            } else {
                ui_draw_text(c, t, x + tw * 0.5f, cy, text_px, FW_SEMIBOLD, number, UI_CENTER, 0.f);
                x += tw + s;
            }
        }
        if (style & USAGE_AMOUNT) {
            wchar_t amount[24];
            metric_amount(kind, amount, ARRAYSIZE(amount));
            float w = amount_width(kind, amount);
            ui_draw_text(c, amount, x + w, cy, text_px, FW_SEMIBOLD, number, UI_RIGHT, w);
            x += w + 2.f * s;
        }
        if (style & USAGE_GRAPH) {
            stats_sparkline(c, x, by, 30.f * s, bh, b.st.hist[kind], b.st.valid ? b.st.nhist : 0, 100.f, lc, s);
            x += 30.f * s;
        }
        if (gpu_temp_on(kind)) {
            wchar_t t[16], percent[8];
            stats_percent(kind, percent);
            gpu_temperature(t);
            int rendered_size = text_px, rendered_weight = FW_SEMIBOLD;
            font_render_style(&rendered_size, &rendered_weight);
            if (cfg()->st_gpu) {
                float pw = gpu_percent_width(style);
                if (style & USAGE_METER) {
                    Rgba bg = text, fill = lc;
                    bg.a *= 0.16f; fill.a *= 0.40f;
                    float h = (float)rendered_size + s, y = cy - h*0.5f;
                    canvas_rrect(c, x, y, pw, h, 2.f*s, bg, bg, 0.f);
                    if (v > 0.f) canvas_rrect(c, x, y, pw*v/100.f, h, 2.f*s, fill, fill, 0.f);
                    ui_draw_text(c, percent, x + pw*0.5f, cy, text_px, FW_SEMIBOLD, number, UI_CENTER, 0.f);
                } else ui_draw_text(c, percent, x + pw * 0.5f, cy, text_px, FW_SEMIBOLD, number, UI_CENTER, 0.f);
                x += pw + 6.f*s;
            }
            if (!e->compact)
                ui_draw_text(c, t, x + temperature_width(t), cy, text_px, FW_SEMIBOLD, metric_color(5, -1.f, text), UI_RIGHT, 0.f);
        }
    } else if (kind == ST_NETWORK) {
        wchar_t l1[32], l2[32];
        network_label(false, l2);
        network_label(true, l1);
        float down_w = network_width(false, l2);
        Rgba cc = metric_color(4, -1.f, text);
        ui_draw_text(c, l2, x + down_w, cy, text_px, FW_SEMIBOLD, cc, UI_RIGHT, down_w);
        if (!e->compact)
            ui_draw_text(c, l1, x + down_w + 6.f*s + network_width(true, l1), cy, text_px, FW_SEMIBOLD, cc, UI_RIGHT, network_width(true, l1));

    }
}

static int order_key(ElKind kind)
{
    switch (kind) {
    case EL_INPUT: return 0;
    case EL_STATS: return 1;
    case EL_WEATHER: return 2;
    case EL_BATTERY: case EL_ACCESSORY: return 3;
    case EL_WIFI: return 4;
    case EL_VOLUME: return 5;
    case EL_SEARCH: return 6;
    case EL_CONTROL: return 7;
    case EL_DATE: case EL_DATE_SOLAR: return 8;
    case EL_CLOCK: return 9;
    case EL_TRAY_APP: case EL_TRAY_OVERFLOW: return 10;
    case EL_AI_USAGE: return 11;
    case EL_SHELF: return 12;
    case EL_CLIPBOARD: return 13;
    case EL_TIMER: return 14;
    default: return -1;
    }
}

static ElKind bar_group(ElKind kind)
{
    switch (kind) {
    case EL_DATE: case EL_DATE_SOLAR: case EL_CLOCK: return EL_CLOCK;
    case EL_BATTERY: case EL_ACCESSORY: case EL_WIFI: case EL_VOLUME: return EL_VOLUME;
    case EL_SEARCH: case EL_CONTROL: case EL_AI_USAGE: case EL_NOTICE: case EL_SHELF: case EL_CLIPBOARD: case EL_TIMER: return EL_CONTROL;
    case EL_SYSTEM: case EL_APPNAME: return EL_APPNAME;
    case EL_TRAY_OVERFLOW: return EL_TRAY_APP;
    case EL_WORKSPACE: case EL_WORKSPACE_ADD: return EL_WORKSPACE;
    default: return kind;
    }
}

static BarFamily bar_family(ElKind kind)
{
    switch (kind) {
    case EL_TRAY_APP: case EL_TRAY_OVERFLOW: return BAR_FAMILY_TRAY;
    case EL_STATS: return BAR_FAMILY_STATS;
    case EL_AI_USAGE: return BAR_FAMILY_AI;
    case EL_BATTERY: case EL_ACCESSORY: case EL_WIFI: case EL_VOLUME: return BAR_FAMILY_STATUS;
    case EL_SHELF: case EL_CLIPBOARD: case EL_TIMER: return BAR_FAMILY_TOOLS;
    case EL_SEARCH: case EL_CONTROL: case EL_NOTICE: return BAR_FAMILY_ICONS;
    default: return BAR_FAMILY_NONE;
    }
}

static void layout_status_items(float *right, float floor, float gap, const El *after)
{
    static const wchar_t *names[] = {
        L"input", L"stats", L"weather", L"battery", L"wifi", L"volume", L"search", L"control", L"date", L"clock", L"tray", L"ai", L"shelf", L"clipboard", L"timer"
    };
    int order[ARRAYSIZE(names)], count = 0;
    bool seen[ARRAYSIZE(names)] = {false};
    const wchar_t *p = cfg()->mb_order;
    while (*p) {
        while (*p == L' ' || *p == L'\t' || *p == L',') p++;
        const wchar_t *start = p;
        while (*p && *p != L',') p++;
        const wchar_t *end = p;
        while (end > start && (end[-1] == L' ' || end[-1] == L'\t')) end--;
        for (int j = 0; j < (int)ARRAYSIZE(names); j++)
            if (!seen[j] && (size_t)(end - start) == wcslen(names[j]) &&
                _wcsnicmp(start, names[j], (size_t)(end - start)) == 0) {
                seen[j] = true;
                order[count++] = j;
                break;
            }
    }
    if (!seen[10]) {
        memmove(order + 1, order, (size_t)count * sizeof *order);
        order[0] = 10;
        count++;
        seen[10] = true;
    }
    for (int j = 0; j < (int)ARRAYSIZE(names); j++)
        if (!seen[j]) order[count++] = j;
    float tray_extra = roundf(cfg()->mb_tray_gap * b.s);
    if (after) *right = after->x;
    El *ordered[MAX_EL];
    float gaps[MAX_EL], content = 0.f, spacing = 0.f;
    int n = 0;
    for (int j = count - 1; j >= 0; j--) {
        for (int i = 0; i < b.nel; i++) {
            El *e = &b.el[i];
            if (!e->right || bar_group(e->kind) == EL_CLOCK || order_key(e->kind) != order[j] ||
                (e->kind == EL_WEATHER && cfg()->mb_weather_position != BAR_POSITION_RIGHT)) continue;
            const El *previous = n ? ordered[n-1] : after;
            gaps[n] = previous ? menu_bar_item_gap(gap, bar_family(previous->kind), bar_family(e->kind),
                                                   previous->pad, e->pad, tray_extra, *right - floor) : 0.f;
            content += e->w;
            spacing += gaps[n];
            ordered[n++] = e;
        }
    }
    float scale = menu_bar_gap_scale(*right - floor, content, spacing);
    for (int i = 0; i < n; i++) {
        El *e = ordered[i];
        if (*right - e->w < floor && e->kind == EL_STATS &&
            (e->index == ST_NETWORK || (gpu_temp_on(e->index) && cfg()->st_gpu))) {
            e->compact = true;
            e->w = stats_width(e->index, true) + e->pad;
        }
        if (*right - e->w < floor) {
            mask_free(&e->mask);
            e->w = 0.f;
        } else {
            *right -= e->w + gaps[i] * scale;
            e->x = *right;
        }
    }
}

static MenuBarBands layout_pinned_status(float gap)
{
    El *group[4] = {NULL, NULL, NULL, NULL};
    El *media = NULL, *bell = NULL;
    int clock = cfg()->mb_clock_position, weather = cfg()->mb_weather_position;
    for (int i = 0; i < b.nel; i++) {
        El *e = &b.el[i];
        if (e->kind == EL_CLOCK) group[0] = e;
        else if (e->kind == EL_DATE_SOLAR) group[1] = e;
        else if (e->kind == EL_DATE) group[2] = e;
        else if (e->kind == EL_MEDIA) media = e;
        else if (e->kind == EL_NOTICE) bell = e;
        else if (e->kind == EL_WEATHER && weather != BAR_POSITION_RIGHT) group[3] = e;
    }
    int zones[] = {clock, clock, clock, weather};
    float widths[3] = {0.f, 0.f, 0.f}, total = 0.f;
    for (int i = 0; i < (int)ARRAYSIZE(group); i++) if (group[i]) {
        total += group[i]->w;
        widths[zones[i]] += group[i]->w;
    }
    if (bell) { total += bell->w; widths[BAR_POSITION_RIGHT] += bell->w; }
    const int overflow[] = {2, 3, 1, 0};
    float available = fmaxf(0.f, (float)b.win_w - 2.f * gap);
    for (int j = 0; j < (int)ARRAYSIZE(overflow) && total > available; j++) {
        int i = overflow[j];
        if (!group[i]) continue;
        total -= group[i]->w;
        widths[zones[i]] -= group[i]->w;
        mask_free(&group[i]->mask);
        group[i]->w = 0.f;
    }
    MenuBarBands bnd = menu_bar_bands((float)b.win_w, gap, widths[0], widths[1], widths[2]);
    if (media) {
        if (menu_bar_media_bands(&bnd, (float)b.win_w, gap, widths[BAR_POSITION_CENTER], media->w)) {
            media->x = ((float)b.win_w - media->w) * 0.5f;
            media->band = BAR_POSITION_CENTER;
        } else media->w = 0.f;
    }
    float x[3] = {bnd.start[0], bnd.start[1], bnd.start[2]};
    float clock_start = x[clock], clock_width = 0.f;
    for (int i = 0; i < (int)ARRAYSIZE(group); i++) {
        if (!group[i] || group[i]->w <= 0.f) continue;
        group[i]->x = x[zones[i]];
        group[i]->band = zones[i];
        x[zones[i]] += group[i]->w;
        if (i < 3) clock_width += group[i]->w;
    }
    if (bell) bell->x = x[BAR_POSITION_RIGHT];
    if (b.log_layout && clock_width > 0.f)
        trace("menubar clock group: position=%d start=%d width=%d", clock,
              (int)lroundf(clock_start), (int)lroundf(clock_width));
    return bnd;
}

static const El *lone_bell(const MenuBarBands *bands)
{
    for (int i = 0; i < b.nel; i++)
        if (b.el[i].kind == EL_NOTICE) return b.el[i].x <= bands->start[BAR_POSITION_RIGHT] ? &b.el[i] : NULL;
    return NULL;
}

static void layout_tray_tip(void)
{
    if (!b.tray_tip) return;
    RECT rect = {0};
    for (int i = 0; i < b.nel; i++) {
        const El *e = &b.el[i];
        if (e->kind == EL_TRAY_OVERFLOW && e->w > 0.f) {
            rect = (RECT){(LONG)ceilf(e->x), 0, (LONG)ceilf(e->x + e->w), b.win_h};
            break;
        }
    }
    if (EqualRect(&rect, &b.tray_tip_rect)) return;
    b.tray_tip_rect = rect;
    TOOLINFOW tool = {.cbSize = sizeof tool, .hwnd = b.hwnd, .uId = 1, .rect = rect};
    SendMessageW(b.tray_tip, TTM_POP, 0, 0);
    SendMessageW(b.tray_tip, TTM_NEWTOOLRECTW, 0, (LPARAM)&tool);
}

static struct { wchar_t path[MAX_PATH]; IconMips mips; } workspace_icons[16];
static int workspace_icon_next;

static const IconMips *workspace_icon(const wchar_t *path)
{
    for (int i = 0; i < (int)ARRAYSIZE(workspace_icons); i++)
        if (workspace_icons[i].mips.levels && !_wcsicmp(workspace_icons[i].path, path)) return &workspace_icons[i].mips;
    int slot = workspace_icon_next++ % ARRAYSIZE(workspace_icons);
    icon_free(&workspace_icons[slot].mips);
    wcscpy(workspace_icons[slot].path, path);
    return icon_load(path, 64, &workspace_icons[slot].mips) ? &workspace_icons[slot].mips : NULL;
}

static float workspace_icon_size(void) { return roundf(font_px() * 1.08f); }

static int workspace_app_count(int index)
{
    return index >= 0 && index < WORKSPACE_MAX && index < b.workspace_apps.count ? b.workspace_apps.apps[index] : 0;
}

static float workspace_icon_step(int count)
{
    float s = (float)win_dpi(NULL) / 96.f, z = workspace_icon_size(), roomy = z + roundf(3.f * s);
    if (count <= 4) return roomy;
    return (4.f * roomy - z) / (float)(count - 1);
}

static float workspace_cluster_width(int index)
{
    int n = workspace_app_count(index);
    if (n < 1) n = 1;
    return workspace_icon_size() + (float)(n - 1) * workspace_icon_step(n);
}

static void workspace_badge(const El *e, float h, float *cx, float *cy, float *r)
{
    float s = (float)win_dpi(NULL) / 96.f;
    *r = roundf(5.5f * s);
    *cx = e->x + (e->w + e->icon_w) * 0.5f + 1.f * s;
    *cy = h * 0.5f - workspace_icon_size() * 0.5f + 1.f * s;
}

static void draw_workspace(Canvas *c, const El *e, float h, Rgba ink, bool hot)
{
    float z = workspace_icon_size(), cy = h * 0.5f;
    bool current = e->index == b.workspace_current;
    float alpha = current ? 1.f : hot ? 0.75f : 0.42f;
    int n = workspace_app_count(e->index);
    float x = e->x + (e->w - e->icon_w) * 0.5f, step = workspace_icon_step(n);
    if (!n) {
        ink.a *= alpha;
        ui_draw_glyph(c, GL_DESKTOP, x + z * 0.5f, cy, (int)z, ink);
    }
    for (int i = 0; i < n; i++) {
        const IconMips *mips = workspace_icon(b.workspace_apps.exe[e->index][i]);
        const Image *icon = mips ? icon_pick(mips, z) : NULL;
        if (icon) canvas_image(c, icon, roundf(x + step * (float)i), roundf(cy - z * 0.5f), z, alpha, 1.f);
        else {
            Rgba dim = ink;
            dim.a *= alpha;
            ui_draw_glyph(c, GL_APPWINDOW, x + step * (float)i + z * 0.5f, cy, (int)z, dim);
        }
    }
    if (hot && b.workspace_count > 1) {
        float bx, by, r;
        workspace_badge(e, h, &bx, &by, &r);
        Rgba plate = {0.f, 0.f, 0.f, 0.62f}, white = {1.f, 1.f, 1.f, 0.95f};
        canvas_rrect(c, bx - r, by - r, 2.f * r, 2.f * r, r, plate, plate, 0.f);
        ui_draw_glyph_centered(c, GL_CLOSE, bx, by, (int)lroundf(r * 1.1f), white);
    }
}

static const wchar_t *media_title(void)
{
    return b.media.title[0] ? b.media.title : L"Now Playing";
}

static void tray_arrange(void);

static void rebuild(void)
{
    free_elements();
    float px = font_px();
    const wchar_t *icons = ui_icon_font();
    if (cfg()->mb_system) add(EL_SYSTEM, L"", false, 0, false);
    if (cfg()->mb_workspaces) {
        int first = workspace_first(b.workspace_count, b.workspace_current, WORKSPACE_BUTTONS);
        for (int i = first; i < b.workspace_count && i < first + WORKSPACE_BUTTONS; i++) {
            add(EL_WORKSPACE, L"", false, i, false);
        }
        if (!b.workspace_count || b.workspace_count > WORKSPACE_BUTTONS)
            add(EL_WORKSPACE, L"\x22EF", false, -1, false);
        add(EL_WORKSPACE_ADD, L"+", false, 0, false);
    }
    if (cfg()->mb_workspaces && cfg()->mb_app_icon && b.fg && !window_is_desktop(b.fg))
        add(EL_APPNAME, L"", false, 0, false);
    else if (cfg()->mb_app_name && b.app_name[0])
        add(EL_APPNAME, b.app_name, false, 0, false);

    HMENU menu = cfg()->mb_app_menus ? app_menu() : NULL;
    int n = menu ? GetMenuItemCount(menu) : 0;
    for (int i = 0; i < n && i < 16; i++) {
        wchar_t raw[96] = L"", clean[96];
        if (GetMenuStringW(menu, (UINT)i, raw, 96, MF_BYPOSITION) <= 0) continue;
        clean_menu_text(raw, clean, 96);
        if (clean[0]) add(EL_MENU, clean, false, i, false);
    }
    if (!menu && cfg()->mb_app_menus && b.fg && !window_is_desktop(b.fg)) {
        static const wchar_t *generic[4] = { L"File", L"Edit", L"View", L"Window" };
        AppMenus real;
        bool found = app_menus_read(b.fg, &real), window = false;
        for (int i = 0; found && i < real.count; i++) {
            window = window || !wcscmp(real.title[i], generic[3]);
            add(EL_MENU, real.title[i], false, REAL_MENU + i, false);
        }
        for (int i = found ? 3 : 0; i < 4 && !window; i++) add(EL_MENU, generic[i], false, -1 - i, false);
    }

    add(EL_NOTICE, GL_BELL, true, 0, true);
    if (cfg()->mb_shelf || shelf_count() > 0 || shelf_dragging()) add(EL_SHELF, GL_TRAY, true, 0, true);
    if (cfg()->mb_clipboard) add(EL_CLIPBOARD, L"\xF160", true, 0, true);
    wchar_t countdown[16];
    if (timer_panel_badge(countdown)) add(EL_TIMER, countdown, true, 0, false);
    else if (cfg()->mb_timer) add(EL_TIMER, GL_CLOCK, true, 0, true);
    if (b.clock[0]) add(EL_CLOCK, b.clock, true, 0, false);
    if (b.solar[0]) add(EL_DATE_SOLAR, b.solar, true, 0, false);
    if (b.date[0]) add(EL_DATE, b.date, true, 0, false);
    if (icons) {
        if (cfg()->mb_control) add(EL_CONTROL, L"", true, 0, false);
        if (cfg()->mb_search) add(EL_SEARCH, GL_SEARCH, true, 0, true);
        if (cfg()->mb_volume) add(EL_VOLUME, L"", true, 0, false);
        bool wired = b.net.kind == NET_ETHERNET || (b.net.kind == NET_NONE && b.net.has_ethernet);
        const wchar_t *ng = b.net.online ? (wired ? GL_ETHERNET : GL_WIFI) : wired ? GL_NET_OFF : GL_WIFI_OFF;
        if (cfg()->mb_wifi) add(EL_WIFI, ng, true, 0, true);
    }
    if (b.battery >= 0) {
        wchar_t t[16];
        swprintf(t, 16, L"%d%%", b.battery);
        add(EL_BATTERY, t, true, 0, false);
    }
    if (cfg()->mb_accessory_battery)
        for (int i = b.accessory_count-1; i >= 0; i--) {
            wchar_t percentage[12];
            swprintf(percentage, ARRAYSIZE(percentage), L"%d%%", b.accessories[i]);
            add(EL_ACCESSORY, percentage, true, i, false);
        }
    if (cfg()->weather) add(EL_WEATHER, b.weather[0] ? b.weather : L"", true, 0, false);
    if (cfg()->st_menubar) {
        if (cfg()->st_net) add(EL_STATS, L"", true, ST_NETWORK, false);
        if (cfg()->st_disk) add(EL_STATS, L"", true, STAT_DISK, false);
        if (cfg()->st_gpu || (cfg()->st_gpu_temp && stats_has_nv())) add(EL_STATS, L"", true, STAT_GPU, false);
        if (cfg()->st_ram) add(EL_STATS, L"", true, STAT_RAM, false);
        if (cfg()->st_cpu) add(EL_STATS, L"", true, STAT_CPU, false);
    }
    if (cfg()->mb_input) add(EL_INPUT, b.lang, true, 0, false);
    if (cfg()->mb_tray_apps) {
        tray_arrange();
        for (int i = b.tray_n - 1; i >= 0; i--)
            if (!b.tray_panel[i]) add(EL_TRAY_APP, L"", true, i, false);
        if (b.tray_hidden || b.fly_held) add(EL_TRAY_OVERFLOW, GL_DOWN, true, 0, true);
    }
    if (cfg()->mb_now_playing && (b.media_want || b.media_amount > 0.f))
        add(EL_MEDIA, L"", true, 0, false);
    if (cfg()->mb_ai_usage && b.ai.count) {
        int64_t now = ai_usage_now();
        for (int i = b.ai.count-1; i >= 0; i--)
            if (ai_usage_provider_visible(&b.ai.provider[i],
                                          i >= AI_BUILTIN_PROVIDERS || cfg()->mb_ai_providers[i], now))
                add(EL_AI_USAGE, L"", true, i, false);
    }

    float s = b.s, gap = bar_gap();
    for (int i = 0; i < b.nel; i++) {
        El *e = &b.el[i];
        e->pad = gap;
        if (e->kind == EL_MEDIA) {
            float title = ui_text_w(media_title(), bar_text_size(EL_MENU), FW_SEMIBOLD);
            e->w = fminf(60.f*s + title, fminf(216.f*s, b.win_w*0.24f));
            continue;
        }
        if (e->kind == EL_AI_USAGE) {
            wchar_t label[12];
            ai_usage_percent(ai_usage_remaining(&b.ai.provider[e->index], ai_usage_now()), label, ARRAYSIZE(label));
            e->w = 55.f*s + ui_text_w(label, ai_text_px(), FW_SEMIBOLD);
            continue;
        }
        if (e->kind == EL_SYSTEM) { e->w = roundf(px * 1.25f) + gap; continue; }
        if (status_control(e->kind) || (e->kind == EL_TIMER && e->glyph)) {
            e->w = menu_bar_control_width(status_icon_size(), gap, s);
            e->pad = e->w - status_icon_size();
            continue;
        }
        if (e->kind == EL_TRAY_APP) {
            e->w = tray_icon_size() + gap;
            continue;
        }
        if (e->kind == EL_APPNAME && !e->text[0]) { e->w = app_icon_size() + gap; continue; }
        if (e->kind == EL_WORKSPACE && e->index >= 0) {
            e->icon_w = workspace_cluster_width(e->index);
            e->w = e->icon_w + gap;
            continue;
        }
        if (e->kind == EL_STATS) {
            e->pad = menu_bar_metric_padding(gap, s);
            e->w = stats_width(e->index, false) + e->pad;
            continue;
        }
        if (e->text[0] && e->glyph)
            icon_mask((unsigned)e->text[0], (int)roundf(px * 1.2f), &e->mask);
        else if (e->text[0])
            text_mask(e->text, ui_font(), bar_text_size(e->kind), bar_text_weight(e->kind), &e->mask);
        e->w = (float)e->mask.w + gap;
        if (e->kind == EL_APPNAME && b.app_icon.levels) e->icon_w = app_icon_size() + 5.f * s;
        if (e->kind == EL_BATTERY) e->icon_w = roundf(px * 2.3f);
        if (e->kind == EL_ACCESSORY) e->icon_w = roundf(px * 1.5f);
        if (e->kind == EL_INPUT && b.country[0]) e->icon_w = roundf(px * 1.35f) + roundf(5.f * s);
        if (e->kind == EL_WEATHER) e->icon_w = roundf(px * 2.1f) + (e->text[0] ? 2.f * s : 0.f);
        e->w += e->icon_w;
        if ((e->kind == EL_DATE_SOLAR && b.clock[0]) ||
            (e->kind == EL_DATE && (b.clock[0] || b.solar[0]))) {
            e->leading = roundf(gap * 0.5f);
            e->w += e->leading;
        }
    }
    MenuBarBands bands = layout_pinned_status(gap);
    float x = bands.left_start, rx = bands.right_end;
    layout_status_items(&rx, bands.right_start, gap, lone_bell(&bands));
    float left_limit = fminf(bands.left_end, rx - gap);
    const El *previous = NULL;
    for (int i = 0; i < b.nel; i++) {
        El *e = &b.el[i];
        if (e->right) continue;
        if (x + e->w > left_limit) {
            mask_free(&e->mask);
            e->w = 0.f;
            continue;
        }
        if (previous)
            x += menu_bar_separation(gap, bar_group(previous->kind) != bar_group(e->kind), 0.f, left_limit - x - e->w);
        e->x = x;
        x += e->w;
        previous = e;
    }
    layout_tray_tip();
    if (b.log_layout) {
        static const char *names[] = { "system", "appname", "menu", "input", "weather", "battery", "wifi", "volume",
                                       "search", "control", "clock", "stats", "date", "persian-date", "tray-app", "tray-overflow",
                                       "workspace", "workspace-add", "now-playing", "ai-usage", "notifications", "accessory-battery", "shelf", "clipboard" };
        b.log_layout = false;
        trace("menubar layout begin");
        for (int i = 0; i < b.nel; i++)
            if (b.el[i].w > 0.f) {
                static const char *const stats_names[] = {
                    "stats-cpu", "stats-memory", "stats-gpu", "stats-disk", "stats"
                };
                int kind = (int)b.el[i].kind;
                const char *name = kind == EL_STATS ? stats_names[b.el[i].index]
                                   : kind >= 0 && kind < (int)ARRAYSIZE(names) ? names[kind] : "unknown";
                trace("menubar item %s %d %d", name, b.win_x + (int)(b.el[i].x + b.el[i].w * 0.5f),
                      b.win_y + b.win_h / 2);
            }
    }
    b.dirty = true;
}

void menubar_repaint(void)
{
    b.dirty = true;
    app_wake();
}

void menubar_timer_changed(void)
{
    if (!b.shown) return;
    if (app.fullscreen) {
        schedule_tick();
        return;
    }
    rebuild();
    menubar_repaint();
}

void menubar_usage_changed(void)
{
    if (!b.shown || !cfg()->st_menubar) return;
    stats_get(&b.st);
    uint64_t sig = b.st.valid ? 1u : 0u;
    if (b.st.valid) {
        for (int k = 0; k < STAT_COUNT; k++) {
            sig = sig * 31u + (uint64_t)(lroundf(b.st.pct[k]) + 1);
            if (cfg()->st_display[k] == 6) {
                sig = sig * 31u + (unsigned)b.st.nhist;
                for (int j = STAT_HISTORY - b.st.nhist; j < STAT_HISTORY; j++)
                    sig = sig * 31u + (uint64_t)(lroundf(b.st.hist[k][j]) + 1);
            }
        }
        sig = sig * 31u + b.st.ram_used / 107374182u;
        sig = sig * 31u + b.st.vram_used / 107374182u + (b.st.vram_total ? 1u : 0u);
        sig = sig * 31u + (b.st.disk_total - b.st.disk_free) / 107374182u;
        sig = sig * 31u + (uint64_t)(b.st.gpu_celsius + 1);
        if (cfg()->st_net) {
            sig = sig * 31u + (b.st.net_valid ? 1u : 0u);
            if (cfg()->st_net_mode == 1) {
                sig = sig * 31u + b.st.net_bytes_in / 107374182u;
                sig = sig * 31u + b.st.net_bytes_out / 107374182u;
            } else {
                sig = sig * 31u + (uint64_t)(b.st.net_down / 1000.0);
                sig = sig * 31u + (uint64_t)(b.st.net_up / 1000.0);
            }
        }
    }
    if (sig != b.st_sig) {
        b.st_sig = sig;
        for (int i = 0; i < b.nel; i++) {
            El *e = &b.el[i];
            if (e->kind == EL_STATS && e->w > 0.f &&
                fabsf(e->w - e->pad - stats_width(e->index, e->compact)) >= .5f) {
                rebuild();
                break;
            }
        }
        b.dirty = true;
        app_wake();
    }
}

void menubar_volume_changed(float volume, bool mute)
{
    float level = mute ? 0.f : fminf(1.f, fmaxf(0.f, volume));
    panel_volume_changed(volume, mute);
    if (!b.volume_ready || !b.shown || !cfg()->mb_volume) b.volume_drawn = level;
    bool first = !b.volume_ready;
    if (b.volume_ready && b.volume == level) return;
    b.volume_ready = true;
    b.volume = level;
    if (b.shown && cfg()->mb_volume) { b.dirty = true; app_wake(); }
    if (!first) volume_hud_show(level, mute);
}

static DWORD WINAPI workspace_scan(void *unused)
{
    (void)unused;
    AcquireSRWLockExclusive(&workspace_lock);
    HWND target = workspace_job.target;
    unsigned generation = workspace_job.generation;
    ReleaseSRWLockExclusive(&workspace_lock);

    WorkspaceSnapshot snapshot = {.current = -1};
    bool scanned = false;
    if (target) {
        HRESULT co = CoInitializeEx(NULL, COINIT_MULTITHREADED);
        if (SUCCEEDED(co)) {
            scanned = apps_workspace_snapshot(&snapshot);
            CoUninitialize();
        }
    }

    AcquireSRWLockExclusive(&workspace_lock);
    if (scanned && workspace_job.target == target && workspace_job.generation == generation) {
        workspace_job.snapshot = snapshot;
        PostMessageW(target, WM_APP_WORKSPACE, generation, 0);
    }
    workspace_job.busy = false;
    ReleaseSRWLockExclusive(&workspace_lock);
    return 0;
}

static void workspace_request(HWND target, bool foreground)
{
    ULONGLONG now = GetTickCount64();
    AcquireSRWLockExclusive(&workspace_lock);
    if (workspace_job.target != target) {
        workspace_job.target = target;
        workspace_job.generation++;
        workspace_job.requested = 0;
    }
    if (target && !workspace_job.busy &&
        (!workspace_job.requested || now - workspace_job.requested >= (b.workspace_move_deadline ? 95u : foreground ? 1000u : 4000u))) {
        workspace_job.requested = now;
        workspace_job.busy = QueueUserWorkItem(workspace_scan, NULL, WT_EXECUTEDEFAULT) != FALSE;
    }
    ReleaseSRWLockExclusive(&workspace_lock);
}

static bool workspace_apply(const WorkspaceSnapshot *snapshot)
{
    bool changed = b.workspace_count != snapshot->count || b.workspace_current != snapshot->current ||
                   memcmp(&b.workspace_apps, snapshot, sizeof *snapshot) != 0;
    b.workspace_count = snapshot->count;
    b.workspace_current = snapshot->current;
    b.workspace_apps = *snapshot;
    return changed;
}

static bool refresh_accessories(void)
{
    int levels[3] = {0}, n = 0;
    unsigned classes[3] = {0};
    if (cfg()->mb_accessory_battery && radio_state(RADIO_BLUETOOTH) == 1) {
        bt_battery_request();
        BtDevice devices[BT_DEVICE_LIMIT];
        int count = bt_devices(devices, ARRAYSIZE(devices));
        for (int i = 0; i < count && n < (int)ARRAYSIZE(levels); i++) {
            if (!devices[i].connected || devices[i].battery < 0) continue;
            levels[n] = devices[i].battery;
            classes[n++] = devices[i].cls;
        }
    }
    if (n == b.accessory_count && !memcmp(levels, b.accessories, sizeof levels) &&
        !memcmp(classes, b.accessory_class, sizeof classes)) return false;
    b.accessory_count = n;
    memcpy(b.accessories, levels, sizeof levels);
    memcpy(b.accessory_class, classes, sizeof classes);
    return true;
}

static void weather_check(bool force);

static void weather_recover(bool back_online)
{
    Weather w;
    weather_get(&w);
    if (w.loading) return;
    if (!w.error[0]) {
        b.wx_retry = 0;
        return;
    }
    if (back_online) weather_check(true);
    else if (!b.wx_retry_armed) {
        b.wx_retry = b.wx_retry ? (b.wx_retry < WEATHER_EVERY / 2 ? b.wx_retry * 2 : WEATHER_EVERY) : 10000;
        b.wx_retry_armed = SetTimer(b.hwnd, TIMER_WEATHER, b.wx_retry, NULL) != 0;
    }
}

static void refresh_facts(bool force)
{
    wchar_t clock[96], date[96], solar[96], lang[96], wx[24];
    Battery bat;
    int code;
    bool day;
    read_clock(clock, date, solar, 96);
    wchar_t country[4];
    read_lang(lang, ARRAYSIZE(lang), country);
    battery_read(&bat);
    bool accessories_changed = refresh_accessories();
    int pct = cfg()->mb_battery && bat.present && !bat.ups ? bat.percent : -1;
    NetState net = b.net;
    ULONGLONG now = GetTickCount64();
    if (force || now - b.device_poll >= 5000) {
        b.device_poll = now;
        if (cfg()->mb_volume) {
            audio_watch(b.hwnd, WM_APP_VOLUME);
            float v;
            bool mute;
            if (audio_get(&v, &mute)) menubar_volume_changed(v, mute);
        }
        if (cfg()->mb_wifi || cfg()->weather) net_read(&net);
    }
    bool net_changed = net.kind != b.net.kind || net.has_ethernet != b.net.has_ethernet || net.connected != b.net.connected ||
                       net.online != b.net.online;
    bool back_online = net.online && !b.net.online;
    b.net = net;
    weather_recover(back_online);
    menubar_usage_changed();
    read_weather(wx, 24, &code, &day);
    workspace_request(b.shown && cfg()->mb_workspaces && !app.fullscreen ? b.hwnd : NULL, false);
    if (force || wcscmp(clock, b.clock) || wcscmp(date, b.date) || wcscmp(solar, b.solar) || wcscmp(lang, b.lang) || wcscmp(country, b.country) || pct != b.battery || bat.charging != b.charging ||
        wcscmp(wx, b.weather) || code != b.weather_code || day != b.weather_day || net_changed || accessories_changed) {
        wcscpy(b.clock, clock);
        wcscpy(b.date, date);
        wcscpy(b.solar, solar);
        wcscpy(b.lang, lang);
        wcscpy(b.country, country);
        wcscpy(b.weather, wx);
        b.weather_code = code;
        b.weather_day = day;
        b.battery = pct;
        b.charging = bat.charging;
        rebuild();
        app_wake();
    }
}

static void schedule_tick(void)
{
    if (app.fullscreen) {
        unsigned due = timer_panel_due_ms();
        if (due) SetTimer(b.hwnd, TIMER_TICK, due, NULL);
        return;
    }
    SYSTEMTIME st;
    GetLocalTime(&st);
    SetTimer(b.hwnd, TIMER_TICK, 1000u - st.wMilliseconds + 5u, NULL);
}

static void weather_check(bool force)
{
    if (!cfg()->weather || !config_has_place(cfg())) return;
    bool moved = cfg()->weather_lat != b.wx_lat || cfg()->weather_lon != b.wx_lon || cfg()->weather_units != b.wx_units;
    if (!force && !moved) return;
    b.wx_lat = cfg()->weather_lat;
    b.wx_lon = cfg()->weather_lon;
    b.wx_units = cfg()->weather_units;
    weather_refresh(b.wx_lat, b.wx_lon, b.wx_units == 1);
    b.wx_retry_armed = false;
    SetTimer(b.hwnd, TIMER_WEATHER, WEATHER_EVERY, NULL);
}


static bool captured_style(int style)
{
    return style == STYLE_GLASS || style == STYLE_FROSTED;
}

static RECT bar_bounds(void)
{
    return (RECT){b.win_x, b.win_y, b.win_x + b.win_w, b.win_y + b.win_h};
}

static bool bar_has_glass(void)
{
    RECT rc = bar_bounds();
    return b.glass.clean && b.glass.src.px && EqualRect(&rc, &b.glass.rc);
}

static bool band_dark(bool captured, float left, float right)
{
    if (!app.transparency) return app.dark;
    if (cfg()->mb_contrast) return cfg()->mb_contrast == 1;
    if (!captured || cfg()->theme != THEME_AUTO) return app.dark;
    const Image *im = &b.glass.src;
    float sx = glass_texel_scale(im->w, b.win_w), sum = 0.f;
    for (int y = 1; y <= 3; y++) {
        const uint32_t *row = im->px + (size_t)(y * im->h / 4) * (size_t)im->w;
        for (int x = 0; x < 8; x++) {
            float at = left + (right - left) * ((float)x + 0.5f) / 8.f;
            uint32_t px = row[(int)clampf(at * sx, 0.f, (float)(im->w - 1))];
            sum += appearance_luma((float)((px >> 16) & 255u), (float)((px >> 8) & 255u),
                                   (float)(px & 255u));
        }
    }
    return sum < 24.f * 126.f;
}

static void draw_glass_surface(Canvas *c, int style, bool dark, float x, float y, float w, float h, float r)
{
    float s = b.s;
    if (bar_has_glass()) {
        GlassParams p = appearance_glass(SURFACE_MENUBAR, style, dark, s, cfg()->tint,
                                         cfg()->refraction, cfg()->highlight);
        glass_rrect(c, &b.glass, b.win_x, b.win_y, x, y, w, h, r, &p);
    } else {
        float tint = appearance_fraction(cfg()->tint);
        Rgba fill = dark ? (Rgba){0.075f, 0.085f, 0.115f, 0.73f + tint * 0.27f}
                         : (Rgba){0.96f, 0.98f, 1.f, 0.72f + tint * 0.28f};
        Rgba edge = {1.f, 1.f, 1.f, appearance_fraction(cfg()->highlight) * 0.45f};
        canvas_rrect(c, x, y, w, h, r, fill, edge, s);
    }
}

static float island_inset(void) { return roundf(2.f * b.s); }

static void draw_glass_bands(Canvas *c, int style, bool dark[3])
{
    if (cfg()->mb_shape) {
        float bleed = 4.f * b.s;
        bool whole = band_dark(bar_has_glass(), 0.f, (float)b.win_w);
        dark[0] = dark[1] = dark[2] = whole;
        draw_glass_surface(c, style, whole, -bleed, -bleed, (float)b.win_w + 2.f * bleed,
                           (float)b.win_h + bleed, 0.f);
        return;
    }
    float left[3] = {(float)b.win_w, (float)b.win_w, (float)b.win_w};
    float right[3] = {0};
    for (int i = 0; i < b.nel; i++) {
        const El *e = &b.el[i];
        if (e->w <= 0.f) continue;
        left[e->band] = fminf(left[e->band], e->x);
        right[e->band] = fmaxf(right[e->band], e->x + e->w);
    }
    float s = b.s, y = island_inset(), h = (float)b.win_h - 2.f * y;
    float pad = fminf(4.f * s, bar_gap() * 0.34f);
    bool captured = bar_has_glass();
    for (int i = 0; i < 3; i++) {
        if (right[i] <= left[i]) continue;
        float x = left[i] - pad, w = right[i] - x + pad, r = h * 0.5f;
        dark[i] = band_dark(captured, left[i], right[i]);
        canvas_rrect_shadow(c, x, y, w, h, r, 3.f * s, s, 0.22f);
        draw_glass_surface(c, style, dark[i], x, y, w, h, r);
    }
}

static void draw_battery(Canvas *c, float x, float y, float h, Rgba col)
{
    float s = b.s, w = roundf(font_px() * 1.7f);
    float bh = roundf(h * 0.40f), by = y + (h - bh) * 0.5f;
    Rgba none = { 0, 0, 0, 0 }, dim = col;
    dim.a *= 0.45f;
    canvas_rrect(c, x, by, w, bh, 3.f * s, none, dim, fmaxf(1.f, s));
    canvas_rrect(c, x + w + 1.f * s, by + bh * 0.32f, 1.6f * s, bh * 0.36f, 0.8f * s, dim, dim, 0.f);
    float fw = (w - 4.f * s) * (float)b.battery / 100.f;
    Rgba fill = b.battery <= 15 && !b.charging ? bar_alert : col;
    if (b.charging) fill = (Rgba){ 0.20f, 0.78f, 0.35f, 1.f };
    if (fw > 0.5f) canvas_rrect(c, x + 2.f * s, by + 2.f * s, fw, bh - 4.f * s, 1.6f * s, fill, fill, 0.f);
}

static void draw_control_icon(Canvas *c, float cx, float cy, Rgba col)
{
    float s = b.s, w = roundf(status_icon_size() * 0.95f), h = roundf(w * 0.36f), sw = fmaxf(1.f, 1.3f * s);
    Rgba none = { 0, 0, 0, 0 };
    float x = cx - w * 0.5f;
    float y1 = cy - h - 1.f * s, y2 = cy + 1.f * s;
    canvas_rrect(c, x, y1, w, h, h * 0.5f, none, col, sw);
    canvas_rrect(c, x + 1.5f * s, y1 + 1.5f * s, h - 3.f * s, h - 3.f * s, (h - 3.f * s) * 0.5f, col, col, 0.f);
    canvas_rrect(c, x, y2, w, h, h * 0.5f, none, col, sw);
    canvas_rrect(c, x + w - h + 1.5f * s, y2 + 1.5f * s, h - 3.f * s, h - 3.f * s, (h - 3.f * s) * 0.5f, col, col, 0.f);
}

static UINT draw_media_title(Canvas *c, float left, float right, float cy, Rgba color)
{
    if (right <= left) return 0;
    const wchar_t *title = media_title();
    int px = bar_text_size(EL_MENU);
    const Mask *mask = ui_text(title, px, FW_SEMIBOLD, false);
    if (!mask) return 0;
    float over = (float)mask->w - (right-left);
    if (over <= 0.f || popup_anim_seconds() <= 0.f) {
        ui_draw_text(c, title, left, cy, px, FW_SEMIBOLD, color, UI_LEFT, right-left);
        return 0;
    }
    const float ramp = 0.18f;
    double hold = 1100.0, travel = over*1000.0/(32.0*b.s*(1.0-ramp));
    double phase = fmod(title_clock_ms()-b.media_title_since, 2.0*(hold+travel));
    float shift = 0.f, delay = 0.f;
    if (phase < hold) delay = (float)(hold-phase);
    else if (phase < hold+travel) shift = over*motion_glide((float)((phase-hold)/travel), ramp);
    else if (phase < 2.0*hold+travel) { shift = over; delay = (float)(2.0*hold+travel-phase); }
    else shift = over*(1.f-motion_glide((float)((phase-2.0*hold-travel)/travel), ramp));
    if (text_reads_rtl(title)) shift = over-shift;
    float fade = 10.f*b.s;
    canvas_mask_hclip(c, mask, left-shift, (int)lroundf(cy-mask->h*.5f), (int)ceilf(left), (int)floorf(right),
                      fminf(fade, shift), fminf(fade, over-shift), color);
    if (!b.media_want) return 0;
    b.media_title_moving = delay <= 0.f;
    return (UINT)ceilf(delay);
}

static void remember_title(Canvas *c, float left, float right, float cy, Rgba ink)
{
    RECT box = { (LONG)fmaxf(0.f, ceilf(left)), 0, (LONG)fminf(floorf(right), (float)c->w), c->h };
    b.title.box = (RECT){0};
    int w = box.right - box.left, h = box.bottom;
    if (w <= 0 || h <= 0) return;
    if (b.title.under.w != w || b.title.under.h != h) {
        image_free(&b.title.under);
        if (!image_alloc(&b.title.under, w, h)) return;
    }
    GdiFlush();
    for (int y = 0; y < h; y++)
        memcpy(b.title.under.px + (size_t)y * (size_t)w, c->px + (size_t)y * (size_t)c->w + box.left,
               (size_t)w * sizeof *c->px);
    b.title.box = box;
    b.title.left = left;
    b.title.right = right;
    b.title.cy = cy;
    b.title.ink = ink;
}

static void schedule_title(UINT delay)
{
    if (delay && !b.media_title_timer)
        b.media_title_timer = SetTimer(b.hwnd, TIMER_MEDIA_TITLE, delay, NULL) != 0;
    else if (!delay && b.media_title_timer) {
        KillTimer(b.hwnd, TIMER_MEDIA_TITLE);
        b.media_title_timer = false;
    }
}

static bool render_title(void)
{
    Canvas *c = &b.cv;
    const Image *under = &b.title.under;
    const RECT *box = &b.title.box;
    if (!c->px || IsRectEmpty(box) || box->right > c->w || box->bottom != c->h) return false;
    GdiFlush();
    for (int y = 0; y < under->h; y++)
        memcpy(c->px + (size_t)y * (size_t)c->w + box->left, under->px + (size_t)y * (size_t)under->w,
               (size_t)under->w * sizeof *c->px);
    b.media_title_moving = false;
    UINT delay = draw_media_title(c, b.title.left, b.title.right, b.title.cy, b.title.ink);
    app_frame_submission(b.hwnd, canvas_present_rect(c, b.hwnd, b.win_x, b.y_now, 255, box));
    schedule_title(delay);
    return true;
}

static float media_close_x(const El *e)
{
    return e->x + e->w - 14.f*b.s - e->w*.12f*(1.f-clampf(b.media_amount, 0.f, 1.f));
}

static void dismiss_media(void)
{
    if (!b.media_want) return;
    b.media_dismissed = b.media.track;
    b.media_want = false;
    b.dirty = true;
    trace("media: dismissed current item from menu bar");
    app_wake();
}

static void draw_tray_icon(Canvas *c, TrayMirrorEntry *item, float cx, float cy, float px, float s, bool light_text, Rgba text)
{
    if (item->has_pixels && item->size >= 2) {
        bool low_contrast = light_text ? item->lightness < 55 : item->lightness > 200;
        if (low_contrast) {
            Rgba plate = light_text ? (Rgba){1.f, 1.f, 1.f, 0.32f}
                                    : (Rgba){0.f, 0.f, 0.f, 0.29f};
            float pad = 1.5f*s, size = px + 2.f*pad;
            canvas_rrect(c, cx - size*0.5f, cy - size*0.5f, size, size, 4.f*s, plate, plate, 0.f);
        }
        Image icon = {item->size, item->size, item->px};
        if (px >= (float)item->size && px < (float)item->size * 1.25f) px = (float)item->size;
        canvas_image(c, &icon, roundf(cx - px * 0.5f), roundf(cy - px * 0.5f), px, 1.f, 1.f);
    } else ui_draw_glyph(c, GL_APPWINDOW, cx, cy, (int)px, text);
}

static uint64_t element_key(const El *e)
{
    uint64_t own = e->kind == EL_TRAY_APP ? b.tray[e->index].id : (uint32_t)e->index;
    return ((uint64_t)e->kind << 56) | (own & UINT64_C(0x00ffffffffffffff));
}

static float slide_of(uint64_t key)
{
    for (int i = 0; i < b.nslide; i++)
        if (b.slide[i].key == key) return b.slide[i].offset;
    return 0.f;
}

static void slide_apply(float sign)
{
    if (!b.nslide) return;
    for (int i = 0; i < b.nel; i++) b.el[i].x += sign * slide_of(element_key(&b.el[i]));
}

static RECT item_rect(const El *e);

static TrayMirrorEntry *tray_item(uint64_t id)
{
    for (int i = 0; i < b.tray_n; i++)
        if (b.tray[i].id == id) return &b.tray[i];
    return NULL;
}

static int tray_element(ElKind kind, int index);
static void reflow(void);

static void chevron_sync(void)
{
    if (b.tray_n && (tray_element(EL_TRAY_OVERFLOW, 0) >= 0) != (b.tray_hidden || b.fly_held)) reflow();
}

static void fly_end(void)
{
    if (!b.fly_active) return;
    b.fly_active = b.fly_held = false;
    b.fly_id = 0;
    ShowWindow(b.fly_hwnd, SW_HIDE);
    b.dirty = true;
    chevron_sync();
    app_wake();
}

static void fly_present(void)
{
    TrayMirrorEntry *item = tray_item(b.fly_id);
    float s = b.s, tile = b.fly_size + 12.f*s, margin = 14.f*s;
    int side = (int)ceilf(tile + 2.f*margin);
    if (!item || !canvas_resize(&b.fly_cv, side, side)) { fly_end(); return; }
    Canvas *c = &b.fly_cv;
    UiTheme theme;
    ui_theme(&theme, app.dark);
    canvas_clear(c);
    canvas_rrect_shadow(c, margin, margin, tile, tile, UI_RADIUS_CONTROL*s, 9.f*s, 3.f*s, 0.4f);
    Rgba fill = app.dark ? (Rgba){0.22f, 0.22f, 0.24f, 0.95f} : (Rgba){0.99f, 0.99f, 1.f, 0.96f};
    canvas_rrect(c, margin, margin, tile, tile, UI_RADIUS_CONTROL*s, fill, theme.sep, 1.f*s);
    draw_tray_icon(c, item, side*0.5f, side*0.5f, b.fly_size, s, app.dark, theme.text);
    canvas_present_alpha(c, b.fly_hwnd, (int)lroundf(b.fly_x - side*0.5f), (int)lroundf(b.fly_y - side*0.5f), 255);
}

static void fly_begin(uint64_t id, float x, float y)
{
    if (!b.fly_hwnd && !(b.fly_hwnd = win_overlay(L"DockTrayFly"))) return;
    b.fly_active = b.fly_held = true;
    b.fly_id = id;
    b.fly_x = x;
    b.fly_y = y;
    b.fly_vx = b.fly_vy = b.fly_vs = 0.f;
    b.fly_size = tray_icon_size();
    b.fly_to_size = b.fly_size * 1.35f;
    chevron_sync();
    fly_present();
    SetWindowPos(b.fly_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    b.dirty = true;
    app_wake();
}

static void fly_follow(float x, float y)
{
    b.fly_x = x;
    b.fly_y = y;
    fly_present();
}

static void fly_release(float x, float y, float size)
{
    if (!b.fly_active) return;
    b.fly_held = false;
    b.fly_to_x = x;
    b.fly_to_y = y;
    b.fly_to_size = size;
    chevron_sync();
    if (popup_slide_seconds() <= 0.f) fly_end();
    else app_wake();
}

static bool fly_moving(void)
{
    return b.fly_active && (!b.fly_held || b.fly_size != b.fly_to_size);
}

static void fly_step(float dt)
{
    bool moving = motion_spring(&b.fly_size, &b.fly_vs, b.fly_to_size, dt, 24.f, 0.75f, 0.25f);
    if (!b.fly_held) {
        moving |= motion_spring(&b.fly_x, &b.fly_vx, b.fly_to_x, dt, 17.f, 0.8f, 0.5f);
        moving |= motion_spring(&b.fly_y, &b.fly_vy, b.fly_to_y, dt, 17.f, 0.8f, 0.5f);
        if (!moving) { fly_end(); return; }
    }
    fly_present();
}

static void slide_step(float dt)
{
    for (int i = b.nslide - 1; i >= 0; i--)
        if (!motion_spring(&b.slide[i].offset, &b.slide[i].velocity, 0.f, dt, 18.f, 0.85f, 0.4f))
            b.slide[i] = b.slide[--b.nslide];
    b.dirty = true;
}

static void reflow(void)
{
    struct { uint64_t key; float x; } old[MAX_EL];
    int count = 0;
    for (int i = 0; i < b.nel; i++)
        if (b.el[i].w > 0.f) {
            old[count].key = element_key(&b.el[i]);
            old[count++].x = b.el[i].x + slide_of(element_key(&b.el[i]));
        }
    rebuild();
    b.nslide = 0;
    if (popup_slide_seconds() > 0.f)
        for (int i = 0; i < b.nel; i++) {
            if (b.el[i].w <= 0.f) continue;
            uint64_t key = element_key(&b.el[i]);
            for (int j = 0; j < count; j++) {
                if (old[j].key != key || fabsf(old[j].x - b.el[i].x) < 0.5f) continue;
                b.slide[b.nslide].key = key;
                b.slide[b.nslide].velocity = 0.f;
                b.slide[b.nslide++].offset = old[j].x - b.el[i].x;
                break;
            }
        }
    app_wake();
}

static void pill_step(float dt)
{
    b.pill_moving = false;
    if (b.open < 0 || b.open >= b.nel) { b.pill_on = false; return; }
    const El *e = &b.el[b.open];
    if (!b.pill_on || popup_slide_seconds() <= 0.f) {
        b.dirty |= b.pill_x != e->x || b.pill_w != e->w;
        b.pill_x = e->x;
        b.pill_w = e->w;
        b.pill_vx = b.pill_vw = 0.f;
        b.pill_on = true;
        return;
    }
    if (b.pill_x == e->x && b.pill_w == e->w) return;
    b.pill_moving = motion_spring(&b.pill_x, &b.pill_vx, e->x, dt, 26.f, 1.f, 0.3f);
    b.pill_moving |= motion_spring(&b.pill_w, &b.pill_vw, e->w, dt, 26.f, 1.f, 0.3f);
    b.dirty = true;
}

static void system_icon_step(float dt)
{
    if (popup_slide_seconds() <= 0.f) {
        b.system_click = 1.f;
        b.system_open = system_icon_target();
    } else {
        b.system_click = fminf(1.f, b.system_click + dt / 0.48f);
        motion_spring(&b.system_open, &b.system_velocity, system_icon_target(), dt, 20.f, 0.5f, 0.01f);
    }
    b.dirty = true;
}

static Rgba bar_highlight(bool light_text)
{
    return light_text ? (Rgba){1.f, 1.f, 1.f, 0.14f} : (Rgba){0.055f, 0.065f, 0.09f, 0.09f};
}

static float arc_pulse(float progress)
{
    return sinf(3.14159265f * clampf(progress, 0.f, 1.f));
}

static const Image *apple_artwork(int px, Rgba ink)
{
    static Image art;
    static Rgba drawn;
    static int size;
    if (art.px && size == px && !memcmp(&drawn, &ink, sizeof ink)) return &art;
    const Mask *shape = ui_text(GL_APPLE, px * 2, FW_NORMAL, true);
    if (!shape) return NULL;
    int side = shape->w > shape->h ? shape->w : shape->h;
    image_free(&art);
    if (!image_alloc(&art, side, side)) return NULL;
    memset(art.px, 0, (size_t)side * (size_t)side * 4u);
    int left = (side - shape->w) / 2, top = (side - shape->h) / 2;
    for (int y = 0; y < shape->h; y++)
        for (int x = 0; x < shape->w; x++) {
            float a = ink.a * (float)shape->a[y * shape->w + x];
            art.px[(size_t)(y + top) * (size_t)side + (size_t)(x + left)] =
                (uint32_t)lroundf(a) << 24 | (uint32_t)lroundf(a * ink.r) << 16 |
                (uint32_t)lroundf(a * ink.g) << 8 | (uint32_t)lroundf(a * ink.b);
        }
    size = px;
    drawn = ink;
    return &art;
}

static void draw_system_icon(Canvas *c, float cx, float cy, Rgba ink)
{
    const Rgba none = {0};
    float s = b.s, r = roundf(font_px() * 0.48f), click = b.system_click, open = b.system_open;
    float left = 1.f - click, swept = 1.f - left * left * left;
    if (click < 1.f) {
        Rgba wave = ink;
        wave.a *= 0.45f * left * left;
        float reach = r * (1.f + 0.95f * swept);
        canvas_rrect(c, cx - reach, cy - reach, 2.f * reach, 2.f * reach, reach, none, wave, fmaxf(1.f, 1.2f * s));
    }
    if (cfg()->mb_system_icon == SYSTEM_ICON_WINDOWS) {
        float gap = fmaxf(1.f, s) * (1.f + 0.6f * open), pane = r - 0.5f * fmaxf(1.f, s);
        for (int i = 0; i < 4; i++) {
            static const int turn[4][2] = { {-1, -1}, {1, -1}, {1, 1}, {-1, 1} };
            float side = pane * (1.f - 0.42f * arc_pulse(click * 1.75f - 0.25f * (float)i));
            float away = (gap + pane) * 0.5f;
            canvas_rrect(c, cx + (float)turn[i][0] * away - side * 0.5f, cy + (float)turn[i][1] * away - side * 0.5f,
                         side, side, 0.8f * s, ink, ink, 0.f);
        }
        return;
    }
    if (cfg()->mb_system_icon == SYSTEM_ICON_APPLE) {
        const Image *art = apple_artwork((int)lroundf(font_px() * 1.2f), ink);
        if (!art) return;
        float size = (float)art->w * 0.5f * (1.f + 0.08f * open - 0.16f * arc_pulse(click * 2.f));
        canvas_image(c, art, cx - size * 0.5f, cy - size * 0.5f - 2.f * s * arc_pulse(click * 2.f - 1.f), size, 1.f, 1.f);
        return;
    }
    float stroke = fmaxf(1.4f, 1.7f * s), ring = r * (1.f + 0.05f * open), dot = r * (0.42f + 0.18f * open);
    if (click < 1.f) {
        Rgba track = ink;
        track.a *= 0.25f;
        canvas_ring(c, cx, cy, ring - stroke * 0.5f, stroke, swept, track, ink);
    } else canvas_rrect(c, cx - ring, cy - ring, 2.f * ring, 2.f * ring, ring, none, ink, stroke);
    canvas_rrect(c, cx - dot, cy - dot, 2.f * dot, 2.f * dot, dot, ink, ink, 0.f);
}

static void render_backdrop(Canvas *c, int st, bool dark)
{
    size_t bytes = (size_t)c->w * (size_t)c->h * 4u;
    if (b.moving_only && b.bands.px && b.bands.w == c->w && b.bands.h == c->h) {
        GdiFlush();
        memcpy(c->px, b.bands.px, bytes);
        return;
    }
    canvas_clear(c);
    float W = (float)b.win_w, H = (float)b.win_h;
    b.bands_dark[0] = b.bands_dark[1] = b.bands_dark[2] = dark;
    if (st == STYLE_CLEAR) {
        canvas_fill_rect(c, 0, 0, W, H, (Rgba){0.f, 0.f, 0.f, 1.f / 255.f});
    } else if (captured_style(st)) {
        draw_glass_bands(c, st, b.bands_dark);
    } else if (st == STYLE_SOLID) {
        float alpha = app.transparency ? 0.96f : 1.f;
        canvas_fill_rect(c, 0, 0, W, H, app.dark ? (Rgba){ 0.11f, 0.11f, 0.12f, alpha } : (Rgba){ 0.97f, 0.97f, 0.97f, alpha });
    } else {
        float tint = 0.10f + cfg()->tint / 100.f * 0.5f;
        canvas_fill_rect(c, 0, 0, W, H, app.dark ? (Rgba){ 0.10f, 0.10f, 0.11f, tint } : (Rgba){ 1.f, 1.f, 1.f, tint });
    }
    if (b.bands.w != c->w || b.bands.h != c->h) {
        image_free(&b.bands);
        if (!image_alloc(&b.bands, c->w, c->h)) return;
    }
    GdiFlush();
    memcpy(b.bands.px, c->px, bytes);
}

static void render(void)
{
    Canvas *c = &b.cv;
    if (!c->px || !b.shown) return;
    slide_apply(1.f);
    float s = b.s, H = (float)b.win_h;
    UINT media_delay = 0;
    b.media_title_moving = false;
    b.title.box = (RECT){0};
    int st = app_surface_style(cfg()->mb_style);
    bool grouped = captured_style(st);
    render_backdrop(c, st, band_dark(false, 0.f, 0.f));
    const bool *bands_dark = b.bands_dark;

    float pill_h = H - (grouped ? 8.f : 6.f) * s;
    float padding = bar_gap() * 0.5f;
    if (b.pill_on && b.open >= 0 && b.open < b.nel && b.pill_w > 4.f * s) {
        Rgba col = bar_highlight(bands_dark[b.el[b.open].band]);
        col.a *= 1.6f;
        canvas_rrect(c, b.pill_x + 2.f * s, (H - pill_h) * 0.5f, b.pill_w - 4.f * s, pill_h,
                     pill_h * 0.5f, col, col, 0.f);
    }
    for (int i = 0; i < b.nel; i++) {
        El *e = &b.el[i];
        if (e->w <= 0.f) continue;
        bool light_text = bands_dark[e->band];
        Rgba text = light_text ? (Rgba){1.f, 1.f, 1.f, 0.98f} : (Rgba){0.055f, 0.065f, 0.09f, 0.96f};
        bool current_workspace = e->kind == EL_WORKSPACE && e->index >= 0 && e->index == b.workspace_current;
        if (((i == b.hot && i != b.open) || current_workspace) && e->w > 4.f * s) {
            Rgba col = bar_highlight(light_text);
            if (current_workspace) col.a *= 2.6f;
            canvas_rrect(c, e->x + 2.f * s, (H - pill_h) * 0.5f, e->w - 4.f * s, pill_h,
                         pill_h * 0.5f, col, col, 0.f);
        }
        float cy = H * 0.5f;
        if (e->kind == EL_AI_USAGE) {
            const AiUsageProvider *provider = &b.ai.provider[e->index];
            double remaining = ai_usage_remaining(provider, ai_usage_now());
            wchar_t label[12];
            ai_usage_percent(remaining, label, ARRAYSIZE(label));
            Rgba tint = e->index == 1 ? (Rgba){.88f,.49f,.34f,1.f} :
                        e->index == 0 ? (Rgba){.26f,.60f,.90f,1.f} : (Rgba){.49f,.56f,.87f,1.f};
            Rgba tile = text, track = text;
            tile.a *= .08f;
            track.a *= .24f;
            float ph = fminf(21.f*s, H-4.f*s), left = e->x+3.f*s;
            canvas_rrect(c, left, cy-ph*.5f, e->w-6.f*s, ph, ph*.5f, tile, tile, 0.f);
            panel_ai_icon(c, provider, e->index, e->x+15.f*s, cy, fminf(16.f*s, ph-3.f*s), tint);
            float radius = fminf(9.f*s, (ph-3.f*s)*.5f);
            float ring_x = e->x+e->w-14.f*s;
            if (remaining >= 0 && remaining <= 15) tint = (Rgba){.98f,.35f,.31f,1.f};
            canvas_ring(c, ring_x, cy, radius, fmaxf(1.35f, 1.8f*s),
                        remaining < 0 ? 0.f : (float)(remaining*.01), track, tint);
            ui_draw_text(c, label, ring_x-radius-5.f*s, cy, ai_text_px(), FW_SEMIBOLD, text, UI_RIGHT, 0.f);
            wchar_t reset[12];
            ai_usage_reset_short(provider, ai_usage_now(), reset, ARRAYSIZE(reset));
            ui_draw_text(c, reset, ring_x, cy, (int)lroundf(fmaxf(7.f, radius*.82f)), FW_SEMIBOLD, text, UI_CENTER, 0.f);
            continue;
        }
        if (e->kind == EL_SYSTEM) {
            draw_system_icon(c, e->x + e->w * 0.5f, cy, text);
            continue;
        }
        if (e->kind == EL_MEDIA) {
            float amount = clampf(b.media_amount, 0.f, 1.f);
            if (amount <= 0.f) continue;
            float inset = e->w*0.12f*(1.f-amount);
            float art_size = fminf(18.f*s, H-8.f*s), art_x = e->x+inset+10.f*s, close_x = media_close_x(e);
            float ph = fminf(24.f*s, H-6.f*s);
            Rgba plate = light_text ? (Rgba){0.f, 0.f, 0.f, 0.21f} : (Rgba){1.f, 1.f, 1.f, 0.45f};
            Rgba edge = light_text ? (Rgba){1.f, 1.f, 1.f, 0.18f} : (Rgba){0.f, 0.f, 0.f, 0.12f};
            plate.a *= amount;
            edge.a *= amount;
            text.a *= amount;
            canvas_rrect(c, e->x+inset, cy-ph*.5f, e->w-2.f*inset, ph, ph*.5f, plate, edge, 0.65f*s);
            if (b.media.have_art) {
                Image art = { MEDIA_ART_SIDE, MEDIA_ART_SIDE, b.media.artwork };
                canvas_image(c, &art, art_x, cy-art_size*.5f, art_size, amount, 1.f);
            } else ui_draw_glyph(c, GL_MUSIC_NOTE, art_x+art_size*.5f, cy, (int)lroundf(art_size), text);
            remember_title(c, art_x+art_size+7.f*s, close_x-11.f*s, cy, text);
            media_delay = draw_media_title(c, art_x+art_size+7.f*s, close_x-11.f*s, cy, text);
            ui_draw_glyph(c, GL_CLOSE, close_x, cy, (int)lroundf(10.f*s), text);
            continue;
        }
        if (e->kind == EL_ACCESSORY) {
            float left = e->x+(e->w-e->icon_w-e->mask.w)*.5f;
            unsigned cls = b.accessory_class[e->index];
            const wchar_t *icon = (cls>>8 & 31u) == 4 ? GL_HEADPHONE :
                                  ((cls>>8 & 31u) == 5 && (cls & 64u)) ? GL_KEYBOARD : GL_BLUETOOTH;
            Rgba ink = b.accessories[e->index] <= 15 ? (Rgba){.97f,.36f,.31f,1.f} : text;
            ui_draw_glyph(c, icon, left+e->icon_w*.35f, cy, (int)lroundf(font_px()), ink);
            canvas_mask(c, &e->mask, (int)lroundf(left+e->icon_w), (int)lroundf(cy-e->mask.h*.5f), ink);
            continue;
        }
        if (e->kind == EL_SHELF) {
            float cx = e->x + e->w * .5f, size = status_icon_size();
            UiTheme theme;
            ui_theme(&theme, !light_text);
            int n = shelf_count();
            if (shelf_dragging()) {
                float pr = size * 0.62f;
                canvas_rrect(c, cx - pr, cy - pr, 2.f * pr, 2.f * pr, pr, theme.select, theme.select, 0.f);
                ui_draw_glyph(c, GL_TRAY, cx, cy, (int)size, theme.on_select);
            } else {
                ui_draw_glyph(c, GL_TRAY, cx, cy, (int)size, text);
            }
            if (n > 0) {
                float r = 4.2f * s;
                canvas_rrect(c, cx + size * .29f - r, cy - size * .29f - r, 2.f * r, 2.f * r, r,
                             theme.select, light_text ? (Rgba){.17f,.16f,.19f,1.f} : (Rgba){1.f,1.f,1.f,1.f}, s);
            }
            continue;
        }
        if (e->kind == EL_NOTICE && (notice_unread() || notice_focus_active())) {
            float cx = e->x + e->w * .5f, size = status_icon_size();
            bool focus = notice_focus_active();
            if (focus) {
                UiTheme theme;
                ui_theme(&theme, !light_text);
                int left = notice_focus_remaining_seconds();
                if (left > 0) {
                    wchar_t badge[12];
                    swprintf(badge, ARRAYSIZE(badge), L"%d", (left + 59) / 60);
                    float r = 6.2f * s;
                    ui_draw_glyph(c, L"\xF161", cx, cy, (int)size, theme.select);
                    canvas_rrect(c, cx + size * .22f - r, cy + size * .18f - r, 2.f * r, 2.f * r, r,
                                 theme.select, light_text ? (Rgba){.17f,.16f,.19f,1.f} : (Rgba){1.f,1.f,1.f,1.f}, 0.8f * s);
                    ui_draw_text(c, badge, cx + size * .22f, cy + size * .18f, (int)lroundf(7.5f * s),
                                 FW_BOLD, theme.on_select, UI_CENTER, 2.f * r);
                } else {
                    ui_draw_glyph(c, L"\xF161", cx, cy, (int)size, theme.select);
                }
            } else {
                ui_draw_glyph_swung(c, GL_BELL, cx, cy, (int)size, notice_bell_tilt(), text);
                float r = fminf(4.5f*s, 3.1f*s*notice_badge_scale());
                if (r > 0.f) {
                    Rgba dot = { .97f, .29f, .26f, 1.f };
                    canvas_rrect(c, cx+size*.29f-r, cy-size*.29f-r, 2.f*r, 2.f*r, r,
                                 dot, light_text ? (Rgba){.17f,.16f,.19f,1.f} : (Rgba){1.f,1.f,1.f,1.f}, s);
                }
            }
            continue;
        }
        if (e->kind == EL_CLIPBOARD) {
            ui_draw_glyph(c, L"\xF160", e->x + e->w * .5f, cy, (int)status_icon_size(), text);
            continue;
        }
        if (e->kind == EL_TIMER && e->glyph) {
            ui_draw_glyph(c, GL_CLOCK, e->x + e->w * .5f, cy, (int)status_icon_size(), text);
            continue;
        }
        if (e->kind == EL_CONTROL) { draw_control_icon(c, e->x + e->w * 0.5f, cy, text); continue; }
        if (e->kind == EL_STATS) { draw_stats_item(c, e, H, text); continue; }
        if (e->kind == EL_VOLUME) {
            panel_volume_icon(c, e->x + e->w * 0.5f, cy, status_icon_size() / 20.f * 1.25f, b.volume_drawn, text);
            continue;
        }
        if (e->kind == EL_APPNAME && !e->text[0]) {
            float px = app_icon_size(), cx = e->x + e->w * 0.5f;
            const Image *icon = icon_pick(&b.app_icon, px);
            if (icon) canvas_image(c, icon, roundf(cx - px * 0.5f), roundf(cy - px * 0.5f), px, 1.f, 1.f);
            else ui_draw_glyph(c, GL_APPWINDOW, cx, cy, (int)px, text);
            continue;
        }
        if (status_control(e->kind)) {
            Rgba ink = e->kind == EL_WIFI && !b.net.online ? bar_alert : text;
            ui_draw_glyph(c, e->text, e->x + e->w * 0.5f, cy, (int)status_icon_size(), ink);
            continue;
        }
        if (e->kind == EL_TRAY_APP) {
            TrayMirrorEntry *item = &b.tray[e->index];
            float px = fminf(tray_icon_size(), H - 4.f*s), cx = e->x + e->w * 0.5f;
            if (!b.fly_active || b.fly_id != item->id)
                draw_tray_icon(c, item, cx, cy, px, s, light_text, text);
            continue;
        }
        if (e->kind == EL_WORKSPACE && e->index >= 0) { draw_workspace(c, e, H, text, i == b.hot); continue; }
        float tx = e->x + padding + e->leading;
        if (grouped && e->leading > 0.f) {
            Rgba divider = text;
            divider.a = 0.23f;
            canvas_fill_rect(c, e->x + e->leading * 0.5f, cy - 4.f * s,
                             fmaxf(1.f, 0.8f * s), 8.f * s, divider);
        }
        if (e->kind == EL_APPNAME && e->icon_w > 0.f) {
            float z = app_icon_size();
            const Image *icon = icon_pick(&b.app_icon, z);
            if (icon) canvas_image(c, icon, tx, roundf(cy - z * 0.5f), z, 1.f, 1.f);
            tx += e->icon_w;
        }
        if (e->kind == EL_INPUT && e->icon_w > 0.f) {
            float fw = e->icon_w - roundf(5.f * s), fh = roundf(fw * 2.f / 3.f);
            flag_draw(c, b.country, tx, roundf(cy - fh * 0.5f), fw, fh, text);
            tx += e->icon_w;
        }
        if (e->kind == EL_BATTERY) draw_battery(c, tx + (float)e->mask.w + 4.f * s, 0.f, H, text);
        if (e->kind == EL_WEATHER) {
            float z = roundf(font_px() * 2.1f);
            panel_weather_icon(c, tx + z * 0.5f, cy, z, b.weather_code >= 0 ? b.weather_code : 2,
                               b.weather_code >= 0 ? b.weather_day : true, text);
            tx += e->icon_w;
        }
        Rgba tc = text;
        COLORREF date_color;
        if ((e->kind == EL_DATE || e->kind == EL_DATE_SOLAR) && config_color(cfg()->mb_date_color, &date_color))
            tc = (Rgba){GetRValue(date_color)/255.f, GetGValue(date_color)/255.f, GetBValue(date_color)/255.f, 1.f};
        else if (e->kind == EL_DATE || e->kind == EL_DATE_SOLAR) tc.a *= 0.91f;
        if (e->mask.a)
            canvas_mask(c, &e->mask, (int)lroundf(tx), (int)lroundf((H - (float)e->mask.h) * 0.5f), tc);
    }
    slide_apply(-1.f);
    if (b.order_drag >= 0 && b.order_target >= 0 && b.order_target < b.nel) {
        const El *te = &b.el[b.order_target];
        UiTheme theme;
        ui_theme(&theme, app.dark);
        float lx = te->x - 1.f * s;
        canvas_rrect(c, lx, 5.f * s, fmaxf(2.f, 2.5f * s), H - 10.f * s, 1.2f * s, theme.select, theme.select, 0.f);
    }
    app_frame_submission(b.hwnd, canvas_present_alpha(c, b.hwnd, b.win_x, b.y_now, 255));
    schedule_title(media_delay);
    b.dirty = false;
}


static void appbar_set(bool on)
{
    APPBARDATA abd;
    memset(&abd, 0, sizeof abd);
    abd.cbSize = sizeof abd;
    abd.hWnd = b.hwnd;
    if (!on) {
        if (b.appbar) SHAppBarMessage(ABM_REMOVE, &abd);
        b.appbar = false;
        return;
    }
    if (!b.appbar) {
        abd.uCallbackMessage = WM_APP_APPBAR;
        b.appbar = SHAppBarMessage(ABM_NEW, &abd) != 0;
    }
    if (!b.appbar) return;
    abd.uEdge = ABE_TOP;
    abd.rc = b.mon;
    int taken = b.win_y - b.mon.top + b.win_h - (cfg()->mb_shape ? 0 : (int)island_inset());
    abd.rc.bottom = abd.rc.top + taken;
    SHAppBarMessage(ABM_QUERYPOS, &abd);
    abd.rc.bottom = abd.rc.top + taken;
    SHAppBarMessage(ABM_SETPOS, &abd);
}

static int current_y(void)
{
    if (!hiding()) return b.win_y;
    return b.win_y - (int)lroundf((1.f - b.reveal) * (float)(b.win_y - b.mon.top + b.win_h + 2));
}

static void place_backdrop(void)
{
    if (b.shown && b.bd_kind && !app.fullscreen && (!hiding() || b.reveal > 0.01f))
        SetWindowPos(b.backdrop, NULL, b.win_x, b.y_now, b.win_w, b.win_h,
                     SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
    else
        ShowWindow(b.backdrop, SW_HIDE);
}

static void place(void)
{
    display_area(&b.mon, NULL);
    b.s = (float)win_dpi(b.hwnd) / 96.f;
    b.win_x = b.mon.left;
    b.win_y = b.mon.top + (int)lroundf(cfg()->mb_top * b.s);
    b.win_w = b.mon.right - b.mon.left;
    int time_text = bar_text_size(EL_CLOCK), weight = FW_SEMIBOLD;
    font_render_style(&time_text, &weight);
    float h = fmaxf(cfg()->mb_height, fmaxf(cfg()->mb_text * 1.75f, (float)time_text / b.s + 10.f));
    b.win_h = (int)roundf(h * b.s);
    canvas_resize(&b.cv, b.win_w, b.win_h);
    appbar_set(b.shown && !hiding() && cfg()->mb_reserve_space);
    if (!hiding()) { b.reveal = 1.f; b.reveal_want = true; }
    b.y_now = current_y();
    int st = app_surface_style(cfg()->mb_style);
    int kind = st == STYLE_ACRYLIC ? 2 : (st == STYLE_BLUR ? 1 : 0);
    if (kind != b.bd_kind) {
        set_window_backdrop(b.backdrop, kind, app.dark);
        b.bd_kind = kind;
    }
    place_backdrop();
    b.log_layout = true;
    rebuild();
    b.need_capture = true;
}

static void capture_background(void)
{
    b.need_capture = false;
    int st = app_surface_style(cfg()->mb_style);
    if (!b.shown || app.fullscreen || popup_covers(b.hwnd) || (hiding() && b.reveal <= 0.01f) ||
        !captured_style(st)) return;
    RECT rc = bar_bounds();
    HWND self[8];
    int n = app_windows(self, 8);
    float blur = appearance_blur(SURFACE_MENUBAR, st, cfg()->blur);
    bool before = bar_has_glass();
    if (glass_capture_reduced(&b.glass, rc, (int)roundf(blur * b.s), self, n, 2) ||
        before != bar_has_glass()) b.dirty = true;
}


static const int kShutPresets[] = {15, 30, 45, 60, 120, 240};
static const wchar_t *const kShutPresetLabels[] = {
    L"15 minutes", L"30 minutes", L"45 minutes", L"1 hour", L"2 hours", L"4 hours"
};
static time_t g_shut_at;

static bool shut_pending(void)
{
    if (!g_shut_at) return false;
    if (g_shut_at <= time(NULL)) { g_shut_at = 0; return false; }
    return true;
}

static void run_shutdown(const wchar_t *args)
{
    ShellExecuteW(NULL, L"open", L"shutdown.exe", args, NULL, SW_HIDE);
}

static void shut_schedule(int minutes)
{
    if (minutes < 1) return;
    if (minutes > 1440) minutes = 1440;
    wchar_t args[32];
    swprintf(args, ARRAYSIZE(args), L"/s /t %d", minutes * 60);
    g_shut_at = time(NULL) + (time_t)minutes * 60;
    run_shutdown(args);
}

static void shut_cancel(void)
{
    g_shut_at = 0;
    run_shutdown(L"/a");
}

static HMENU shut_timer_menu(void)
{
    HMENU m = CreatePopupMenu();
    if (!m) return NULL;
    for (int i = 0; i < (int)ARRAYSIZE(kShutPresets); ++i)
        AppendMenuW(m, MF_STRING, ID_SHUT_PRESET + i, kShutPresetLabels[i]);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_SHUT_CUSTOM, L"Custom Time\x2026");
    if (shut_pending()) {
        wchar_t label[80], at[16] = L"";
        time_t left = g_shut_at - time(NULL);
        int h = (int)(left / 3600), mins = (int)((left % 3600 + 59) / 60);
        if (mins == 60) { h++; mins = 0; }
        struct tm local;
        if (localtime_s(&local, &g_shut_at) == 0) swprintf(at, ARRAYSIZE(at), L" \x00B7 %02d:%02d", local.tm_hour, local.tm_min);
        if (h && mins) swprintf(label, ARRAYSIZE(label), L"Cancel Shutdown (%dh %02dm%ls)", h, mins, at);
        else if (h) swprintf(label, ARRAYSIZE(label), L"Cancel Shutdown (%dh%ls)", h, at);
        else swprintf(label, ARRAYSIZE(label), L"Cancel Shutdown (%dm%ls)", mins, at);
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, ID_SHUT_CANCEL, label);
    }
    return m;
}

static const struct {
    int id;
    unsigned available;
    const wchar_t *label, *title;
} kPowerActions[] = {
    {ID_LOCK, 0, L"Lock Screen", NULL},
    {ID_SIGNOUT, 0, L"Sign Out", L"Sign out of Windows?"},
    {0, 0, NULL, NULL},
    {ID_SLEEP, POWER_SLEEP, L"Sleep", NULL},
    {ID_HIBERNATE, POWER_HIBERNATE, L"Hibernate", NULL},
    {ID_RESTART, 0, L"Restart", L"Restart this computer?"},
    {ID_SHUTDOWN, 0, L"Shut Down", L"Shut down this computer?"}
};

static HMENU append_power(HMENU menu)
{
    unsigned modes = power_suspend_modes();
    for (int i = 0; i < (int)ARRAYSIZE(kPowerActions); ++i) {
        if (!kPowerActions[i].id) AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        else if (!kPowerActions[i].available || (modes & kPowerActions[i].available)) {
            wchar_t label[32];
            swprintf(label, ARRAYSIZE(label), L"%ls%ls", kPowerActions[i].label,
                     kPowerActions[i].title ? L"…" : L"");
            AppendMenuW(menu, MF_STRING, kPowerActions[i].id, label);
        }
    }
    HMENU timer = shut_timer_menu();
    if (timer) {
        wchar_t title[64] = L"Shutdown Timer";
        if (shut_pending()) {
            time_t left = g_shut_at - time(NULL);
            int mins = (int)((left + 59) / 60);
            int h = mins / 60, m = mins % 60;
            if (h && m) swprintf(title, ARRAYSIZE(title), L"Shutdown Timer (%dh %02dm)", h, m);
            else if (h) swprintf(title, ARRAYSIZE(title), L"Shutdown Timer (%dh)", h);
            else swprintf(title, ARRAYSIZE(title), L"Shutdown Timer (%dm)", m);
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)timer, title);
    }
    return timer;
}

static void power(int what, Popup *parent)
{
    if (what == ID_SHUT_CANCEL) { shut_cancel(); return; }
    if (what == ID_SHUT_CUSTOM) {
        int def = shut_pending() ? (int)((g_shut_at - time(NULL) + 59) / 60) : 60;
        int minutes = menu_shutdown_minutes(parent, def, shut_pending() ? g_shut_at : 0);
        if (minutes < 0) shut_cancel();
        else if (minutes > 0) shut_schedule(minutes);
        return;
    }
    if (what >= ID_SHUT_PRESET && what < ID_SHUT_CUSTOM) {
        shut_schedule(kShutPresets[what - ID_SHUT_PRESET]);
        return;
    }
    int i = 0;
    while (i < (int)ARRAYSIZE(kPowerActions) && what != kPowerActions[i].id) ++i;
    if (i == (int)ARRAYSIZE(kPowerActions) || !what) return;
    HWND owner = parent ? parent->hwnd : b.hwnd;
    if (kPowerActions[i].title &&
        !menu_confirm(owner, parent, GL_POWER, kPowerActions[i].title,
                      L"Save any open work before continuing.", kPowerActions[i].label)) return;
    if (what == ID_LOCK) { LockWorkStation(); return; }
    if (what == ID_SLEEP || what == ID_HIBERNATE) {
        if (!power_suspend(what == ID_HIBERNATE))
            MessageBoxW(owner, L"Windows did not allow this power state.", L"Power", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (what == ID_SIGNOUT) { ExitWindowsEx(EWX_LOGOFF, 0); return; }
    run_shutdown(what == ID_RESTART ? L"/r /t 0" : L"/s /t 0");
}

bool menubar_power_button(Popup *p, Ui *u, float x, float y, RECT *anchor)
{
    float s = u->s;
    float w = 84.f*s, h = 30.f*s, cy = y + h*0.5f;
    canvas_rrect(u->c, x, y, w, h, UI_RADIUS_CONTROL*s, u->th.tile, u->th.tile, 0.f);
    bool pressed = ui_row(u, 63, x, y, w, h, NULL, L"", NULL, false, true, false);
    ui_draw_glyph(u->c, GL_POWER, x + 14.f*s, cy, (int)lroundf(14.f*s), u->th.text);
    ui_draw_text(u->c, L"Power", x + 25.f*s, cy, (int)lroundf(12.f*s),
                 FW_SEMIBOLD, u->th.text, UI_LEFT, 44.f*s);
    ui_draw_glyph(u->c, GL_DOWN, x + 73.f*s, cy, (int)lroundf(9.f*s), u->th.text2);
    if (!pressed) return false;
    *anchor = (RECT){(LONG)x, (LONG)y, (LONG)(x+w), (LONG)(y+h)};
    MapWindowPoints(p->hwnd, NULL, (POINT *)anchor, 2);
    return true;
}

void menubar_power_menu(Popup *parent, RECT anchor)
{
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    HMENU timer = append_power(menu);
    int cmd = menu_track_child(menu, parent, anchor);
    DestroyMenu(menu);
    if (timer) DestroyMenu(timer);
    power(cmd, parent);
}

static BOOL CALLBACK close_process_windows(HWND h, LPARAM lp)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid == (DWORD)lp && IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) PostMessageW(h, WM_CLOSE, 0, 0);
    return TRUE;
}

static BOOL CALLBACK minimize_others(HWND h, LPARAM lp)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != (DWORD)lp && pid != GetCurrentProcessId() && IsWindowVisible(h) &&
        !GetWindow(h, GW_OWNER) && !IsIconic(h) && !(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) &&
        GetWindowTextLengthW(h) > 0 && !window_is_desktop(h))
        apps_minimize(h);
    return TRUE;
}

typedef struct { const wchar_t *text; WORD m1, m2, key; } Generic;
#define SEP { NULL, 0, 0, 1 }
#define END { NULL, 0, 0, 0 }
static const Generic kGeneric[3][10] = {
    { { L"New\tCtrl+N", VK_CONTROL, 0, 'N' }, { L"Open\x2026\tCtrl+O", VK_CONTROL, 0, 'O' }, SEP,
      { L"Save\tCtrl+S", VK_CONTROL, 0, 'S' }, { L"Save As\x2026\tCtrl+Shift+S", VK_CONTROL, VK_SHIFT, 'S' },
      { L"Print\x2026\tCtrl+P", VK_CONTROL, 0, 'P' }, SEP, { L"Close\tCtrl+W", VK_CONTROL, 0, 'W' }, END },
    { { L"Undo\tCtrl+Z", VK_CONTROL, 0, 'Z' }, { L"Redo\tCtrl+Y", VK_CONTROL, 0, 'Y' }, SEP,
      { L"Cut\tCtrl+X", VK_CONTROL, 0, 'X' }, { L"Copy\tCtrl+C", VK_CONTROL, 0, 'C' }, { L"Paste\tCtrl+V", VK_CONTROL, 0, 'V' },
      { L"Select All\tCtrl+A", VK_CONTROL, 0, 'A' }, SEP, { L"Find\x2026\tCtrl+F", VK_CONTROL, 0, 'F' }, END },
    { { L"Zoom In\tCtrl+Plus", VK_CONTROL, 0, VK_OEM_PLUS }, { L"Zoom Out\tCtrl+Minus", VK_CONTROL, 0, VK_OEM_MINUS },
      { L"Actual Size\tCtrl+0", VK_CONTROL, 0, '0' }, SEP, { L"Refresh\tF5", 0, 0, VK_F5 },
      { L"Enter Full Screen\tF11", 0, 0, VK_F11 }, END },
};

static void add_item(HMENU menu, UINT flags, int id, const wchar_t *text)
{
    AppendMenuW(menu, MF_STRING | flags, (UINT_PTR)id, text);
}

enum { MINIMIZED_MAX = 10 };
static HWND minimized[MINIMIZED_MAX];

static void add_minimized(HMENU menu)
{
    enum { SCAN = 48 };
    memset(minimized, 0, sizeof minimized);
    SwitchWindow *found = calloc(SCAN, sizeof *found);
    if (!found) return;
    int n = apps_switch_windows(found, SCAN, NULL, settings_hwnd()), count = 0;
    for (int i = 0; i < n && count < MINIMIZED_MAX; i++) {
        if (!IsIconic(found[i].hwnd) || !found[i].title[0]) continue;
        if (!count) AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        minimized[count] = found[i].hwnd;
        add_item(menu, 0, ID_MINIMIZED + count++, found[i].title);
    }
    free(found);
}

static int arrangeable(HWND target, HWND out[ARRANGE_MAX])
{
    enum { SCAN = 32 };
    SwitchWindow *found = target ? calloc(SCAN, sizeof *found) : NULL;
    if (!found) return 0;
    int n = apps_switch_windows(found, SCAN, MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST), settings_hwnd());
    int count = 0;
    out[count++] = target;
    for (int i = 0; i < n && count < ARRANGE_MAX; i++)
        if (found[i].hwnd != target && !IsIconic(found[i].hwnd)) out[count++] = found[i].hwnd;
    free(found);
    return count;
}

static HMENU layouts_menu(void)
{
    wchar_t label[LAYOUTS_MAX][LAYOUT_LABEL];
    int slot[LAYOUTS_MAX], n = layouts_list(label, slot);
    HMENU m = CreatePopupMenu();
    add_item(m, 0, ID_LAYOUTS_SAVE, L"Save Current Layout");
    if (!n) return m;
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    for (int i = 0; i < n; i++) add_item(m, 0, ID_LAYOUTS + slot[i], label[i]);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    add_item(m, 0, ID_LAYOUTS_FORGET, L"Forget Saved Layouts");
    return m;
}

static HMENU window_menu(HWND target)
{
    HWND others[ARRANGE_MAX];
    UINT on = target ? 0 : MF_GRAYED;
    UINT several = arrangeable(target, others) > 1 ? 0 : MF_GRAYED;
    HMENU m = CreatePopupMenu();
    add_item(m, on, ID_MINIMIZE, L"Minimize");
    add_item(m, on, ID_ZOOM, target && IsZoomed(target) ? L"Restore" : L"Zoom");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    add_item(m, on, ID_LAYOUT + LAYOUT_FILL, L"Fill");
    add_item(m, on, ID_LAYOUT + LAYOUT_CENTER, L"Center");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    add_item(m, on, ID_LAYOUT + LAYOUT_LEFT, L"Left Half");
    add_item(m, on, ID_LAYOUT + LAYOUT_RIGHT, L"Right Half");
    add_item(m, on, ID_LAYOUT + LAYOUT_TOP, L"Top Half");
    add_item(m, on, ID_LAYOUT + LAYOUT_BOTTOM, L"Bottom Half");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    HMENU quarters = CreatePopupMenu();
    add_item(quarters, on, ID_LAYOUT + LAYOUT_TOP_LEFT, L"Top Left");
    add_item(quarters, on, ID_LAYOUT + LAYOUT_TOP_RIGHT, L"Top Right");
    add_item(quarters, on, ID_LAYOUT + LAYOUT_BOTTOM_LEFT, L"Bottom Left");
    add_item(quarters, on, ID_LAYOUT + LAYOUT_BOTTOM_RIGHT, L"Bottom Right");
    AppendMenuW(m, MF_POPUP | on, (UINT_PTR)quarters, L"Quarters");
    HMENU arrange = CreatePopupMenu();
    add_item(arrange, several, ID_ARRANGE + ARRANGE_THIRDS, L"Three Columns");
    add_item(arrange, several, ID_ARRANGE + ARRANGE_SIDE, L"One Large and Two Small");
    AppendMenuW(m, MF_POPUP | several, (UINT_PTR)arrange, L"Arrange Windows");
    AppendMenuW(m, MF_POPUP, (UINT_PTR)layouts_menu(), L"Saved Layouts");
    if (GetSystemMetrics(SM_CMONITORS) > 1) {
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        add_item(m, on, ID_NEXT_DISPLAY, L"Move to Next Display");
    }
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    add_item(m, on, ID_SHOW_DESKTOP, L"Show Desktop\tWin+D");
    add_item(m, on, ID_TASK_VIEW, L"Task View\tWin+Tab");
    add_minimized(m);
    return m;
}

static bool work_area_of(HMONITOR monitor, RECT *work)
{
    MONITORINFO info = { .cbSize = sizeof info };
    if (!GetMonitorInfoW(monitor, &info)) return false;
    *work = info.rcWork;
    return true;
}

static void layout_window(int layout, HWND target)
{
    RECT work;
    if (!target || !work_area_of(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST), &work)) return;
    apps_activate(target);
    if (IsZoomed(target)) ShowWindow(target, SW_RESTORE);
    apps_place(target, window_layout_rect(layout, work, apps_visible_bounds(target)));
}

static void arrange_windows(int arrangement, HWND target)
{
    HWND windows[ARRANGE_MAX];
    RECT work, cells[ARRANGE_MAX];
    int count = arrangeable(target, windows);
    if (!count || !work_area_of(MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST), &work)) return;
    int n = window_layout_arrange(arrangement, work, count, cells);
    for (int i = n - 1; i >= 0; i--) {
        apps_activate(windows[i]);
        apps_place(windows[i], cells[i]);
    }
}

typedef struct MonitorList { HMONITOR item[8]; int count; } MonitorList;

static BOOL CALLBACK list_monitor(HMONITOR monitor, HDC dc, LPRECT rect, LPARAM data)
{
    (void)dc; (void)rect;
    MonitorList *list = (MonitorList *)data;
    list->item[list->count++] = monitor;
    return list->count < (int)ARRAYSIZE(list->item);
}

static void move_to_next_display(HWND target)
{
    if (!target) return;
    MonitorList list = {0};
    EnumDisplayMonitors(NULL, NULL, list_monitor, (LPARAM)&list);
    HMONITOR current = MonitorFromWindow(target, MONITOR_DEFAULTTONEAREST);
    int at = 0;
    while (at < list.count && list.item[at] != current) at++;
    RECT from, to;
    if (list.count < 2 || !work_area_of(current, &from) || !work_area_of(list.item[(at + 1) % list.count], &to))
        return;
    apps_activate(target);
    bool zoomed = IsZoomed(target) != 0;
    if (zoomed) ShowWindow(target, SW_RESTORE);
    apps_place(target, window_layout_transfer(apps_visible_bounds(target), from, to));
    if (zoomed) ShowWindow(target, SW_MAXIMIZE);
}

static HMENU generic_menu(int which)
{
    HMENU m = CreatePopupMenu();
    for (int i = 0; i < 10; i++) {
        const Generic *g = &kGeneric[which][i];
        if (!g->text && !g->key) break;
        if (!g->text) AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        else AppendMenuW(m, MF_STRING, (UINT_PTR)(ID_GENERIC + which * 16 + i), g->text);
    }
    return m;
}

static void run_generic(int cmd, HWND target)
{
    int which = (cmd - ID_GENERIC) / 16, i = (cmd - ID_GENERIC) % 16;
    if (which < 0 || which > 2 || i > 9 || !target) return;
    const Generic *g = &kGeneric[which][i];
    if (!g->text) return;
    apps_activate(target);
    Sleep(80);
    send_chord(g->m1, g->m2, g->key);
}

static HMENU system_menu(HMENU *timer)
{
    HMENU m = CreatePopupMenu();
    *timer = NULL;
    AppendMenuW(m, MF_STRING, ID_ABOUT, L"About This PC");
    AppendMenuW(m, MF_STRING, ID_TASKMGR, L"Task Manager\tCtrl+Shift+Esc");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_SYSSETTINGS, L"System Settings\x2026");
    AppendMenuW(m, MF_STRING, ID_DOCKSETTINGS, APP_NAME L" Settings\x2026");
    AppendMenuW(m, MF_STRING, ID_LAUNCHPAD, L"Launcher");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    *timer = append_power(m);
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, ID_TOGGLE_TASKBAR, app_taskbar_action());
    AppendMenuW(m, MF_STRING, ID_QUIT_DOCK, L"Quit " APP_NAME);
    return m;
}

static bool chrome_window(HWND target)
{
    wchar_t path[MAX_PATH] = L"";
    if (!target || !IsWindow(target)) return false;
    window_process_path(target, path, ARRAYSIZE(path));
    const wchar_t *file = wcsrchr(path, L'\\');
    return _wcsicmp(file ? file + 1 : path, L"chrome.exe") == 0;
}

static HMENU appname_menu(HWND target, HWND *windows, int *count)
{
    HMENU m = CreatePopupMenu();
    wchar_t buf[192];
    *count = target ? apps_menu_windows(target, windows, ITEM_MAX_WINDOWS) : 0;
    for (int i = 0; i < *count; i++) {
        if (!GetWindowTextW(windows[i], buf, ARRAYSIZE(buf))) wcscpy(buf, b.app_name);
        AppendMenuW(m, MF_STRING | (windows[i] == target ? MF_CHECKED : 0), ID_APP_WINDOW + i, buf);
    }
    if (*count) AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    if (chrome_window(target)) {
        AppendMenuW(m, MF_STRING, ID_CHROME_NEW, L"New Chrome Window");
        AppendMenuW(m, MF_STRING, ID_CHROME_PRIVATE, L"New Incognito Window");
        AppendMenuW(m, MF_STRING, ID_CHROME_DOWNLOADS, L"Chrome Downloads");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    }
    UINT on = target ? 0 : MF_GRAYED;
    swprintf(buf, 192, L"Hide %ls", b.app_name);
    AppendMenuW(m, MF_STRING | on, ID_HIDE, buf);
    AppendMenuW(m, MF_STRING | on, ID_HIDEOTHERS, L"Hide Others");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING | on, ID_MINIMIZE, L"Minimize");
    AppendMenuW(m, MF_STRING | on, ID_ZOOM, target && IsZoomed(target) ? L"Restore" : L"Zoom");
    AppendMenuW(m, MF_STRING | on, ID_CLOSEWIN, L"Close Window");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    swprintf(buf, 192, L"Quit %ls", b.app_name);
    AppendMenuW(m, MF_STRING | on, ID_QUITAPP, buf);
    return m;
}

static void do_command(int cmd, HWND target)
{
    DWORD pid = 0;
    if (cmd >= ID_SHUT_PRESET && cmd <= ID_SHUT_CANCEL) { power(cmd, NULL); return; }
    switch (cmd) {
    case ID_ABOUT:        open_uri(L"ms-settings:about"); break;
    case ID_SYSSETTINGS:  open_uri(L"ms-settings:"); break;
    case ID_DOCKSETTINGS: app_open_settings(); break;
    case ID_LAUNCHPAD:    spotlight_apps(); break;
    case ID_TASKMGR:      open_task_manager(); break;
    case ID_SLEEP: case ID_HIBERNATE: case ID_RESTART: case ID_SHUTDOWN: case ID_LOCK: case ID_SIGNOUT: power(cmd, NULL); break;
    case ID_TOGGLE_TASKBAR: app_toggle_taskbar(); break;
    case ID_QUIT_DOCK: app_quit(); break;
    case ID_HIDE:         if (target) apps_minimize(target); break;
    case ID_HIDEOTHERS:
        if (target) {
            GetWindowThreadProcessId(target, &pid);
            EnumWindows(minimize_others, (LPARAM)pid);
        }
        break;
    case ID_MINIMIZE:     if (target) apps_minimize(target); break;
    case ID_ZOOM:         if (target) ShowWindowAsync(target, IsZoomed(target) ? SW_RESTORE : SW_MAXIMIZE); break;
    case ID_CLOSEWIN:     if (target) PostMessageW(target, WM_CLOSE, 0, 0); break;
    case ID_SHOW_DESKTOP: send_chord(VK_LWIN, 0, 'D'); break;
    case ID_TASK_VIEW:    send_chord(VK_LWIN, 0, VK_TAB); break;
    case ID_NEXT_DISPLAY: move_to_next_display(target); break;
    case ID_LAYOUTS_SAVE: layouts_save(settings_hwnd()); break;
    case ID_LAYOUTS_FORGET: layouts_forget(); break;
    case ID_CHROME_NEW: case ID_CHROME_PRIVATE: case ID_CHROME_DOWNLOADS:
        if (chrome_window(target)) {
            if (GetForegroundWindow() != target) apps_activate(target);
            if (GetForegroundWindow() == target)
                send_chord(VK_CONTROL, cmd == ID_CHROME_PRIVATE ? VK_SHIFT : 0,
                           cmd == ID_CHROME_DOWNLOADS ? 'J' : 'N');
        }
        break;
    case ID_QUITAPP:
        if (target) {
            GetWindowThreadProcessId(target, &pid);
            if (pid) EnumWindows(close_process_windows, (LPARAM)pid);
        }
        break;
    default:
        if (cmd >= ID_LAYOUT && cmd < ID_LAYOUT + LAYOUT_COUNT) layout_window(cmd - ID_LAYOUT, target);
        else if (cmd >= ID_LAYOUTS && cmd < ID_LAYOUTS + LAYOUTS_MAX) layouts_restore(cmd - ID_LAYOUTS, settings_hwnd());
        else if (cmd >= ID_MINIMIZED && cmd < ID_MINIMIZED + MINIMIZED_MAX) {
            HWND window = minimized[cmd - ID_MINIMIZED];
            if (window && IsWindow(window)) apps_activate(window);
        }
        else if (cmd == ID_ARRANGE + ARRANGE_THIRDS || cmd == ID_ARRANGE + ARRANGE_SIDE)
            arrange_windows(cmd - ID_ARRANGE, target);
        else if (cmd >= ID_GENERIC) run_generic(cmd, target);
        break;
    }
}


static int hit(int x)
{
    for (int i = 0; i < b.nel; i++)
        if (b.el[i].w > 0.f && (float)x >= b.el[i].x && (float)x < b.el[i].x + b.el[i].w) return i;
    return -1;
}

static int bar_hit(POINT pt, void *ctx)
{
    (void)ctx;
    if (pt.y < b.y_now || pt.y >= b.y_now + b.win_h || pt.x < b.win_x || pt.x >= b.win_x + b.win_w) return -1;
    int i = hit(pt.x - b.win_x);
    if (i >= 0 && (b.el[i].kind == EL_SEARCH || b.el[i].kind == EL_TRAY_APP || b.el[i].kind == EL_TRAY_OVERFLOW ||
                   b.el[i].kind == EL_WORKSPACE || b.el[i].kind == EL_WORKSPACE_ADD)) return -1;
    return i;
}

static RECT item_rect(const El *e)
{
    RECT r;
    r.left = b.win_x + (int)e->x;
    r.right = r.left + (int)e->w;
    r.top = b.y_now;
    r.bottom = b.y_now + b.win_h;
    return r;
}

static int open_one(int i, HWND target)
{
    El *e = &b.el[i];
    b.open = i;
    b.hot = -1;
    b.dirty = true;
    if (e->kind == EL_SYSTEM) b.system_click = 0.f;
    app_wake();
    PopupBar bar = { b.hwnd, bar_hit, NULL, i };
    MenuOpts o;
    memset(&o, 0, sizeof o);
    o.anchor = item_rect(e);
    o.place = POP_BELOW;
    o.bar = bar;
    o.bar_count = b.nel;
    PanelHost ph;
    memset(&ph, 0, sizeof ph);
    ph.anchor = o.anchor;
    ph.bar = bar;
    ph.target = target;

    int next = -1, cmd = 0;
    HMENU m = NULL;
    switch (e->kind) {
    case EL_SYSTEM: {
        HMENU timer = NULL;
        m = system_menu(&timer);
        cmd = menu_track(m, &o, &next);
        DestroyMenu(m);
        if (timer) DestroyMenu(timer);
    } break;
    case EL_APPNAME: {
        HWND windows[ITEM_MAX_WINDOWS];
        int count = 0;
        m = appname_menu(target, windows, &count);
        cmd = menu_track(m, &o, &next);
        DestroyMenu(m);
        if (cmd >= ID_APP_WINDOW && cmd < ID_APP_WINDOW + count) {
            HWND picked = windows[cmd - ID_APP_WINDOW];
            DWORD intended = 0, actual = 0;
            GetWindowThreadProcessId(target, &intended);
            GetWindowThreadProcessId(picked, &actual);
            if (intended && intended == actual) apps_activate(picked);
            cmd = 0;
        }
        break;
    }
    case EL_MENU:
        if (e->index >= REAL_MENU) {
            if (target) {
                apps_activate(target);
                app_menus_expand(target, e->index - REAL_MENU);
            }
        } else if (e->index >= 0) {
            HMENU bar = target ? GetMenu(target) : NULL;
            HMENU sub = bar ? GetSubMenu(bar, e->index) : NULL;
            if (sub) {
                o.target = target;
                int id = menu_track(sub, &o, &next);
                if (id && target) {
                    apps_activate(target);
                    PostMessageW(target, WM_COMMAND, (WPARAM)(UINT)id, 0);
                }
            } else if (bar) {
                UINT id = GetMenuItemID(bar, e->index);
                if (id != (UINT)-1) { apps_activate(target); PostMessageW(target, WM_COMMAND, id, 0); }
            }
        } else {
            m = e->index == -4 ? window_menu(target) : generic_menu(-1 - e->index);
            cmd = menu_track(m, &o, &next);
            DestroyMenu(m);
        }
        break;
    case EL_INPUT:   next = panel_show(PANEL_KEYBOARD, &ph); break;
    case EL_WEATHER: next = panel_show(PANEL_WEATHER, &ph); break;
    case EL_BATTERY: next = panel_show(PANEL_BATTERY, &ph); break;
    case EL_WIFI:    next = panel_show(PANEL_WIFI, &ph); break;
    case EL_VOLUME:  next = panel_show(PANEL_SOUND, &ph); break;
    case EL_CONTROL: next = panel_show(PANEL_CONTROL, &ph); break;
    case EL_NOTICE:
        next = notice_center(o.anchor, true, &bar);
        break;
    case EL_SHELF: {
        int before = shelf_count();
        next = shelf_open(o.anchor, &bar);
        if (shelf_count() != before || next < 0) rebuild();
        b.open = -1;
        b.dirty = true;
        app_wake();
        break;
    }
    case EL_CLIPBOARD:
        next = clipboard_hist_open(o.anchor, &bar);
        b.open = -1;
        b.dirty = true;
        app_wake();
        break;
    case EL_MEDIA:   if (b.media_want) next = panel_show(PANEL_MEDIA, &ph); break;
    case EL_AI_USAGE: next = panel_show(PANEL_AI_USAGE, &ph); break;
    case EL_ACCESSORY: next = panel_show(PANEL_BLUETOOTH, &ph); break;
    case EL_TIMER: next = panel_show(PANEL_TIMER, &ph); break;
    case EL_CLOCK:
    case EL_DATE:
    case EL_DATE_SOLAR:
        ph.cal_grid = e->kind == EL_DATE_SOLAR ? 2 : e->kind == EL_DATE ? 1 : 0;
        next = panel_show(PANEL_CALENDAR, &ph);
        break;
    case EL_STATS:   next = panel_show(stats_panel_for(e->index), &ph); break;
    case EL_TRAY_APP: case EL_TRAY_OVERFLOW: case EL_WORKSPACE: case EL_WORKSPACE_ADD:
        break;
    case EL_SEARCH:
        b.open = -1;
        render();
        spotlight_toggle();
        break;
    }
    if (cmd) do_command(cmd, target);
    return next;
}

static void open_element(int i)
{
    if (i < 0 || i >= b.nel || b.el[i].w <= 0.f) return;
    HWND target = b.fg && IsWindow(b.fg) && !window_is_desktop(b.fg) ? b.fg : NULL;
    HWND before = GetForegroundWindow();
    for (int guard = 0; i >= 0 && i < b.nel && guard < 64 && b.el[i].kind != EL_TRAY_APP; guard++)
        i = open_one(i, target);
    b.open = -1;
    b.dirty = true;
    HWND fg = GetForegroundWindow();
    if ((!fg || (app_owns(fg) && fg != FindWindowW(L"DockSettings", NULL))) && before && IsWindow(before) && !app_owns(before)) SetForegroundWindow(before);
    app_wake();
}

void menubar_open_panel(int which)
{
    for (int i = 0; i < b.nel; i++)
        if ((which == PANEL_CONTROL && b.el[i].kind == EL_CONTROL) ||
            (which == PANEL_CALENDAR && (b.el[i].kind == EL_CLOCK || b.el[i].kind == EL_DATE ||
                                         b.el[i].kind == EL_DATE_SOLAR))) {
            if (hiding()) { b.reveal = 1.f; b.reveal_want = true; b.y_now = current_y(); b.dirty = true; render(); }
            open_element(i);
            return;
        }
}

static void stats_context_menu(int index)
{
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    const wchar_t *names[] = {L"CPU", L"Memory", L"Graphics", L"Disk"};
    const wchar_t *formats[] = {L"Default", L"Percent", L"Amount", L"Percent and amount", L"Bar", L"Percent in meter", L"History graph"};
    for (int k = 0; k < STAT_COUNT; k++) {
        HMENU sub = CreatePopupMenu();
        if (!sub) continue;
        for (int i = 0; i < (int)ARRAYSIZE(formats); i++)
            AppendMenuW(sub, MF_STRING | (cfg()->st_display[k] == i ? MF_CHECKED : 0),
                        (UINT_PTR)(4000 + k * 10 + i), formats[i]);
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)sub, names[k]);
    }
    HMENU net = CreatePopupMenu();
    if (net) {
        AppendMenuW(net, MF_STRING | (!cfg()->st_net_mode ? MF_CHECKED : 0), 4100, L"Transfer rate");
        AppendMenuW(net, MF_STRING | (cfg()->st_net_mode ? MF_CHECKED : 0), 4101, L"Adapter totals");
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)net, L"Network");
    }
    if (stats_has_nv())
        AppendMenuW(menu, MF_STRING | (cfg()->st_gpu_temp ? MF_CHECKED : 0), 4102, L"GPU temperature (NVIDIA)");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, 4103, L"Usage Settings\x2026");
    MenuOpts opts = {0};
    opts.anchor = item_rect(&b.el[index]);
    opts.place = POP_BELOW_RIGHT;
    opts.first_glass = true;
    opts.menubar_surface = true;
    int id = menu_track(menu, &opts, NULL);
    DestroyMenu(menu);
    if (id == 4103) {
        settings_open_group(GROUP_STATS);
        return;
    }
    Config cfg_new = app.cfg;
    if (id >= 4000 && id < 4040 && (id - 4000) % 10 <= 6)
        cfg_new.st_display[(id - 4000) / 10] = (id - 4000) % 10;
    else if (id == 4100 || id == 4101) cfg_new.st_net_mode = id - 4100;
    else if (id == 4102) cfg_new.st_gpu_temp = !cfg_new.st_gpu_temp;
    else return;
    app_set_config(&cfg_new);
    settings_sync();
}

static void tray_arrange(void)
{
    int used = 0;
    b.tray_hidden = 0;
    for (int i = 0; i < b.tray_n; i++)
        if (b.tray_pref[i] == TRAY_BAR) used++;
    for (int i = 0; i < b.tray_n; i++) {
        b.tray_panel[i] = !tray_on_bar(b.tray_pref[i], b.tray[i].hidden, used, (int)cfg()->mb_tray_limit);
        if (b.tray_panel[i]) b.tray_hidden++;
        else if (b.tray_pref[i] != TRAY_BAR) used++;
    }
}

static const wchar_t *tray_key(const TrayMirrorEntry *item, wchar_t fallback[32])
{
    if (item->key[0]) return item->key;
    swprintf(fallback, 32, L"id-%llu", (unsigned long long)item->id);
    return fallback;
}

static int tray_element(ElKind kind, int index)
{
    for (int i = 0; i < b.nel; i++)
        if (b.el[i].kind == kind && b.el[i].w > 0.f && (kind != EL_TRAY_APP || b.el[i].index == index)) return i;
    return -1;
}

static POINT element_center(int i)
{
    RECT r = item_rect(&b.el[i]);
    return (POINT){(r.left + r.right) / 2, (r.top + r.bottom) / 2};
}

static POINT element_below(int i)
{
    RECT r = item_rect(&b.el[i]);
    return (POINT){(r.left + r.right) / 2, r.bottom};
}

static void tray_move(int index, bool to_bar, POINT from)
{
    TrayMirrorEntry *entry = &b.tray[index];
    int pref = to_bar ? TRAY_BAR : TRAY_PANEL;
    wchar_t dir[PATH_CAP];
    if (app_data_path(NULL, dir)) CreateDirectoryW(dir, NULL);
    wchar_t fallback[32];
    if (!b.tray_path[0] || !WritePrivateProfileStringW(L"Placement", tray_key(entry, fallback),
                                                      to_bar ? L"1" : L"2", b.tray_path)) {
        MessageBeep(MB_ICONWARNING);
        return;
    }
    b.tray_pref[index] = pref;
    b.hot = -1;
    if (!b.fly_active || b.fly_id != entry->id) fly_begin(entry->id, (float)from.x, (float)from.y);
    reflow();
    int target = tray_element(to_bar ? EL_TRAY_APP : EL_TRAY_OVERFLOW, index);
    if (target < 0) { fly_end(); return; }
    POINT to = element_center(target);
    fly_release((float)to.x, (float)to.y, tray_icon_size() * (to_bar ? 1.f : 0.55f));
}

typedef struct TrayPanel {
    int first, selected, rows, pressed;
    uint64_t id;
    bool pin, context;
    float press_x, press_y;
    POINT spot, below;
} TrayPanel;

static void draw_tray_panel(Popup *p, Ui *u)
{
    TrayPanel *panel = p->ctx;
    int indices[TRAY_MIRROR_MAX], count = 0;
    for (int i = 0; i < b.tray_n; i++)
        if (b.tray_panel[i]) indices[count++] = i;
    if (!count) { p->done = true; return; }
    float s = p->s, x = p->ox + UI_GAP_TIGHT*s, w = (p->w - 2.f*UI_GAP_TIGHT)*s;
    int step = u->key == VK_DOWN ? 1 : u->key == VK_UP ? -1 : 0;
    panel->selected = (panel->selected + step + count) % count;
    if (step || u->key == VK_RETURN) {
        if (panel->selected < panel->first) panel->first = panel->selected;
        if (panel->selected >= panel->first + panel->rows) panel->first = panel->selected - panel->rows + 1;
    }
    panel->first = (int)clampf((float)panel->first - u->wheel, 0.f, (float)(count > panel->rows ? count - panel->rows : 0));
    for (int row = 0; row < panel->rows && row + panel->first < count; row++) {
        int pos = row + panel->first;
        TrayMirrorEntry *item = &b.tray[indices[pos]];
        float y = p->oy + (UI_GAP_TIGHT + row*34.f)*s, cy = y + 17.f*s;
        bool hot = ui_inside(u, x, y, w, 34.f*s);
        bool pin = hot && ui_inside(u, x + w - 32.f*s, y, 32.f*s, 34.f*s);
        if (hot || (u->key && pos == panel->selected))
            canvas_rrect(u->c, x, y, w, 34.f*s, UI_RADIUS_CONTROL*s, u->th.hover, u->th.hover, 0.f);
        if (!b.fly_active || b.fly_id != item->id)
            draw_tray_icon(u->c, item, x + 18.f*s, cy, 19.f*s, s, u->th.dark, u->th.text);
        ui_draw_text(u->c, item->name, x + 36.f*s, cy, (int)lroundf(13.f*s), FW_NORMAL, u->th.text, UI_LEFT, w - 72.f*s);
        ui_draw_glyph(u->c, GL_ARROW_UP, x + w - 16.f*s, cy, (int)lroundf(15.f*s), pin ? u->th.accent : u->th.text2);
        if (hot && u->pressed) {
            panel->id = item->id;
            panel->pressed = pos + 1;
            panel->pin = pin;
            panel->press_x = u->mx;
            panel->press_y = u->my;
        }
        bool keyboard = pos == panel->selected && u->key == VK_RETURN;
        bool mine = panel->pressed == pos + 1 && panel->id == item->id;
        bool released = u->released && mine;
        bool dragged = b.fly_held && b.fly_id == item->id;
        bool drop = released && u->my < p->oy && u->my >= p->oy - b.win_h &&
                    p->x + u->mx >= b.win_x && p->x + u->mx < b.win_x + b.cv.w;
        POINT spot = {p->x + (int)(x + 18.f*s), p->y + (int)cy};
        if (keyboard || (hot && u->context_click) || drop || (released && hot && !dragged && pin == panel->pin)) {
            panel->id = item->id;
            panel->context = u->context_click;
            panel->pin = drop || (keyboard ? u->key_control : pin);
            panel->spot = drop ? (POINT){p->x + (int)u->mx, p->y + (int)u->my} : spot;
            panel->below = (POINT){spot.x, p->y + (int)(y + 34.f*s)};
            p->result = 1;
            p->done = true;
            return;
        }
        if (mine && u->down && !dragged && !b.fly_active &&
            fabsf(u->mx - panel->press_x) + fabsf(u->my - panel->press_y) > 6.f*s)
            fly_begin(item->id, p->x + u->mx, p->y + u->my);
        else if (mine && u->down && dragged) fly_follow(p->x + u->mx, p->y + u->my);
        if (released && dragged) fly_release((float)spot.x, (float)spot.y, 19.f*s);
    }
    if (panel->pressed && u->down && b.fly_held)
        SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_SIZEALL));
    if (u->released) panel->pressed = 0;
}

static void tray_open_panel(int index)
{
    if (!b.tray_hidden || popup_any_open()) return;
    TrayPanel panel = {.rows = b.tray_hidden < 8 ? b.tray_hidden : 8};
    Popup p = {.draw = draw_tray_panel, .ctx = &panel, .anchor = item_rect(&b.el[index]),
               .place = POP_BELOW_CENTER, .flush_anchor = true, .w = 214.f, .h = 2.f*UI_GAP_TIGHT + 34.f*panel.rows,
               .radius = UI_RADIUS_MENU, .first_glass = true, .menubar_surface = true, .separate_context_click = true};
    int result = popup_run(&p);
    for (int i = 0; result == 1 && i < b.tray_n; i++) {
        if (b.tray[i].id != panel.id || !b.tray_panel[i]) continue;
        if (panel.context) tray_mirror_open_context(&b.tray[i], panel.below);
        else if (panel.pin) tray_move(i, true, panel.spot);
        else tray_mirror_invoke(&b.tray[i], panel.below);
        break;
    }
    if (b.fly_held) fly_end();
}

static void tray_context_menu(int index)
{
    tray_mirror_open_context(&b.tray[b.el[index].index], element_below(index));
}

static bool tray_should_refresh(void)
{
    return b.shown && cfg()->mb_tray_apps && !app.fullscreen &&
           (!hiding() || b.reveal > 0.01f);
}

static void CALLBACK tray_native_changed(HWINEVENTHOOK hook, DWORD event, HWND wnd,
                                         LONG object, LONG child, DWORD thread, DWORD time)
{
    (void)child; (void)thread; (void)time;
    if (hook != b.tray_watch || !wnd || !b.tray_shell ||
        (wnd != b.tray_shell && !IsChild(b.tray_shell, wnd)) ||
        !tray_should_refresh()) return;
    if (event != EVENT_OBJECT_CREATE && event != EVENT_OBJECT_DESTROY &&
        event != EVENT_OBJECT_SHOW && event != EVENT_OBJECT_HIDE &&
        event != EVENT_OBJECT_REORDER && event != EVENT_OBJECT_STATECHANGE &&
        event != EVENT_OBJECT_NAMECHANGE && event != EVENT_OBJECT_VALUECHANGE) return;
    if (object == OBJID_CURSOR || object == OBJID_CARET) return;
    if (!b.tray_change_pending) {
        ULONGLONG elapsed = GetTickCount64() - b.tray_changed_at;
        UINT delay = elapsed < 800 ? (UINT)(1000 - elapsed) : 200;
        b.tray_change_pending = SetTimer(b.hwnd, TIMER_TRAY_CHANGE, delay, NULL) != 0;
    }
}

static void tray_watch_stop(void)
{
    if (b.tray_watch) UnhookWinEvent(b.tray_watch);
    b.tray_watch = NULL;
    b.tray_shell = NULL;
    KillTimer(b.hwnd, TIMER_TRAY_CHANGE);
    b.tray_change_pending = false;
    b.tray_changed_at = 0;
}

static void tray_watch_sync(void)
{
    HWND shell = win_taskbar();
    if (shell && shell == b.tray_shell && b.tray_watch) return;
    tray_watch_stop();
    DWORD pid = 0;
    if (shell) GetWindowThreadProcessId(shell, &pid);
    if (!pid) return;
    b.tray_shell = shell;
    b.tray_watch = SetWinEventHook(EVENT_OBJECT_CREATE, EVENT_OBJECT_VALUECHANGE, NULL,
                                   tray_native_changed, pid, 0,
                                   WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
}

static void tray_schedule(void)
{
    bool want = b.shown && cfg()->mb_tray_apps && !app.fullscreen;
    if (want) {
        tray_watch_sync();
        tray_mirror_request(b.hwnd);
        SetTimer(b.hwnd, TIMER_TRAY, 4000, NULL);
    } else {
        KillTimer(b.hwnd, TIMER_TRAY);
        tray_watch_stop();
        bool clear = !cfg()->mb_tray_apps;
        tray_mirror_stop(clear);
        b.tray_hidden = 0;
        if (clear) b.tray_n = 0;
    }
}


void menubar_reveal(void)
{
    if (!b.shown || !hiding() || app.fullscreen) return;
    if (!b.reveal_want) {
        b.reveal_want = true;
        b.need_capture = true;
        app_wake();
    }
    SetTimer(b.hwnd, TIMER_HIDE, 350, NULL);
}

static void hide_check(void)
{
    if (!hiding() || !b.reveal_want) { KillTimer(b.hwnd, TIMER_HIDE); return; }
    POINT pt;
    GetCursorPos(&pt);
    bool over = pt.y <= b.win_y + b.win_h + (int)(6.f * b.s) && pt.x >= b.mon.left && pt.x < b.mon.right;
    if (over || popup_any_open() || b.open >= 0) return;
    b.reveal_want = false;
    KillTimer(b.hwnd, TIMER_HIDE);
    app_wake();
}


static void workspace_move_stop(void)
{
    if (!b.workspace_move_deadline) b.workspace_close_after = false;
    KillTimer(b.hwnd, TIMER_WORKSPACE_MOVE);
    b.workspace_move_deadline = 0;
}

static void workspace_move_step(const WorkspaceSnapshot *snapshot)
{
    if (!b.workspace_move_deadline || snapshot->current < 0) return;
    if (snapshot->count != b.workspace_move_count ||
        GetTickCount64() >= b.workspace_move_deadline) {
        workspace_move_stop();
        return;
    }
    if (snapshot->current != b.workspace_move_expected) return;
    WorkspaceAction action = workspace_action(snapshot->count, snapshot->current, b.workspace_move_target);
    if (action == WORKSPACE_KEEP || action == WORKSPACE_OVERVIEW) {
        workspace_move_stop();
        if (action == WORKSPACE_KEEP && b.workspace_close_after && snapshot->count > 1)
            send_chord(VK_LWIN, VK_CONTROL, VK_F4);
        b.workspace_close_after = false;
        return;
    }
    int direction = action == WORKSPACE_PREVIOUS ? -1 : 1;
    b.workspace_move_expected = snapshot->current + direction;
    b.workspace_move_deadline = GetTickCount64() + 1300;
    send_chord(VK_LWIN, VK_CONTROL, direction < 0 ? VK_LEFT : VK_RIGHT);
}

static void workspace_go(int index, bool close_after)
{
    WorkspaceAction action = workspace_action(b.workspace_count, b.workspace_current, index);
    if (action == WORKSPACE_OVERVIEW) {
        send_chord(VK_LWIN, 0, VK_TAB);
        return;
    }
    if (action == WORKSPACE_KEEP) {
        if (close_after && b.workspace_count > 1) send_chord(VK_LWIN, VK_CONTROL, VK_F4);
        return;
    }
    b.workspace_close_after = close_after;
    b.workspace_move_target = index;
    b.workspace_move_expected = b.workspace_current;
    b.workspace_move_count = b.workspace_count;
    b.workspace_move_deadline = GetTickCount64() + 1300;
    if (SetTimer(b.hwnd, TIMER_WORKSPACE_MOVE, 100, NULL)) workspace_request(b.hwnd, true);
    else workspace_move_stop();
}

static void workspace_click(const El *item, POINT pt)
{
    workspace_move_stop();
    if (item->kind == EL_WORKSPACE_ADD) {
        send_chord(VK_LWIN, VK_CONTROL, 'D');
        return;
    }
    if (item->index >= 0 && b.workspace_count > 1 && b.hot >= 0 && &b.el[b.hot] == item) {
        float bx, by, r;
        workspace_badge(item, (float)b.win_h, &bx, &by, &r);
        float dx = (float)pt.x - bx, dy = (float)pt.y - by;
        if (dx * dx + dy * dy <= (r + 3.f) * (r + 3.f)) {
            workspace_go(item->index, true);
            return;
        }
    }
    workspace_go(item->index, false);
}

static void workspace_context(int index)
{
    workspace_move_stop();
    if (index < 0 || b.workspace_count < 2) return;
    HMENU m = CreatePopupMenu();
    if (!m) return;
    wchar_t label[40];
    if (index == b.workspace_current) wcscpy(label, L"Close this desktop");
    else swprintf(label, ARRAYSIZE(label), L"Close Desktop %d", index + 1);
    AppendMenuW(m, MF_STRING, 1, label);
    POINT p;
    GetCursorPos(&p);
    RECT anchor = {p.x, p.y, p.x + 1, p.y + 1};
    int cmd = menu_track_at(m, anchor, POP_BELOW);
    DestroyMenu(m);
    if (cmd == 1) workspace_go(index, true);
}

static const wchar_t *order_name_of(ElKind kind)
{
    switch (kind) {
    case EL_INPUT: return L"input";
    case EL_STATS: return L"stats";
    case EL_WEATHER: return L"weather";
    case EL_BATTERY: return L"battery";
    case EL_WIFI: return L"wifi";
    case EL_VOLUME: return L"volume";
    case EL_SEARCH: return L"search";
    case EL_CONTROL: return L"control";
    case EL_AI_USAGE: return L"ai";
    case EL_SHELF: return L"shelf";
    case EL_CLIPBOARD: return L"clipboard";
    case EL_TIMER: return L"timer";
    case EL_TRAY_APP: case EL_TRAY_OVERFLOW: return L"tray";
    default: return NULL;
    }
}

static void order_commit(int drag_kind, int target_idx)
{
    const wchar_t *from = order_name_of((ElKind)drag_kind);
    const wchar_t *to = target_idx >= 0 && target_idx < b.nel ? order_name_of(b.el[target_idx].kind) : NULL;
    if (!from || !to || !wcscmp(from, to)) return;
    static const wchar_t *const all[] = {
        L"tray", L"input", L"stats", L"weather", L"battery", L"wifi",
        L"volume", L"search", L"ai", L"control", L"shelf", L"clipboard", L"timer"
    };
    const wchar_t *list[16];
    int n = 0;
    const wchar_t *p = cfg()->mb_order;
    while (*p && n < 16) {
        while (*p == L' ' || *p == L'\t' || *p == L',') p++;
        const wchar_t *start = p;
        while (*p && *p != L',') p++;
        const wchar_t *end = p;
        while (end > start && (end[-1] == L' ' || end[-1] == L'\t')) end--;
        size_t len = (size_t)(end - start);
        for (int j = 0; j < (int)ARRAYSIZE(all); j++) {
            if (len == wcslen(all[j]) && !_wcsnicmp(start, all[j], len)) {
                bool dup = false;
                for (int k = 0; k < n; k++) if (list[k] == all[j]) dup = true;
                if (!dup) list[n++] = all[j];
                break;
            }
        }
    }
    for (int j = 0; j < (int)ARRAYSIZE(all) && n < 16; j++) {
        bool dup = false;
        for (int k = 0; k < n; k++) if (list[k] == all[j]) dup = true;
        if (!dup) list[n++] = all[j];
    }
    int fi = -1, ti = -1;
    for (int i = 0; i < n; i++) {
        if (!wcscmp(list[i], from)) fi = i;
        if (!wcscmp(list[i], to)) ti = i;
    }
    if (fi < 0 || ti < 0 || fi == ti) return;
    const wchar_t *moved = list[fi];
    if (fi < ti) {
        for (int i = fi; i < ti; i++) list[i] = list[i + 1];
        list[ti] = moved;
    } else {
        for (int i = fi; i > ti; i--) list[i] = list[i - 1];
        list[ti] = moved;
    }
    Config next = app.cfg;
    next.mb_order[0] = 0;
    size_t used = 0;
    for (int i = 0; i < n; i++)
        used += (size_t)swprintf(next.mb_order + used, ARRAYSIZE(next.mb_order) - used,
                                 i ? L", %ls" : L"%ls", list[i]);
    app_set_config(&next);
}

static LRESULT CALLBACK bar_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_MOUSEMOVE: {
        if (!b.tracking) {
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, h, 0 };
            TrackMouseEvent(&tme);
            b.tracking = true;
        }
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp), i = hit(x);
        if (b.order_drag >= 0) {
            int best = -1;
            float dist = 1e9f;
            for (int k = 0; k < b.nel; k++) {
                if (!b.el[k].right || b.el[k].w <= 0.f || !order_name_of(b.el[k].kind)) continue;
                float d = fabsf((float)x - b.el[k].x);
                if (d < dist) { dist = d; best = k; }
            }
            if (best != b.order_target) { b.order_target = best; b.dirty = true; app_wake(); }
            SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_SIZEWE));
            return 0;
        }
        if (b.tray_drag) {
            float px = (float)(b.win_x + x), py = (float)(b.y_now + y);
            if (b.fly_held) fly_follow(px, py);
            else if (abs(x - (int)b.tray_press.x) + abs(y - (int)b.tray_press.y) > (int)(6.f*b.s))
                fly_begin(b.tray_drag, px, py);
            if (b.fly_held) {
                SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_SIZEALL));
                if (y >= b.win_h) i = tray_element(EL_TRAY_OVERFLOW, 0);
            }
        }
        if (i != b.hot) { b.hot = i; b.dirty = true; app_wake(); }
        return 0;
    }
    case WM_MOUSELEAVE:
        b.tracking = false;
        b.hot = -1;
        b.dirty = true;
        app_wake();
        return 0;
    case WM_MOUSEWHEEL: {
        POINT pt = { GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (ScreenToClient(h, &pt) && pt.y >= 0 && pt.y < b.win_h) {
            int i = hit(pt.x);
            if (i >= 0 && b.el[i].kind == EL_VOLUME) {
                audio_step_volume(0.02f * (float)GET_WHEEL_DELTA_WPARAM(wp) / WHEEL_DELTA);
                return 0;
            }
        }
        break;
    }
    case WM_LBUTTONDOWN: {
        int x = GET_X_LPARAM(lp), i = hit(x);
        if ((GetKeyState(VK_MENU) & 0x8000) != 0 && i >= 0 && b.el[i].right && order_name_of(b.el[i].kind)) {
            b.order_drag = (int)b.el[i].kind;
            b.order_target = i;
            SetCapture(h);
            b.dirty = true;
            app_wake();
            return 0;
        }
        if (i >= 0 && b.el[i].kind == EL_MEDIA && x >= media_close_x(&b.el[i])-10.f*b.s) dismiss_media();
        else if (i >= 0 && b.el[i].kind == EL_TRAY_APP) {
            b.tray_drag = b.tray[b.el[i].index].id;
            b.tray_press = (POINT){x, GET_Y_LPARAM(lp)};
            SetCapture(h);
        } else if (i >= 0 && b.el[i].kind == EL_TRAY_OVERFLOW) tray_open_panel(i);
        else if (i >= 0 && (b.el[i].kind == EL_WORKSPACE || b.el[i].kind == EL_WORKSPACE_ADD)) workspace_click(&b.el[i], (POINT){GET_X_LPARAM(lp), GET_Y_LPARAM(lp)});
        else open_element(i);
        return 0;
    }
    case WM_CAPTURECHANGED:
        if (b.tray_drag) fly_end();
        b.tray_drag = 0;
        if (b.order_drag >= 0) { b.order_drag = b.order_target = -1; b.dirty = true; app_wake(); }
        return 0;
    case WM_LBUTTONUP: {
        if (b.order_drag >= 0) {
            int drag_kind = b.order_drag, target_idx = b.order_target;
            b.order_drag = b.order_target = -1;
            if (GetCapture() == h) ReleaseCapture();
            order_commit(drag_kind, target_idx);
            b.dirty = true;
            app_wake();
            return 0;
        }
        uint64_t drag = b.tray_drag;
        if (!drag) break;
        b.tray_drag = 0;
        if (GetCapture() == h) ReleaseCapture();
        int x = GET_X_LPARAM(lp), y = GET_Y_LPARAM(lp), target = hit(x);
        for (int i = 0; i < b.tray_n; i++) {
            if (b.tray[i].id != drag || b.tray_panel[i]) continue;
            bool same = target >= 0 && b.el[target].kind == EL_TRAY_APP && b.el[target].index == i;
            POINT at = {b.win_x + x, b.y_now + y};
            if ((target >= 0 && b.el[target].kind == EL_TRAY_OVERFLOW && y >= 0 && y < b.win_h) ||
                (y >= b.win_h && y < b.win_h + 96.f*b.s && x >= 0 && x < b.cv.w) ||
                (same && (wp & MK_CONTROL))) tray_move(i, false, at);
            else if (b.fly_held) {
                int own = tray_element(EL_TRAY_APP, i);
                if (own < 0) fly_end();
                else {
                    POINT home = element_center(own);
                    fly_release((float)home.x, (float)home.y, tray_icon_size());
                }
            } else if (same && y >= 0 && y < b.win_h) tray_mirror_invoke(&b.tray[i], element_below(target));
            break;
        }
        if (b.fly_held) fly_end();
        return 0;
    }
    case WM_RBUTTONUP: {
        int index = hit(GET_X_LPARAM(lp));
        if (index >= 0 && b.el[index].kind == EL_MEDIA) dismiss_media();
        else if (index >= 0 && b.el[index].kind == EL_STATS) stats_context_menu(index);
        else if (index >= 0 && b.el[index].kind == EL_TRAY_APP) tray_context_menu(index);
        else if (index >= 0 && b.el[index].kind == EL_TRAY_OVERFLOW) return 0;
        else if (index >= 0 && b.el[index].kind == EL_WORKSPACE) workspace_context(b.el[index].index);
        else if (index >= 0 && b.el[index].kind == EL_NOTICE) {
            PopupBar bar = { b.hwnd, bar_hit, NULL, index };
            int next = notice_center(item_rect(&b.el[index]), false, &bar);
            if (next >= 0) open_element(next);
        }
        else if (index >= 0 && b.el[index].kind == EL_SHELF) {
            if (shelf_count() > 0) { shelf_clear(); rebuild(); }
            else open_element(index);
        }
        else if (index >= 0 && b.el[index].kind == EL_APPNAME) open_element(index);
        else if (index >= 0 && (b.el[index].kind == EL_CLOCK || b.el[index].kind == EL_DATE ||
                                b.el[index].kind == EL_DATE_SOLAR)) settings_open_group(GROUP_WEATHER);
        else if (b.nel && b.el[0].kind == EL_SYSTEM) open_element(0);
        return 0;
    }
    case WM_DROPFILES: {
        HDROP drop = (HDROP)wp;
        int added = shelf_add_drop(drop);
        DragFinish(drop);
        rebuild();
        if (added > 0) {
            for (int i = 0; i < b.nel; i++)
                if (b.el[i].kind == EL_SHELF) {
                    PopupBar bar = { b.hwnd, bar_hit, NULL, i };
                    int next = shelf_open(item_rect(&b.el[i]), &bar);
                    if (next >= 0) open_element(next);
                    rebuild();
                    break;
                }
        }
        return 0;
    }
    case WM_AI_USAGE_CHANGED:
        if (b.shown && cfg()->mb_ai_usage) {
            ai_usage_snapshot(&b.ai);
            b.log_layout = true;
            rebuild();
            if (wp && cfg()->mb_ai_sound)
                MessageBeep((wp & AI_QUOTA_LOW) ? MB_ICONEXCLAMATION : MB_ICONINFORMATION);
            app_wake();
        }
        return 0;
    case WM_APP_MENUS:
        if (b.shown && (HWND)wp == b.fg) {
            b.hot = -1;
            b.log_layout = true;
            rebuild();
            app_wake();
        }
        return 0;
    case WM_NOTICE_SNAPSHOT:
        notice_snapshot_changed();
        if (b.shown) { b.dirty = true; app_wake(); }
        return 0;
    case WM_MEDIA_CHANGED:
        if (b.shown && cfg()->mb_now_playing && !app.fullscreen) {
            MediaState next;
            media_state(&next);
            bool had_media = b.media_want;
            bool title_changed = wcscmp(b.media.title, next.title) != 0;
            b.media_want = next.bar_visible && next.track && next.track != b.media_dismissed;
            if (b.media_want) {
                if (next.track != b.media.track) b.media_title_since = title_clock_ms();
                b.media = next;
            }
            if (had_media != b.media_want) trace("media: menu bar item %s", b.media_want ? "shown" : "hidden");
            if ((!had_media || title_changed) && b.media_want) { b.log_layout = true; rebuild(); }
            else if (had_media || b.media_want) b.dirty = true;
            if (b.dirty) app_wake();
        }
        return 0;
    case WM_TRAY_MIRROR:
        if (wp && b.shown && cfg()->mb_tray_apps && !app.fullscreen) {
            bool layout_changed;
            b.tray_n = tray_mirror_snapshot(b.tray, b.tray_n, &layout_changed);
            if (layout_changed) {
                if (!b.tray_path[0]) app_data_path(L"tray.ini", b.tray_path);
                for (int i = 0; i < b.tray_n; i++) {
                    TrayMirrorEntry *item = &b.tray[i];
                    wchar_t fallback[32];
                    b.tray_pref[i] = (int)GetPrivateProfileIntW(L"Placement", tray_key(item, fallback),
                                                                TRAY_AUTO, b.tray_path);
                }
                b.hot = -1;
                b.log_layout = true;
                rebuild();
            } else b.dirty = true;
            app_wake();
        }
        if (lp) MessageBeep(MB_ICONINFORMATION);
        return 0;
    case WM_APP_VOLUME: {
        float volume;
        memcpy(&volume, &wp, sizeof volume);
        if (cfg()->mb_volume) menubar_volume_changed(volume, lp != 0);
        return 0;
    }
    case WM_APP_WORKSPACE: {
        WorkspaceSnapshot snapshot;
        AcquireSRWLockShared(&workspace_lock);
        bool valid = workspace_job.target == h && workspace_job.generation == (unsigned)wp;
        snapshot = workspace_job.snapshot;
        ReleaseSRWLockShared(&workspace_lock);
        if (!valid || !b.shown || !cfg()->mb_workspaces || app.fullscreen) return 0;
        workspace_move_step(&snapshot);
        if (workspace_apply(&snapshot)) {
            b.hot = -1;
            b.log_layout = true;
            rebuild();
            app_wake();
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_MEDIA_TITLE) {
            KillTimer(h, TIMER_MEDIA_TITLE);
            b.media_title_timer = false;
            if (b.media_want) { b.dirty = true; app_wake(); }
        } else if (wp == TIMER_AI_USAGE) {
            ai_usage_request(false);
            b.dirty = true;
            app_wake();
        } else if (wp == TIMER_WORKSPACE_MOVE) {
            if (!b.shown || !cfg()->mb_workspaces || app.fullscreen ||
                GetTickCount64() >= b.workspace_move_deadline) workspace_move_stop();
            else workspace_request(b.hwnd, true);
        } else if (wp == TIMER_TRAY_CHANGE) {
            KillTimer(h, TIMER_TRAY_CHANGE);
            b.tray_change_pending = false;
            if (tray_should_refresh() && b.tray_shell) {
                b.tray_changed_at = GetTickCount64();
                tray_mirror_request(b.hwnd);
            }
        } else if (wp == TIMER_TRAY) {
            if (tray_should_refresh()) {
                tray_watch_sync();
                tray_mirror_request(b.hwnd);
            }
        } else if (wp == TIMER_LANGUAGE) {
            KillTimer(h, wp);
            language_check();
        } else if (wp == TIMER_TICK) {
            KillTimer(h, wp);
            notice_focus_tick();
            timer_panel_tick();
            if (app.fullscreen) {
                schedule_tick();
                return 0;
            }
            language_check();
            refresh_facts(false);
            schedule_tick();
        } else if (wp == TIMER_WEATHER) {
            weather_check(true);
        } else if (wp == TIMER_HIDE) {
            hide_check();
        }
        return 0;
    case WM_APP_APPBAR:
        if (wp == ABN_POSCHANGED) place();
        return 0;
    case WM_DPICHANGED:
        PostMessageW(h, WM_APP_SCALE, 0, 0);
        return 0;
    case WM_APP_SCALE:
        place();
        app_wake();
        return 0;
    case WM_CLOSE:
        app_quit();
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

bool menubar_frame(float dt, bool dock_sliding)
{
    if (!b.shown) return false;
    bool redraw = b.dirty || b.need_capture || b.nslide;
    b.dirty = false;
    pill_step(dt);
    if (system_icon_moving()) system_icon_step(dt);
    if (cfg()->mb_volume && b.volume_drawn != b.volume) {
        b.volume_drawn = sound_motion(b.volume_drawn, b.volume, dt, false);
        b.dirty = true;
    }
    bool moving = b.dirty;
    b.dirty = redraw;
    if (notice_badge_busy()) { notice_badge_frame(dt); b.dirty = true; }
    float target_media = b.media_want ? 1.f : 0.f;
    if (b.media_amount != target_media) {
        float time = popup_slide_seconds();
        if (time > 0.f) animate(&b.media_amount, &b.media_velocity, target_media, dt, time, false);
        else { b.media_amount = target_media; b.media_velocity = 0.f; }
        if (!b.media_amount) { b.log_layout = true; rebuild(); }
        else b.dirty = true;
    }
    if (hiding()) {
        float target = b.reveal_want ? 1.f : 0.f;
        if (fabsf(b.reveal - target) > 0.001f) {
            if (system_reduces_motion()) b.reveal = target;
            else animate(&b.reveal, &b.reveal_v, target, dt, 0.22f, false);
            int y = current_y();
            if (y != b.y_now) {
                b.y_now = y;
                b.dirty = true;
                place_backdrop();
            }
        }
    }
    if (b.nslide) slide_step(dt);
    if (b.fly_active) fly_step(dt);
    if (b.need_capture) {
        if (!hide_defer_capture(dock_sliding, false, bar_has_glass())) capture_background();
    }
    b.moving_only = moving && !b.dirty;
    if (b.dirty || moving || (media_title_scrolling() && !render_title())) render();
    b.moving_only = false;
    return false;
}

void menubar_preview_refresh(bool layout, bool blur)
{
    if (!b.shown) return;
    if (layout) rebuild();
    if (blur && captured_style(app_surface_style(cfg()->mb_style))) b.need_capture = true;
    b.dirty = true;
    app_wake();
}

void menubar_system_changed(void)
{
    if (!b.shown) return;
    b.device_poll = 0;
    refresh_facts(false);
}

void menubar_background_changed(void)
{
    if (!b.shown || !captured_style(app_surface_style(cfg()->mb_style))) return;
    b.need_capture = true;
}

UINT menubar_glass_poll(UINT base, ULONGLONG now)
{
    if (!b.shown || app.fullscreen || !captured_style(app_surface_style(cfg()->mb_style)) ||
        popup_covers(b.hwnd) || (hiding() && b.reveal <= 0.01f)) return 0;
    if (glass_due(&b.glass, base, now)) b.need_capture = true;
    return glass_period_for(&b.glass, base);
}

void menubar_theme_changed(void)
{
    b.bd_kind = -1;
    if (b.shown) place();
}

void menubar_fullscreen_changed(void)
{
    if (!b.shown) return;
    media_watch_menubar(!app.fullscreen && cfg()->mb_now_playing ? b.hwnd : NULL);
    if (app.fullscreen) {
        b.media_want = false;
        b.media_amount = b.media_velocity = 0.f;
    }
    tray_schedule();
    if (app.fullscreen) {
        workspace_request(NULL, false);
        KillTimer(b.hwnd, TIMER_TICK);
        schedule_tick();
        KillTimer(b.hwnd, TIMER_AI_USAGE);
        ShowWindow(b.hwnd, SW_HIDE);
        ShowWindow(b.backdrop, SW_HIDE);
    } else {
        ShowWindow(b.hwnd, SW_SHOWNOACTIVATE);
        menubar_apply();
    }
}

void menubar_foreground_changed(HWND fg)
{
    if (!b.hwnd) return;
    if (!fg || app_owns(fg)) return;
    wchar_t cls[64] = L"";
    GetClassNameW(fg, cls, 64);
    if (window_is_taskbar(fg) || !_wcsicmp(cls, L"Windows.UI.Core.CoreWindow")) return;
    b.fg = fg;
    if (b.shown && cfg()->mb_workspaces && !app.fullscreen) workspace_request(b.hwnd, true);
    wchar_t exe[MAX_PATH] = L"";
    if (window_is_desktop(fg)) wcscpy(b.app_name, L"Desktop");
    else {
        window_process_path(fg, exe, MAX_PATH);
        app_name_of(fg, exe, b.app_name, 128);
    }
    refresh_app_icon(exe);
    if (b.shown && cfg()->mb_app_menus && !app.fullscreen && !window_is_desktop(fg) && !app_menu())
        app_menus_request(fg, b.hwnd, WM_APP_MENUS);
    read_lang(b.lang, ARRAYSIZE(b.lang), b.country);
    if (b.shown) {
        b.log_layout = true;
        rebuild();
        app_wake();
    }
}

void menubar_apply(void)
{
    if (!b.hwnd) return;
    bool want = cfg()->mb_enabled;
    bool usage = want && cfg()->mb_ai_usage;
    ai_usage_watch(usage ? b.hwnd : NULL);
    if (usage) {
        ai_usage_snapshot(&b.ai);
        ai_usage_request(false);
        SetTimer(b.hwnd, TIMER_AI_USAGE, 60000, NULL);
    } else KillTimer(b.hwnd, TIMER_AI_USAGE);
    media_watch_menubar(want && cfg()->mb_now_playing && !app.fullscreen ? b.hwnd : NULL);
    if (!want || !cfg()->mb_now_playing) {
        b.media_want = false;
        b.media_amount = b.media_velocity = 0.f;
    }
    if (want != b.shown) {
        b.shown = want;
        if (want) {
            ShowWindow(b.hwnd, SW_SHOWNOACTIVATE);
        } else {
            ShowWindow(b.hwnd, SW_HIDE);
            ShowWindow(b.backdrop, SW_HIDE);
            appbar_set(false);
            tray_schedule();
            workspace_request(NULL, false);
            glass_free(&b.glass);
            return;
        }
    }
    if (!b.shown) return;
    tray_schedule();
    if (!cfg()->mb_app_icon) refresh_app_icon(L"");
    else if (!b.app_icon_source[0] && b.fg && !window_is_desktop(b.fg)) {
        wchar_t exe[MAX_PATH];
        window_process_path(b.fg, exe, MAX_PATH);
        refresh_app_icon(exe);
    }
    refresh_facts(true);
    place();
    schedule_tick();
    weather_check(false);
}

static void shelf_bar_hover(POINT screen)
{
    (void)screen;
    if (!shelf_dragging()) {
        shelf_set_hover(true);
        rebuild();
        app_wake();
    }
}

static void shelf_bar_leave(void)
{
    if (shelf_dragging()) {
        shelf_set_hover(false);
        rebuild();
        app_wake();
    }
}

bool menubar_create(void)
{
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.hInstance = app.inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpfnWndProc = bar_proc;
    wc.lpszClassName = L"DockMenuBar";
    RegisterClassExW(&wc);

    b.hot = b.open = -1;
    b.order_drag = b.order_target = -1;
    b.bd_kind = -1;
    b.battery = -1;
    b.workspace_current = -1;
    b.weather_code = -1;
    b.reveal = 1.f;
    b.reveal_want = true;
    b.system_click = 1.f;
    RECT mon;
    display_area(&mon, NULL);
    b.backdrop = win_backdrop(L"DockMenuBarBackdrop", mon.left, mon.top);
    b.hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                             L"DockMenuBar", APP_NAME L" Menu Bar", WS_POPUP, mon.left, mon.top, 1, 1,
                             b.backdrop, NULL, app.inst, NULL);
    if (!b.hwnd || !b.backdrop) return false;
    notice_listen(b.hwnd);
    drop_target_register(b.hwnd, shelf_bar_hover, shelf_bar_leave);
    language_check();
    INITCOMMONCONTROLSEX controls = {sizeof controls, ICC_WIN95_CLASSES};
    if (InitCommonControlsEx(&controls)) {
        b.tray_tip = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW, NULL,
                                     WS_POPUP | TTS_NOPREFIX, CW_USEDEFAULT, CW_USEDEFAULT,
                                     CW_USEDEFAULT, CW_USEDEFAULT, b.hwnd, NULL, app.inst, NULL);
        if (b.tray_tip) {
            TOOLINFOW tool = {.cbSize = sizeof tool, .uFlags = TTF_SUBCLASS, .hwnd = b.hwnd,
                              .uId = 1, .lpszText = L"Hidden tray icons"};
            SetRectEmpty(&b.tray_tip_rect);
            if (!SendMessageW(b.tray_tip, TTM_ADDTOOLW, 0, (LPARAM)&tool)) {
                DestroyWindow(b.tray_tip);
                b.tray_tip = NULL;
            }
        }
    }
    set_window_plain(b.backdrop);
    trace("menubar: windows made, font %ls, icons %d", ui_font(), ui_icon_font() != NULL);
    menubar_foreground_changed(app.last_app);
    menubar_apply();
    radio_refresh();
    trace("menubar: shown %d, appbar %d, %dx%d", (int)b.shown, (int)b.appbar, b.win_w, b.win_h);
    return true;
}

void menubar_destroy(void)
{
    if (!b.hwnd) return;
    ai_usage_watch(NULL);
    media_watch_menubar(NULL);
    tray_watch_stop();
    audio_watch(NULL, 0);
    tray_mirror_stop(true);
    workspace_request(NULL, false);
    appbar_set(false);
    drop_target_revoke(b.hwnd);
    free_elements();
    icon_free(&b.app_icon);
    for (int i = 0; i < (int)ARRAYSIZE(workspace_icons); i++) icon_free(&workspace_icons[i].mips);
    glass_free(&b.glass);
    canvas_free(&b.cv);
    image_free(&b.bands);
    image_free(&b.title.under);
    if (b.tray_tip) DestroyWindow(b.tray_tip);
    b.tray_tip = NULL;
    if (b.fly_hwnd) DestroyWindow(b.fly_hwnd);
    b.fly_hwnd = NULL;
    canvas_free(&b.fly_cv);
    DestroyWindow(b.hwnd);
    DestroyWindow(b.backdrop);
    b.hwnd = b.backdrop = NULL;
}
