#ifndef DOCK_CONFIG_H
#define DOCK_CONFIG_H

#include "common.h"
#include "render/appearance.h"

enum { POS_BOTTOM = 0, POS_LEFT, POS_RIGHT };
enum { CURVE_COSINE = 0, CURVE_GAUSSIAN, CURVE_LINEAR };
enum { EASE_SMOOTH = 0, EASE_SPRING, EASE_FLUID };
enum { ICONS_ORIGINAL = 0, ICONS_COLOUR, ICONS_DARK, ICONS_TINTED };
enum { MINIMIZE_NONE = 0, MINIMIZE_SCALE, MINIMIZE_GENIE };
enum { ALT_TAB_WINDOWS = 0, ALT_TAB_APPS };
enum { CORNER_NONE = 0, CORNER_LAUNCHPAD, CORNER_DESKTOP, CORNER_TASKVIEW, CORNER_CONTROL, CORNER_LOCK, CORNER_SCREENSAVER };

typedef struct Config {
    int   style, theme, position;
    wchar_t monitor[CCHDEVICENAME];
    float icon_size, spacing, margin, roundness, label_gap;
    float tint, blur, refraction, highlight, shadow;
    wchar_t accent_color[8];
    bool  icon_shadow, labels, indicators, minimized_windows, follow_pointer, bin_last, auto_separator;
    int   icon_tiles;
    int   zoom_trigger;
    bool  fast_popups, mb_app_icon;
    bool  magnify;
    float max_size, magnify_range, magnify_speed;
    int   magnify_curve, easing, frame_rate;
    bool  bounce;
    int   minimize_effect;
    float bounce_height, bounce_duration, bounce_count, fade_speed, hide_speed;
    bool  drive_notices, autohide, intellihide, show_running, reserve_space, hide_on_fullscreen;
    bool  windows_taskbar_autohide, windows_taskbar_hide;
    float hide_delay, glass_refresh;
    int notice_position, notice_direction;
    bool notice_sound, notice_replace;
    bool  mb_enabled, mb_seconds, mb_date, mb_battery, mb_app_menus, mb_accessory_battery;
    float mb_height, mb_top;
    int   mb_style, mb_calendar, mb_date_format, mb_clock_mode, mb_date_digits, mb_contrast, mb_shape, mb_system_icon, calendar_grid;
    int   mb_clock_position, mb_weather_position;
    bool  mb_workspaces;
    bool  mb_clock, mb_weekday, mb_system, mb_app_name, mb_input, mb_input_name, mb_wifi, mb_volume, mb_search, mb_control;
    bool  mb_volume_feedback, mb_solar_words, mb_reserve_space, mb_now_playing, mb_ai_usage, mb_ai_sound, mb_ai_providers[4];
    bool  mb_tray_apps, mb_shelf, mb_clipboard, mb_timer;
    float mb_gap, mb_group_gap, mb_tray_limit, mb_tray_gap, mb_clipboard_rows;
    wchar_t mb_order[192];
    wchar_t mb_date_template[96], mb_solar_template[96], mb_date_color[8];
    float mb_text;
    bool  mb_autohide;
    wchar_t font[64];
    bool  font_quality, font_bold;
    float font_scale;
    bool  weather;
    wchar_t weather_place[96];
    float weather_lat, weather_lon;
    int   weather_units;
    int   calendar2;
    bool  previews, preview_peek, scroll_cycle, launchpad_icon, launchpad_floating;
    float preview_delay;
    bool  alt_tab, alt_tab_previews;
    float alt_tab_delay;
    int   alt_tab_mode, alt_tab_scope;
    bool  osd_indicators;
    int   corner_tl, corner_tr, corner_bl, corner_br;
    wchar_t lp_folders[1024], lp_game_folders[1024], lp_group_names[2][40];
    wchar_t vscode_projects[MAX_PATH];
    float popup_speed;
    float lp_speed, lp_width, lp_height;
    bool  st_menubar, st_colors, st_cpu, st_ram, st_gpu, st_disk, st_net;
    int   st_style;
    int   st_display[4], st_net_mode;
    int   st_marker[2];
    wchar_t st_color[6][8];
    bool  st_gpu_temp;
    float st_interval;
    bool  sr_enabled, sr_hidden, sr_windows_key, sr_quicklook;
    int   sr_hotkey;
    int   sr_scope;
    wchar_t sr_exclude[1024];
    bool  legacy_file;
} Config;


enum { SYSTEM_ICON_DOT, SYSTEM_ICON_WINDOWS, SYSTEM_ICON_APPLE };

typedef enum { SET_FLOAT, SET_BOOL, SET_ENUM, SET_TEXT } SettingType;

typedef struct Setting {
    const char    *section;
    const char    *key;
    const char    *alias;
    SettingType    type;
    size_t         offset;
    float          def, lo, hi, step;
    const char    *unit;
    const char    *names;
    const wchar_t *labels;
    const wchar_t *title;
    int            group;
} Setting;

enum { GROUP_LOOK = 0, GROUP_GLASS, GROUP_MAGNIFY, GROUP_ANIM, GROUP_BEHAVIOUR, GROUP_MENUBAR, GROUP_WEATHER,
       GROUP_CORNERS, GROUP_APPS, GROUP_LAUNCHPAD, GROUP_STATS, GROUP_SEARCH, GROUP_COUNT };
extern const wchar_t *const kGroupTitles[GROUP_COUNT];

extern const Setting kSettings[];
extern const int     kSettingCount;

bool  setting_applies(const Config *c, const Setting *s);
float setting_get(const Config *c, const Setting *s);
void  setting_put(Config *c, const Setting *s, float v);
const wchar_t *setting_text(const Config *c, const Setting *s);
void  setting_put_text(Config *c, const Setting *s, const wchar_t *v);


typedef struct AppEntry {
    int     entry;
    bool    separator;
    wchar_t path[PATH_CAP];
    wchar_t label[128];
    wchar_t args[512];
    wchar_t icon_file[MAX_PATH];
} AppEntry;

bool config_color(const wchar_t *text, COLORREF *out);
void config_defaults(Config *c);
bool config_load(const wchar_t *file, Config *c, AppEntry *apps, int *napps, int cap);
bool config_write_default(const wchar_t *file);

bool config_set_launchpad_size(const wchar_t *file, Config *cfg, float w, float h, unsigned axes);
bool config_save(const wchar_t *file, const Config *c);
bool config_set(const wchar_t *file, const char *section, const char *key, const wchar_t *value);
bool config_set_many(const wchar_t *file, const char *section, const char *const *keys,
                     const wchar_t *const *values, int count);
typedef void (*ConfigSectionEntry)(void *ctx, const char *key, const char *value);
void config_read_section(const wchar_t *file, const char *section, ConfigSectionEntry entry, void *ctx);
bool config_has_place(const Config *c);
bool config_pin(const wchar_t *file, const wchar_t *path);
bool config_unpin(const wchar_t *file, const wchar_t *path);
bool config_separator(const wchar_t *file, int entry, bool remove);
bool config_set_app_icon(const wchar_t *file, int entry, const wchar_t *path, const wchar_t *icon);
bool config_reorder(const wchar_t *file, const int *entries, int n);

#endif
