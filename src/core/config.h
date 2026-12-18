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

enum { STYLE_GLASS = 0, STYLE_FROSTED, STYLE_BLUR, STYLE_ACRYLIC, STYLE_SOLID };
enum { THEME_AUTO = 0, THEME_LIGHT, THEME_DARK };
enum { POS_BOTTOM = 0, POS_LEFT, POS_RIGHT };
enum { CURVE_COSINE = 0, CURVE_GAUSSIAN, CURVE_LINEAR };
enum { EASE_SMOOTH = 0, EASE_SPRING };

typedef struct Config {
    /* appearance */
    int   style, theme, position;
    float icon_size, spacing, margin, roundness;
    float tint, blur, refraction, highlight, shadow;
    bool  icon_shadow, labels, indicators;
    /* magnification */
    bool  magnify;
    float max_size, magnify_range, magnify_speed;
    int   magnify_curve, easing;
    /* animation */
    bool  bounce;
    float bounce_height, bounce_duration, bounce_count, fade_speed, hide_speed;
    /* behaviour */
    bool  autohide, show_running, reserve_space, hide_on_fullscreen;
    float hide_delay, show_recent, glass_refresh;
    /* menu bar */
    bool  mb_enabled, mb_seconds, mb_date, mb_battery, mb_app_menus;
    float mb_height;
    int   mb_style;
} Config;

/* ---------- schema ---------- */

typedef enum { SET_FLOAT, SET_BOOL, SET_ENUM } SettingType;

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

enum { GROUP_LOOK = 0, GROUP_GLASS, GROUP_MAGNIFY, GROUP_ANIM, GROUP_BEHAVIOUR, GROUP_MENUBAR, GROUP_COUNT };
extern const wchar_t *const kGroupTitles[GROUP_COUNT];

extern const Setting kSettings[];
extern const int     kSettingCount;

float setting_get(const Config *c, const Setting *s);
void  setting_put(Config *c, const Setting *s, float v);
/* value as written to dock.ini */
void  setting_format(const Config *c, const Setting *s, wchar_t *out, int cap);

/* ---------- apps ---------- */

typedef struct AppEntry {
    int     entry;            /* index among the [apps] entries in the file */
    bool    separator;
    wchar_t path[PATH_CAP];   /* environment variables expanded */
    wchar_t label[128];
    wchar_t args[512];
} AppEntry;

void config_defaults(Config *c);
/* load settings and pinned apps; apps that do not exist on this PC are skipped */
bool config_load(const wchar_t *file, Config *c, AppEntry *apps, int *napps, int cap);
bool config_write_default(const wchar_t *file);

/* in-place edits */
bool config_save(const wchar_t *file, const Config *c);              /* every setting */
bool config_set(const wchar_t *file, const char *section, const char *key, const wchar_t *value);
bool config_pin(const wchar_t *file, const wchar_t *path);
bool config_unpin(const wchar_t *file, const wchar_t *path);
/* reorder [apps]: entries[] are file entry indices (AppEntry.entry) in their
   new order; they are put back into the same set of slots, other lines stay */
bool config_reorder(const wchar_t *file, const int *entries, int n);

#endif
