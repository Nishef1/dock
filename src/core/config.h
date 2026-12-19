/*
 * config.h - every user setting, described once in a schema table that the
 * INI loader, the INI writer and the settings window all share.
 *
 * Settings live in a UTF-8 dock.ini next to the exe (or in %APPDATA%\LiteDock).
 * Parsing uses inih; writes edit the file in place and keep the user's comments.
 */
#ifndef LITEDOCK_CONFIG_H
#define LITEDOCK_CONFIG_H

#include "common.h"

enum { STYLE_GLASS = 0, STYLE_FROSTED, STYLE_BLUR, STYLE_ACRYLIC, STYLE_SOLID, STYLE_CLEAR };
enum { THEME_AUTO = 0, THEME_LIGHT, THEME_DARK };
enum { POS_BOTTOM = 0, POS_LEFT, POS_RIGHT };
enum { CURVE_COSINE = 0, CURVE_GAUSSIAN, CURVE_LINEAR };
enum { EASE_SMOOTH = 0, EASE_SPRING };
enum { CORNER_NONE = 0, CORNER_LAUNCHPAD, CORNER_DESKTOP, CORNER_TASKVIEW, CORNER_CONTROL, CORNER_LOCK, CORNER_SCREENSAVER };

typedef struct Config {
    /* appearance */
    int   style, theme, position;
    wchar_t monitor[CCHDEVICENAME];
    float icon_size, spacing, margin, roundness;
    float tint, blur, refraction, highlight, shadow;
    bool  icon_shadow, labels, indicators, icon_tiles, bin_last, auto_separator;
    int   zoom_trigger;
    bool  fast_popups, mb_app_icon;
    /* magnification */
    bool  magnify;
    float max_size, magnify_range, magnify_speed;
    int   magnify_curve, easing;
    /* animation */
    bool  bounce;
    float bounce_height, bounce_duration, bounce_count, fade_speed, hide_speed;
    /* behaviour */
    bool  drive_notices, autohide, intellihide, show_running, reserve_space, hide_on_fullscreen;
    float hide_delay, glass_refresh;
    /* menu bar */
    bool  mb_enabled, mb_seconds, mb_date, mb_battery, mb_app_menus;
    float mb_height;
    int   mb_style, mb_calendar, mb_date_format, mb_clock_mode, mb_date_digits, mb_contrast, calendar_grid;
    bool  mb_clock, mb_weekday, mb_system, mb_app_name, mb_input, mb_input_name, mb_wifi, mb_volume, mb_search, mb_control;
    bool  mb_volume_feedback, mb_solar_words, mb_reserve_space;
    bool  mb_tray_apps;
    float mb_gap, mb_tray_limit, mb_tray_gap;
    wchar_t mb_order[192];
    wchar_t mb_date_template[96], mb_solar_template[96], mb_date_color[8];
    float mb_text;           /* menu bar text size, px at 100% */
    bool  mb_autohide;
    /* text */
    wchar_t font[64];        /* "auto" or a font family */
    /* menu bar extras */
    bool  weather;
    wchar_t weather_place[96];
    float weather_lat, weather_lon;
    int   weather_units;     /* 0 celsius, 1 fahrenheit */
    int   calendar2;         /* second calendar in the clock panel: 0 none, 1 Persian */
    /* dock extras */
    bool  previews, preview_peek, scroll_cycle, launchpad_icon, launchpad_floating;
    float preview_delay;
    int   corner_tl, corner_tr, corner_bl, corner_br;   /* hot corner actions */
    wchar_t lp_folders[1024];/* Launchpad: extra folders, ';' separated */
    float popup_speed;       /* menus and panels open in, ms */
    float lp_speed;          /* Launchpad pages slide in, ms */
    /* usage monitor */
    bool  st_menubar, st_colors, st_cpu, st_ram, st_gpu, st_disk, st_net;
    int   st_style;          /* default metric format */
    int   st_display[4], st_net_mode;
    int   st_marker[2];
    wchar_t st_color[6][8];  /* CPU, RAM, GPU, disk, network, temperature */
    bool  st_gpu_temp;
    float st_interval;       /* ms between readings */
    /* search */
    bool  sr_enabled, sr_hidden;
    int   sr_hotkey;         /* 0 alt+space, 1 ctrl+space, 2 ctrl+alt+space, 3 none */
    int   sr_scope;          /* 0 every drive, 1 only your folders */
    wchar_t sr_exclude[1024];/* folder names or paths to skip, '|' separated */
    /* not a setting: the file used old key names and should be rewritten */
    bool  legacy_file;
} Config;

/* ---------- schema ---------- */

typedef enum { SET_FLOAT, SET_BOOL, SET_ENUM, SET_TEXT } SettingType;
/* SET_TEXT: offset is a wchar_t array, `hi` its capacity in characters */

typedef struct Setting {
    const char    *section;   /* "dock" or "menubar"                       */
    const char    *key;       /* key in dock.ini                           */
    const char    *alias;     /* older key name still accepted, or NULL    */
    SettingType    type;
    size_t         offset;    /* into Config                               */
    float          def, lo, hi, step;
    const char    *unit;      /* "px", "ms", "%", "" for the settings UI   */
    const char    *names;     /* enum values, '|' separated (ini spelling) */
    const wchar_t *labels;    /* enum values as shown, '|' separated       */
    const wchar_t *title;     /* label in the settings window              */
    int            group;     /* settings window section                   */
} Setting;

enum { GROUP_LOOK = 0, GROUP_GLASS, GROUP_MAGNIFY, GROUP_ANIM, GROUP_BEHAVIOUR, GROUP_MENUBAR, GROUP_WEATHER,
       GROUP_CORNERS, GROUP_APPS, GROUP_LAUNCHPAD, GROUP_STATS, GROUP_SEARCH, GROUP_COUNT };
extern const wchar_t *const kGroupTitles[GROUP_COUNT];

extern const Setting kSettings[];
extern const int     kSettingCount;

float setting_get(const Config *c, const Setting *s);
void  setting_put(Config *c, const Setting *s, float v);
/* value as written to dock.ini */
/* SET_TEXT values */
const wchar_t *setting_text(const Config *c, const Setting *s);
void  setting_put_text(Config *c, const Setting *s, const wchar_t *v);
void  setting_format(const Config *c, const Setting *s, wchar_t *out, int cap);

/* ---------- apps ---------- */

typedef struct AppEntry {
    int     entry;            /* index among the [apps] entries in the file */
    bool    separator;
    wchar_t path[PATH_CAP];   /* environment variables expanded */
    wchar_t label[128];
    wchar_t args[512];
    wchar_t icon_file[MAX_PATH];
} AppEntry;

bool config_color(const wchar_t *text, COLORREF *out);
void config_defaults(Config *c);
/* load settings and pinned apps; apps that do not exist on this PC are skipped */
bool config_load(const wchar_t *file, Config *c, AppEntry *apps, int *napps, int cap);
bool config_write_default(const wchar_t *file);

/* in-place edits */
bool config_save(const wchar_t *file, const Config *c);              /* every setting */
bool config_set(const wchar_t *file, const char *section, const char *key, const wchar_t *value);
bool config_pin(const wchar_t *file, const wchar_t *path);
bool config_unpin(const wchar_t *file, const wchar_t *path);
bool config_separator(const wchar_t *file, int entry, bool remove);
bool config_set_app_icon(const wchar_t *file, int entry, const wchar_t *path, const wchar_t *icon);
/* reorder [apps]: entries[] are file entry indices (AppEntry.entry) in their
   new order; they are put back into the same set of slots, other lines stay */
bool config_reorder(const wchar_t *file, const int *entries, int n);

#endif
