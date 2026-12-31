#include "config.h"
#include "platform.h"
#include "ui/menu_geometry.h"
#include <ini.h>
#include <ctype.h>
#include <math.h>
#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

#define OFF(f) offsetof(Config, f)
#define CORNERN "none|launchpad|desktop|taskview|controlcenter|lock|screensaver"
#define CORNERL L"Nothing|Launchpad|Show the desktop|Task View|Control Center|Lock the screen|Start the screen saver"

#define METRIC_MODE(i,key,label) \
    { "stats", key "_display", NULL, SET_ENUM, OFF(st_display[i]), 0, 0, 6, 1, "", \
      "default|percent|amount|both|bar|meter|graph", L"Default|Percent|Amount|Percent and amount|Bar|Percent in meter|History graph", label, GROUP_STATS }
#define METRIC_COLOR(i,key,label) \
    { "stats", key "_color", NULL, SET_TEXT, OFF(st_color[i]), 0, 0, 8, 0, "", "", NULL, label, GROUP_STATS }

const wchar_t *const kGroupTitles[GROUP_COUNT] = {
    L"Appearance", L"Glass", L"Magnification", L"Animation", L"Behaviour", L"Menu bar",
    L"Weather and clock", L"Hot corners", L"Dock apps", L"Launchpad", L"Usage monitor", L"Search"
};

const Setting kSettings[] = {
    { "dock", "style",              "backdrop",      SET_ENUM,  OFF(style),              0,    0,    4,    1,  "",
      "glass|frosted|blur|acrylic|solid", L"Liquid Glass|Frosted glass|Windows blur|Windows acrylic|Solid",
      L"Style", GROUP_LOOK },
    { "dock", "theme",              NULL,            SET_ENUM,  OFF(theme),              0,    0,    2,    1,  "",
      "auto|light|dark", L"Follow Windows|Light|Dark", L"Theme", GROUP_LOOK },
    { "dock", "position",           NULL,            SET_ENUM,  OFF(position),           0,    0,    2,    1,  "",
      "bottom|left|right", L"Bottom|Left|Right", L"Position on screen", GROUP_LOOK },
    { "dock", "monitor", NULL, SET_TEXT, OFF(monitor), 0, 0, CCHDEVICENAME, 0, "",
      "primary", NULL, L"Display", GROUP_LOOK },
    { "dock", "follow_pointer",     NULL,            SET_BOOL,  OFF(follow_pointer),     0,    0,    1,    1,  "",   NULL, NULL, L"Follow the pointer to another display's edge", GROUP_LOOK },
    { "dock", "icon_size",          NULL,            SET_FLOAT, OFF(icon_size),          36,   24,   128,  1,  "px", NULL, NULL, L"Icon size", GROUP_LOOK },
    { "dock", "spacing",            NULL,            SET_FLOAT, OFF(spacing),            4,    0,    32,   1,  "px", NULL, NULL, L"Space between Dock icons", GROUP_LOOK },
    { "dock", "margin",             "bottom_margin", SET_FLOAT, OFF(margin),             2,    0,    64,   1,  "px", NULL, NULL, L"Distance from the screen edge", GROUP_LOOK },
    { "dock", "roundness",          NULL,            SET_FLOAT, OFF(roundness),          65,  0,    100,  1,  "%",  NULL, NULL, L"Corner roundness", GROUP_LOOK },
    { "dock", "shadow",             NULL,            SET_FLOAT, OFF(shadow),             51,   0,    100,  1,  "%",  NULL, NULL, L"Dock shadow", GROUP_LOOK },
    { "dock", "icon_shadow",        NULL,            SET_BOOL,  OFF(icon_shadow),        1,    0,    1,    1,  "",   NULL, NULL, L"Icon shadows", GROUP_LOOK },
    { "dock", "icon_tiles", NULL, SET_ENUM, OFF(icon_tiles), 1, 0, 3, 1, "",
      "0|1|2|3", L"Original|Colour tiles|Dark|Tinted", L"Icon style", GROUP_LOOK },
    { "dock", "bin_last", NULL, SET_BOOL, OFF(bin_last), 1, 0, 1, 1, "", NULL, NULL, L"Keep Recycle Bin at the end", GROUP_LOOK },
    { "dock", "minimized_windows", NULL, SET_BOOL, OFF(minimized_windows), 1, 0, 1, 1, "", NULL, NULL, L"Minimized windows in the Dock", GROUP_LOOK },
    { "dock", "labels",             NULL,            SET_BOOL,  OFF(labels),             1,    0,    1,    1,  "",   NULL, NULL, L"App name above the hovered icon", GROUP_LOOK },
    { "dock", "label_gap",          NULL,            SET_FLOAT, OFF(label_gap),          4,    0,    32,   1,  "px", NULL, NULL, L"Space above icon for the app name", GROUP_LOOK },
    { "dock", "indicators",         NULL,            SET_BOOL,  OFF(indicators),         1,    0,    1,    1,  "",   NULL, NULL, L"Dots under open apps", GROUP_LOOK },
    { "dock", "accent_color",       NULL,            SET_TEXT,  OFF(accent_color),       0,    0,    8,    0,  "",   "",   NULL, L"Accent colour", GROUP_LOOK },

    { "dock", "tint",               NULL,            SET_FLOAT, OFF(tint),               0,   0,    100,  1,  "%",  NULL, NULL, L"Tint (how milky)", GROUP_GLASS },
    { "dock", "blur",               NULL,            SET_FLOAT, OFF(blur),               0,    0,    40,   1,  "px", NULL, NULL, L"Blur", GROUP_GLASS },
    { "dock", "refraction",         NULL,            SET_FLOAT, OFF(refraction),         60,   0,    100,  1,  "%",  NULL, NULL, L"Refraction at the edges", GROUP_GLASS },
    { "dock", "highlight",          NULL,            SET_FLOAT, OFF(highlight),          85,   0,    100,  1,  "%",  NULL, NULL, L"Specular highlights", GROUP_GLASS },
    { "dock", "glass_refresh",      NULL,            SET_FLOAT, OFF(glass_refresh),      400,  0,    3000, 50, "ms", NULL, NULL, L"Refresh what is behind the glass every", GROUP_GLASS },

    { "dock", "magnify",            NULL,            SET_BOOL,  OFF(magnify),            1,    0,    1,    1,  "",   NULL, NULL, L"Magnification", GROUP_MAGNIFY },
    { "dock", "max_size",           NULL,            SET_FLOAT, OFF(max_size),           50,   24,   256,  1,  "px", NULL, NULL, L"Magnified icon size", GROUP_MAGNIFY },
    { "dock", "magnify_range",      NULL,            SET_FLOAT, OFF(magnify_range),      3,    1,    8,    0.5f, "",  NULL, NULL, L"Wave width (icons)", GROUP_MAGNIFY },
    { "dock", "magnify_curve",      NULL,            SET_ENUM,  OFF(magnify_curve),      0,    0,    2,    1,  "",
      "cosine|gaussian|linear", L"Smooth (macOS)|Gaussian|Linear", L"Wave shape", GROUP_MAGNIFY },
    { "dock", "magnify_speed",      NULL,            SET_FLOAT, OFF(magnify_speed),      600,  40,  1000, 10,  "ms", NULL, NULL, L"Magnification speed", GROUP_MAGNIFY },
    { "dock", "easing",             NULL,            SET_ENUM,  OFF(easing),             2,    0,    2,    1,  "",
      "smooth|spring|fluid", L"Smooth|Spring (slight overshoot)|Elastic", L"Animation style", GROUP_ANIM },
    { "dock", "frame_rate",         NULL,            SET_ENUM,  OFF(frame_rate),         0,    0,    3,    1,  "",
      "display|30|60|120", L"Match display|30 fps|60 fps|120 fps", L"Animation frame rate", GROUP_ANIM },

    { "dock", "zoom_trigger", NULL, SET_ENUM, OFF(zoom_trigger), 0, 0, 1, 1, "",
      "hover|click", L"Hover|Click", L"Zoom trigger", GROUP_MAGNIFY },
    { "dock", "fast_popups", NULL, SET_BOOL, OFF(fast_popups), 1, 0, 1, 1, "", NULL, NULL, L"Open menus before capturing glass", GROUP_ANIM },
    { "dock", "bounce",             NULL,            SET_BOOL,  OFF(bounce),             1,    0,    1,    1,  "",   NULL, NULL, L"Bounce while an app opens", GROUP_ANIM },
    { "dock", "minimize_effect",    NULL,            SET_ENUM,  OFF(minimize_effect),    MINIMIZE_GENIE, 0, 2, 1, "", "none|scale|genie", L"None|Scale effect|Genie effect", L"Minimize windows using", GROUP_ANIM },
    { "dock", "bounce_height",      NULL,            SET_FLOAT, OFF(bounce_height),      80,   0,    150,  5,  "%",  NULL, NULL, L"Bounce height", GROUP_ANIM },
    { "dock", "bounce_duration",    NULL,            SET_FLOAT, OFF(bounce_duration),    1050,  200,  3000, 50, "ms", NULL, NULL, L"Bounce duration", GROUP_ANIM },
    { "dock", "bounce_count",       NULL,            SET_FLOAT, OFF(bounce_count),       4,    1,    5,    1,  "",   NULL, NULL, L"Bounces", GROUP_ANIM },
    { "dock", "fade_speed",         NULL,            SET_FLOAT, OFF(fade_speed),         320,  40,  1500, 10,  "ms", NULL, NULL, L"Icons appear and leave in", GROUP_ANIM },
    { "dock", "hide_speed",         NULL,            SET_FLOAT, OFF(hide_speed),         320,  40,  1500, 10,  "ms", NULL, NULL, L"Auto-hide slides in", GROUP_ANIM },

    { "dock", "autohide",           NULL,            SET_BOOL,  OFF(autohide),           0,    0,    1,    1,  "",   NULL, NULL, L"Automatically hide and show the dock", GROUP_BEHAVIOUR },
    { "dock", "intellihide",        NULL,            SET_BOOL,  OFF(intellihide),        1,    0,    1,    1,  "",   NULL, NULL, L"IntelliHide when the active window overlaps the Dock", GROUP_BEHAVIOUR },
    { "dock", "windows_taskbar_autohide", NULL,       SET_BOOL,  OFF(windows_taskbar_autohide), 1, 0, 1, 1, "", NULL, NULL, L"Auto-hide the Windows taskbar while Dock runs", GROUP_BEHAVIOUR },
    { "dock", "windows_taskbar_hide", NULL, SET_BOOL, OFF(windows_taskbar_hide), 1, 0, 1, 1, "", NULL, NULL, L"Completely hide Windows taskbar on the Dock display (experimental)", GROUP_BEHAVIOUR },
    { "dock", "hide_delay",         NULL,            SET_FLOAT, OFF(hide_delay),         350,  0,    5000, 50, "ms", NULL, NULL, L"Hide after", GROUP_BEHAVIOUR },
    { "dock", "show_unpinned_windows", NULL,           SET_BOOL, OFF(show_running),       1,    0,    1,    1,  "",   NULL, NULL, L"Show unpinned apps while open", GROUP_BEHAVIOUR },
    { "dock", "auto_separator", NULL, SET_BOOL, OFF(auto_separator), 1, 0, 1, 1, "", NULL, NULL, L"Separate running apps automatically", GROUP_BEHAVIOUR },
    { "dock", "reserve_space",      NULL,            SET_BOOL,  OFF(reserve_space),      0,    0,    1,    1,  "",   NULL, NULL, L"Keep maximised windows clear of the dock", GROUP_BEHAVIOUR },
    { "dock", "hide_on_fullscreen", NULL,            SET_BOOL,  OFF(hide_on_fullscreen), 1,    0,    1,    1,  "",   NULL, NULL, L"Hide for full-screen apps and games", GROUP_BEHAVIOUR },

    { "menubar", "enabled",         NULL,            SET_BOOL,  OFF(mb_enabled),         1,    0,    1,    1,  "",   NULL, NULL, L"Show the menu bar", GROUP_MENUBAR },
    { "menubar", "app_icon", NULL, SET_BOOL, OFF(mb_app_icon), 1, 0, 1, 1, "", NULL, NULL, L"App icon beside its name", GROUP_MENUBAR },
    { "menubar", "height",          NULL,            SET_FLOAT, OFF(mb_height),          30,   20,   48,   1,  "px", NULL, NULL, L"Height", GROUP_MENUBAR },
    { "menubar", "top_margin", NULL, SET_FLOAT, OFF(mb_top), 0, 0, 32, 1, "px", NULL, NULL, L"Distance from the top of the screen", GROUP_MENUBAR },
    { "menubar", "style", NULL, SET_ENUM, OFF(mb_style), 0, 0, 5, 1, "",
      "glass|frosted|blur|acrylic|solid|clear", L"Liquid Glass|Frosted glass|Windows blur|Windows acrylic|Solid|Clear", L"Style", GROUP_MENUBAR },
    { "menubar", "shape", NULL, SET_ENUM, OFF(mb_shape), 0, 0, 1, 1, "",
      "islands|full", L"Separate islands|One full-width bar", L"Glass shape", GROUP_MENUBAR },
    { "menubar", "contrast", NULL, SET_ENUM, OFF(mb_contrast), 0, 0, 2, 1, "",
      "auto|light|dark", L"Automatic|Light icons and text|Dark icons and text", L"Icon and text contrast", GROUP_MENUBAR },
    { "menubar", "spacing", NULL, SET_FLOAT, OFF(mb_gap), 8, 3, 16, 1, "px", NULL, NULL, L"Menu bar item spacing", GROUP_MENUBAR },
    { "menubar", "group_spacing", NULL, SET_FLOAT, OFF(mb_group_gap), 16, 4, 40, 1, "px", NULL, NULL, L"Space between menu bar groups", GROUP_MENUBAR },
    { "menubar", "reserve_space", NULL, SET_BOOL, OFF(mb_reserve_space), 1, 0, 1, 1, "", NULL, NULL, L"Reserve space below the menu bar", GROUP_MENUBAR },
    { "menubar", "tray_apps", NULL, SET_BOOL, OFF(mb_tray_apps), 1, 0, 1, 1, "", NULL, NULL, L"Show Windows tray apps", GROUP_MENUBAR },
    { "menubar", "show_shelf", NULL, SET_BOOL, OFF(mb_shelf), 1, 0, 1, 1, "", NULL, NULL, L"Show Drop Shelf in the menu bar", GROUP_MENUBAR },
    { "menubar", "show_clipboard", NULL, SET_BOOL, OFF(mb_clipboard), 1, 0, 1, 1, "", NULL, NULL, L"Show Clipboard History in the menu bar", GROUP_MENUBAR },
    { "menubar", "show_timer", NULL, SET_BOOL, OFF(mb_timer), 1, 0, 1, 1, "", NULL, NULL, L"Show the work and break timer in the menu bar", GROUP_MENUBAR },
    { "menubar", "clipboard_rows", NULL, SET_FLOAT, OFF(mb_clipboard_rows), 10, 3, 15, 1, "", NULL, NULL, L"Clipboard visible items", GROUP_MENUBAR },
    { "menubar", "tray_limit", NULL, SET_FLOAT, OFF(mb_tray_limit), 10, 1, 16, 1, "", NULL, NULL, L"Maximum Windows tray icons", GROUP_MENUBAR },
    { "menubar", "drive_notices", NULL, SET_BOOL, OFF(drive_notices), 1, 0, 1, 1, "", NULL, NULL, L"Show a banner when a drive is connected", GROUP_MENUBAR },
    { "menubar", "notice_replace", NULL, SET_BOOL, OFF(notice_replace), 1, 0, 1, 1, "", NULL, NULL, L"Show Windows notifications as Dock banners", GROUP_MENUBAR },
    { "menubar", "notice_sound", NULL, SET_BOOL, OFF(notice_sound), 1, 0, 1, 1, "", NULL, NULL, L"Play notification sound", GROUP_MENUBAR },
    { "menubar", "notice_position", NULL, SET_ENUM, OFF(notice_position), 0, 0, 5, 1, "",
      "top-right|top-left|top-center|bottom-right|bottom-left|bottom-center",
      L"Top right|Top left|Top center|Bottom right|Bottom left|Bottom center", L"Notification position", GROUP_MENUBAR },
    { "menubar", "notice_direction", NULL, SET_ENUM, OFF(notice_direction), 0, 0, 4, 1, "",
      "auto|top|bottom|left|right", L"Automatic|From top|From bottom|From left|From right",
      L"Notification slide direction", GROUP_MENUBAR },
    { "menubar", "tray_gap", NULL, SET_FLOAT, OFF(mb_tray_gap), 0, 0, 16, 1, "px", NULL, NULL, L"Extra space between tray icons", GROUP_MENUBAR },
    { "menubar", "status_order", NULL, SET_TEXT, OFF(mb_order), 0, 0, 192, 0, "",
      "tray, input, stats, weather, battery, wifi, volume, search, ai, control", NULL, L"Status item order (excluding clock and date)", GROUP_MENUBAR },
    { "menubar", "app_menus", NULL, SET_BOOL, OFF(mb_app_menus), 1, 0, 1, 1, "", NULL, NULL, L"Show the active app's menus", GROUP_MENUBAR },
    { "menubar", "show_system", NULL, SET_BOOL, OFF(mb_system), 1, 0, 1, 1, "", NULL, NULL, L"Show the system menu", GROUP_MENUBAR },
    { "menubar", "system_icon", NULL, SET_ENUM, OFF(mb_system_icon), SYSTEM_ICON_DOT, 0, 2, 1, "",
      "dot|windows|apple", L"Dock dot|Windows|Apple", L"System menu icon", GROUP_MENUBAR },
    { "menubar", "show_virtual_desktops", NULL, SET_BOOL, OFF(mb_workspaces), 1, 0, 1, 1, "",
      NULL, NULL, L"Show virtual desktops and their open applications", GROUP_MENUBAR },
    { "menubar", "show_app_name", NULL, SET_BOOL, OFF(mb_app_name), 1, 0, 1, 1, "", NULL, NULL, L"Show the active app name", GROUP_MENUBAR },
    { "menubar", "show_input", NULL, SET_BOOL, OFF(mb_input), 1, 0, 1, 1, "", NULL, NULL, L"Show keyboard language", GROUP_MENUBAR },
    { "menubar", "show_input_name", NULL, SET_BOOL, OFF(mb_input_name), 0, 0, 1, 1, "", NULL, NULL, L"Show keyboard layout name", GROUP_MENUBAR },
    { "menubar", "show_wifi", NULL, SET_BOOL, OFF(mb_wifi), 1, 0, 1, 1, "", NULL, NULL, L"Show network icon", GROUP_MENUBAR },
    { "menubar", "show_volume", NULL, SET_BOOL, OFF(mb_volume), 1, 0, 1, 1, "", NULL, NULL, L"Show sound icon", GROUP_MENUBAR },
    { "menubar", "now_playing", NULL, SET_BOOL, OFF(mb_now_playing), 1, 0, 1, 1, "", NULL, NULL, L"Show Now Playing in the center", GROUP_MENUBAR },
    { "menubar", "show_ai_usage", NULL, SET_BOOL, OFF(mb_ai_usage), 1, 0, 1, 1, "", NULL, NULL, L"Show AI subscription usage", GROUP_MENUBAR },
    { "menubar", "ai_usage_codex", NULL, SET_BOOL, OFF(mb_ai_providers[0]), 1, 0, 1, 1, "", NULL, NULL, L"Show Codex usage", GROUP_MENUBAR },
    { "menubar", "ai_usage_claude", NULL, SET_BOOL, OFF(mb_ai_providers[1]), 1, 0, 1, 1, "", NULL, NULL, L"Show Claude usage", GROUP_MENUBAR },
    { "menubar", "ai_usage_grok", NULL, SET_BOOL, OFF(mb_ai_providers[2]), 1, 0, 1, 1, "", NULL, NULL, L"Show Grok usage", GROUP_MENUBAR },
    { "menubar", "ai_usage_antigravity", NULL, SET_BOOL, OFF(mb_ai_providers[3]), 1, 0, 1, 1, "", NULL, NULL, L"Show Antigravity usage", GROUP_MENUBAR },
    { "menubar", "ai_usage_sound", NULL, SET_BOOL, OFF(mb_ai_sound), 1, 0, 1, 1, "", NULL, NULL, L"Play AI quota alerts", GROUP_MENUBAR },
    { "menubar", "volume_feedback", NULL, SET_BOOL, OFF(mb_volume_feedback), 1, 0, 1, 1, "", NULL, NULL, L"Feedback sound when adjusting volume", GROUP_MENUBAR },
    { "menubar", "show_search", NULL, SET_BOOL, OFF(mb_search), 0, 0, 1, 1, "", NULL, NULL, L"Show Spotlight icon", GROUP_MENUBAR },
    { "menubar", "show_control", NULL, SET_BOOL, OFF(mb_control), 1, 0, 1, 1, "", NULL, NULL, L"Show Control Center icon", GROUP_MENUBAR },
    { "menubar", "show_battery", NULL, SET_BOOL, OFF(mb_battery), 1, 0, 1, 1, "", NULL, NULL, L"Show battery", GROUP_MENUBAR },
    { "menubar", "show_accessory_battery", NULL, SET_BOOL, OFF(mb_accessory_battery), 0, 0, 1, 1, "", NULL, NULL, L"Show Bluetooth accessory batteries", GROUP_MENUBAR },
    { "menubar", "show_date", NULL, SET_BOOL, OFF(mb_date), 1, 0, 1, 1, "", NULL, NULL, L"Show date in the menu bar", GROUP_WEATHER },
    { "menubar", "show_clock", NULL, SET_BOOL, OFF(mb_clock), 1, 0, 1, 1, "", NULL, NULL, L"Show time in the menu bar", GROUP_WEATHER },
    { "menubar", "clock_position", NULL, SET_ENUM, OFF(mb_clock_position), BAR_POSITION_CENTER,
      BAR_POSITION_LEFT, BAR_POSITION_RIGHT, 1, "", "left|center|right", L"Left|Center|Right",
      L"Clock and date position", GROUP_WEATHER },
    { "menubar", "show_weekday", NULL, SET_BOOL, OFF(mb_weekday), 1, 0, 1, 1, "", NULL, NULL, L"Show the weekday", GROUP_WEATHER },
    { "menubar", "show_seconds", NULL, SET_BOOL, OFF(mb_seconds), 0, 0, 1, 1, "", NULL, NULL, L"Show seconds", GROUP_WEATHER },
    { "menubar", "date_calendar", NULL, SET_ENUM, OFF(mb_calendar), 2, 0, 2, 1, "",
      "gregorian|persian|both", L"Gregorian|Persian (Solar Hijri)|Both calendars", L"Menu bar calendar", GROUP_WEATHER },
    { "menubar", "persian_day_words", NULL, SET_BOOL, OFF(mb_solar_words), 0, 0, 1, 1, "", NULL, NULL, L"Write the Persian date in words in the calendar panel", GROUP_WEATHER },
    { "menubar", "date_format", NULL, SET_ENUM, OFF(mb_date_format), 0, 0, 2, 1, "",
      "compact|numeric|long", L"Compact|Numeric|Long", L"Date format", GROUP_WEATHER },
    { "menubar", "gregorian_template", NULL, SET_TEXT, OFF(mb_date_template), 0, 0, 96, 0, "", "", NULL, L"Custom Gregorian date (e.g. {year}/{month}/{day})", GROUP_WEATHER },
    { "menubar", "persian_template", NULL, SET_TEXT, OFF(mb_solar_template), 0, 0, 96, 0, "", "", NULL, L"Custom Persian date (e.g. {day} {month_name})", GROUP_WEATHER },
    { "menubar", "date_color", NULL, SET_TEXT, OFF(mb_date_color), 0, 0, 8, 0, "", "", NULL, L"Date text colour", GROUP_WEATHER },
    { "menubar", "date_digits", NULL, SET_ENUM, OFF(mb_date_digits), 1, 0, 2, 1, "",
      "auto|latin|persian", L"Follow the calendar|Latin (123)|Persian (\x06F1\x06F2\x06F3)", L"Date and time digits", GROUP_WEATHER },
    { "menubar", "time_format", NULL, SET_ENUM, OFF(mb_clock_mode), 0, 0, 2, 1, "",
      "windows|12h|24h", L"Follow Windows|12-hour|24-hour", L"Time format", GROUP_WEATHER },
    { "menubar", "popup_calendar", NULL, SET_ENUM, OFF(calendar_grid), 0, 0, 2, 1, "",
      "auto|gregorian|persian", L"Automatic (Persian when both)|Gregorian|Persian (Solar Hijri)", L"Calendar popup grid", GROUP_WEATHER },
    { "menubar", "text_size",       NULL,            SET_FLOAT, OFF(mb_text),            13,   10,   22,   0.5f, "px", NULL, NULL, L"Text size", GROUP_MENUBAR },
    { "menubar", "autohide",        NULL,            SET_BOOL,  OFF(mb_autohide),        0,    0,    1,    1,  "",   NULL, NULL, L"Hide the menu bar until the pointer reaches the top", GROUP_MENUBAR },
    { "dock", "font",               NULL,            SET_TEXT,  OFF(font),               0,    0,    64,   0,  "",   "auto", NULL, L"Global font", GROUP_LOOK },
    { "dock", "font_quality",       NULL,            SET_BOOL,  OFF(font_quality),       1,    0,    1,    1,  "",   NULL, NULL, L"High-quality font rendering", GROUP_LOOK },
    { "dock", "font_bold",          NULL,            SET_BOOL,  OFF(font_bold),          0,    0,    1,    1,  "",   NULL, NULL, L"Always use bold font", GROUP_LOOK },
    { "dock", "font_scale",         NULL,            SET_FLOAT, OFF(font_scale),       100,   75,  125,    1,  "%",  NULL, NULL, L"Global font scale", GROUP_LOOK },

    { "menubar", "weather",         NULL,            SET_BOOL,  OFF(weather),            1,    0,    1,    1,  "",   NULL, NULL, L"Show the weather in the menu bar", GROUP_WEATHER },
    { "menubar", "weather_position", NULL, SET_ENUM, OFF(mb_weather_position), BAR_POSITION_RIGHT,
      BAR_POSITION_LEFT, BAR_POSITION_RIGHT, 1, "", "left|center|right", L"Left|Center|Right",
      L"Weather position", GROUP_WEATHER },
    { "menubar", "weather_place",   NULL,            SET_TEXT,  OFF(weather_place),      0,    0,    96,   0,  "",   "", NULL, L"City (search it in the weather panel)", GROUP_WEATHER },
    { "menubar", "weather_lat",     NULL,            SET_FLOAT, OFF(weather_lat),        0,    -90,  90,   0.0001f, "\xB0", NULL, NULL, L"Latitude", GROUP_WEATHER },
    { "menubar", "weather_lon",     NULL,            SET_FLOAT, OFF(weather_lon),        0,    -180, 180,  0.0001f, "\xB0", NULL, NULL, L"Longitude", GROUP_WEATHER },
    { "menubar", "weather_units",   NULL,            SET_ENUM,  OFF(weather_units),      0,    0,    1,    1,  "",
      "celsius|fahrenheit", L"Celsius|Fahrenheit", L"Units", GROUP_WEATHER },
    { "menubar", "calendar2",       NULL,            SET_ENUM,  OFF(calendar2),          0,    0,    1,    1,  "",
      "none|persian", L"None|Persian (Solar Hijri)", L"Second calendar", GROUP_WEATHER },

    { "dock", "previews",           NULL,            SET_BOOL,  OFF(previews),           1,    0,    1,    1,  "",   NULL, NULL, L"Window previews on hover", GROUP_BEHAVIOUR },
    { "dock", "preview_peek", NULL, SET_BOOL, OFF(preview_peek), 1, 0, 1, 1, "", NULL, NULL, L"Spotlight a hovered window preview", GROUP_BEHAVIOUR },
    { "dock", "preview_hover_delay",      "preview_delay",            SET_FLOAT, OFF(preview_delay),      500,  0,    5000, 50, "ms", NULL, NULL, L"Preview hover delay", GROUP_BEHAVIOUR },
    { "dock", "scroll_cycle",       NULL,            SET_BOOL,  OFF(scroll_cycle),       1,    0,    1,    1,  "",   NULL, NULL, L"Scroll over an icon to cycle its windows", GROUP_BEHAVIOUR },
    { "dock", "osd_indicators",     NULL,            SET_BOOL,  OFF(osd_indicators),     1,    0,    1,    1,  "",   NULL, NULL, L"Show brightness, Caps Lock and media indicators", GROUP_BEHAVIOUR },
    { "dock", "alt_tab",            NULL,            SET_BOOL,  OFF(alt_tab),            1,    0,    1,    1,  "",   NULL, NULL, L"Switch windows with Alt+Tab", GROUP_BEHAVIOUR },
    { "dock", "alt_tab_mode",       NULL,            SET_ENUM,  OFF(alt_tab_mode),       0,    0,    1,    1,  "",   "windows|apps", L"Windows|Apps", L"Alt+Tab switches between", GROUP_BEHAVIOUR },
    { "dock", "alt_tab_delay",      NULL,            SET_FLOAT, OFF(alt_tab_delay),      40,   0,    500,  10, "ms", NULL, NULL, L"Show the switcher after", GROUP_BEHAVIOUR },
    { "dock", "alt_tab_previews",   NULL,            SET_BOOL,  OFF(alt_tab_previews),   1,    0,    1,    1,  "",   NULL, NULL, L"Live window previews in the switcher", GROUP_BEHAVIOUR },
    { "dock", "alt_tab_scope",      NULL,            SET_ENUM,  OFF(alt_tab_scope),      0,    0,    1,    1,  "",   "all|pointer", L"All monitors|Monitor under the pointer", L"Switcher shows windows from", GROUP_BEHAVIOUR },
    { "dock", "launchpad_icon",     NULL,            SET_BOOL,  OFF(launchpad_icon),     1,    0,    1,    1,  "",   NULL, NULL, L"Launchpad icon in the dock", GROUP_LAUNCHPAD },
    { "dock", "launchpad_width", NULL, SET_FLOAT, OFF(lp_width), 790, 540, 1160, 10, "px", NULL, NULL, L"Launcher width", GROUP_LAUNCHPAD },
    { "dock", "launchpad_height", NULL, SET_FLOAT, OFF(lp_height), 455, 360, 780, 10, "px", NULL, NULL, L"Launcher height", GROUP_LAUNCHPAD },
    { "dock", "launchpad_floating", NULL, SET_BOOL, OFF(launchpad_floating), 1, 0, 1, 1, "", NULL, NULL, L"Open the Launchpad icon as a floating panel", GROUP_LAUNCHPAD },
    { "dock", "vscode_projects",    NULL,            SET_TEXT,  OFF(vscode_projects),    0,    0, MAX_PATH, 0, "", "", NULL, L"VS Code projects folder", GROUP_APPS },
    { "dock", "launchpad_folders",  NULL,            SET_TEXT,  OFF(lp_folders),         0,    0,    1024, 0,  "",   "", NULL, L"Extra app folders, separated by |", GROUP_LAUNCHPAD },
    { "dock", "launchpad_game_folders", NULL, SET_TEXT, OFF(lp_game_folders), 0, 0, 1024, 0, "", "", NULL, L"Game folders, separated by |", GROUP_LAUNCHPAD },
    { "dock", "launchpad_group_1", NULL, SET_TEXT, OFF(lp_group_names[0]), 0, 0, 40, 0, "", "Projects", NULL, L"First custom category in App list", GROUP_LAUNCHPAD },
    { "dock", "launchpad_group_2", NULL, SET_TEXT, OFF(lp_group_names[1]), 0, 0, 40, 0, "", "Favorites", NULL, L"Second custom category in App list", GROUP_LAUNCHPAD },

    { "dock", "popup_speed",        NULL,            SET_FLOAT, OFF(popup_speed),        200,  0,    800,  10, "ms", NULL, NULL, L"Menus and panels open in", GROUP_ANIM },
    { "dock", "launchpad_speed",    NULL,            SET_FLOAT, OFF(lp_speed),           380,  100,  1200, 10, "ms", NULL, NULL, L"Full-screen pages slide in", GROUP_LAUNCHPAD },
    { "stats", "menubar",           NULL,            SET_BOOL,  OFF(st_menubar),         1,    0,    1,    1,  "",   NULL, NULL, L"Show usage in the menu bar", GROUP_STATS },
    { "stats", "style",             NULL,            SET_ENUM,  OFF(st_style),           1,    0,    3,    1,  "",
      "bars|percent|both|meter", L"Bars|Percent only|Bars and percent|Percent in meter", L"Menu bar shows", GROUP_STATS },
    { "stats", "colors",            NULL,            SET_BOOL,  OFF(st_colors),          1,    0,    1,    1,  "",   NULL, NULL, L"Colour by load (green, orange, red)", GROUP_STATS },
    { "stats", "cpu",               NULL,            SET_BOOL,  OFF(st_cpu),             1,    0,    1,    1,  "",   NULL, NULL, L"Processor (CPU)", GROUP_STATS },
    { "stats", "memory",            NULL,            SET_BOOL,  OFF(st_ram),             1,    0,    1,    1,  "",   NULL, NULL, L"Memory (RAM)", GROUP_STATS },
    { "stats", "gpu",               NULL,            SET_BOOL,  OFF(st_gpu),             1,    0,    1,    1,  "",   NULL, NULL, L"Graphics (GPU)", GROUP_STATS },
    { "stats", "disk",              NULL,            SET_BOOL,  OFF(st_disk),            1,    0,    1,    1,  "",   NULL, NULL, L"Disk activity", GROUP_STATS },
    { "stats", "network",           NULL,            SET_BOOL,  OFF(st_net),             0,    0,    1,    1,  "",   NULL, NULL, L"Network speed", GROUP_STATS },
    { "stats", "cpu_marker", NULL, SET_ENUM, OFF(st_marker[0]), 0, 0, 2, 1, "",
      "label|icon|both", L"Label|Icon|Icon and label", L"CPU menu bar label", GROUP_STATS },
    { "stats", "memory_marker", NULL, SET_ENUM, OFF(st_marker[1]), 0, 0, 2, 1, "",
      "label|icon|both", L"Label|Icon|Icon and label", L"Memory menu bar label", GROUP_STATS },
    METRIC_MODE(0, "cpu", L"CPU display"),
    METRIC_MODE(1, "memory", L"RAM display"),
    METRIC_MODE(2, "gpu", L"GPU display"),
    METRIC_MODE(3, "disk", L"Disk display"),
    { "stats", "network_display", NULL, SET_ENUM, OFF(st_net_mode), 0, 0, 1, 1, "",
      "rate|total", L"Transfer rate|Adapter totals", L"Network display", GROUP_STATS },
    { "stats", "gpu_temperature", NULL, SET_BOOL, OFF(st_gpu_temp), 1, 0, 1, 1, "", NULL, NULL,
      L"GPU temperature (NVIDIA)", GROUP_STATS },
    METRIC_COLOR(0, "cpu", L"CPU colour"),
    METRIC_COLOR(1, "memory", L"RAM colour"),
    METRIC_COLOR(2, "gpu", L"GPU colour"),
    METRIC_COLOR(3, "disk", L"Disk colour"),
    METRIC_COLOR(4, "network", L"Network colour"),
    METRIC_COLOR(5, "temperature", L"Temperature colour"),
    { "stats", "interval",          NULL,            SET_FLOAT, OFF(st_interval),        1000, 500,  5000, 100, "ms", NULL, NULL, L"Read every", GROUP_STATS },
    { "search", "enabled",          NULL,            SET_BOOL,  OFF(sr_enabled),         1,    0,    1,    1,  "",   NULL, NULL, L"Search files and apps", GROUP_SEARCH },
    { "search", "launcher_windows_key",      NULL,            SET_BOOL,  OFF(sr_windows_key),     1,    0,    1,    1,  "",   NULL, NULL, L"Open Launcher with the Windows key", GROUP_SEARCH },
    { "search", "global_quicklook", NULL,            SET_BOOL,  OFF(sr_quicklook),       0,    0,    1,    1,  "",   NULL, NULL, L"Preview the selected file with Space in File Explorer", GROUP_SEARCH },
    { "search", "hotkey",           NULL,            SET_ENUM,  OFF(sr_hotkey),          0,    0,    3,    1,  "",
      "alt+space|ctrl+space|ctrl+alt+space|none", L"Alt+Space|Ctrl+Space|Ctrl+Alt+Space|None", L"Keyboard shortcut", GROUP_SEARCH },
    { "search", "scope",            NULL,            SET_ENUM,  OFF(sr_scope),           0,    0,    1,    1,  "",
      "drives|folders", L"Every drive|Only your folders", L"Look in", GROUP_SEARCH },
    { "search", "hidden",           NULL,            SET_BOOL,  OFF(sr_hidden),          0,    0,    1,    1,  "",   NULL, NULL, L"Include hidden and system files", GROUP_SEARCH },
    { "search", "exclude",          NULL,            SET_TEXT,  OFF(sr_exclude),         0,    0,    1024, 0,  "",
      "C:\\Windows|$Recycle.Bin|System Volume Information|node_modules|.git|__pycache__", NULL, L"Skip folders, separated by |", GROUP_SEARCH },
    { "corners", "top_left",        NULL,            SET_ENUM,  OFF(corner_tl),          0,    0,    6,    1,  "", CORNERN, CORNERL, L"Top left", GROUP_CORNERS },
    { "corners", "top_right",       NULL,            SET_ENUM,  OFF(corner_tr),          0,    0,    6,    1,  "", CORNERN, CORNERL, L"Top right", GROUP_CORNERS },
    { "corners", "bottom_left",     NULL,            SET_ENUM,  OFF(corner_bl),          0,    0,    6,    1,  "", CORNERN, CORNERL, L"Bottom left", GROUP_CORNERS },
    { "corners", "bottom_right",    NULL,            SET_ENUM,  OFF(corner_br),          0,    0,    6,    1,  "", CORNERN, CORNERL, L"Bottom right", GROUP_CORNERS },
};
const int kSettingCount = (int)(sizeof kSettings / sizeof kSettings[0]);


bool setting_applies(const Config *c, const Setting *s)
{
    static const struct { size_t setting, parent; int value; bool equal; } rules[] = {
        { OFF(auto_separator), OFF(show_running), 1, true },
        { OFF(label_gap), OFF(labels), 1, true },
        { OFF(windows_taskbar_autohide), OFF(windows_taskbar_hide), 0, true },
        { OFF(intellihide), OFF(autohide), 0, true },
        { OFF(intellihide), OFF(reserve_space), 0, true },
        { OFF(reserve_space), OFF(autohide), 0, true },
        { OFF(max_size), OFF(magnify), 1, true },
        { OFF(magnify_range), OFF(magnify), 1, true },
        { OFF(magnify_curve), OFF(magnify), 1, true },
        { OFF(bounce_height), OFF(bounce), 1, true },
        { OFF(bounce_duration), OFF(bounce), 1, true },
        { OFF(bounce_count), OFF(bounce), 1, true },
        { OFF(preview_peek), OFF(previews), 1, true },
        { OFF(preview_delay), OFF(previews), 1, true },
        { OFF(alt_tab_mode), OFF(alt_tab), 1, true },
        { OFF(alt_tab_delay), OFF(alt_tab), 1, true },
        { OFF(alt_tab_previews), OFF(alt_tab), 1, true },
        { OFF(alt_tab_scope), OFF(alt_tab), 1, true },
        { OFF(lp_width), OFF(launchpad_floating), 1, true },
        { OFF(lp_height), OFF(launchpad_floating), 1, true },
        { OFF(lp_speed), OFF(launchpad_floating), 0, true },
        { OFF(calendar2), OFF(mb_calendar), 2, false },
        { OFF(mb_reserve_space), OFF(mb_autohide), 0, true },
        { OFF(mb_system_icon), OFF(mb_system), 1, true },
        { OFF(mb_input_name), OFF(mb_input), 1, true },
        { OFF(mb_tray_limit), OFF(mb_tray_apps), 1, true },
        { OFF(mb_tray_gap), OFF(mb_tray_apps), 1, true },
        { OFF(mb_clipboard_rows), OFF(mb_clipboard), 1, true },
        { OFF(mb_ai_providers[0]), OFF(mb_ai_usage), 1, true },
        { OFF(mb_ai_providers[1]), OFF(mb_ai_usage), 1, true },
        { OFF(mb_ai_providers[2]), OFF(mb_ai_usage), 1, true },
        { OFF(mb_ai_providers[3]), OFF(mb_ai_usage), 1, true },
        { OFF(mb_ai_sound), OFF(mb_ai_usage), 1, true },
        { OFF(mb_seconds), OFF(mb_clock), 1, true },
        { OFF(mb_date_color), OFF(mb_date), 1, true },
        { OFF(mb_date_template), OFF(mb_date), 1, true },
        { OFF(mb_date_template), OFF(mb_calendar), 1, false },
        { OFF(mb_solar_template), OFF(mb_date), 1, true },
        { OFF(mb_solar_template), OFF(mb_calendar), 0, false },
        { OFF(mb_weather_position), OFF(weather), 1, true },
        { OFF(st_style), OFF(st_menubar), 1, true },
        { OFF(st_cpu), OFF(st_menubar), 1, true },
        { OFF(st_ram), OFF(st_menubar), 1, true },
        { OFF(st_disk), OFF(st_menubar), 1, true },
        { OFF(st_net), OFF(st_menubar), 1, true },
        { OFF(st_marker[0]), OFF(st_cpu), 1, true },
        { OFF(st_display[0]), OFF(st_cpu), 1, true },
        { OFF(st_color[0]), OFF(st_cpu), 1, true },
        { OFF(st_marker[1]), OFF(st_ram), 1, true },
        { OFF(st_display[1]), OFF(st_ram), 1, true },
        { OFF(st_color[1]), OFF(st_ram), 1, true },
        { OFF(st_display[2]), OFF(st_gpu), 1, true },
        { OFF(st_color[2]), OFF(st_gpu), 1, true },
        { OFF(st_display[3]), OFF(st_disk), 1, true },
        { OFF(st_color[3]), OFF(st_disk), 1, true },
        { OFF(st_net_mode), OFF(st_net), 1, true },
        { OFF(st_color[4]), OFF(st_net), 1, true },
        { OFF(st_color[5]), OFF(st_gpu_temp), 1, true },
        { OFF(sr_scope), OFF(sr_enabled), 1, true },
        { OFF(sr_hidden), OFF(sr_enabled), 1, true },
        { OFF(sr_exclude), OFF(sr_enabled), 1, true },
    };
    for (size_t i = 0; i < sizeof rules / sizeof rules[0]; i++) {
        if (rules[i].setting != s->offset) continue;
        for (int k = 0; k < kSettingCount; k++)
            if (kSettings[k].offset == rules[i].parent &&
                (((int)setting_get(c, &kSettings[k]) == rules[i].value) != rules[i].equal ||
                 !setting_applies(c, &kSettings[k]))) return false;
    }
    return true;
}

const wchar_t *setting_text(const Config *c, const Setting *s)
{
    return s->type == SET_TEXT ? (const wchar_t *)((const char *)c + s->offset) : L"";
}

void setting_put_text(Config *c, const Setting *s, const wchar_t *v)
{
    if (s->type != SET_TEXT) return;
    wchar_t *p = (wchar_t *)((char *)c + s->offset);
    int cap = (int)s->hi;
    while (*v == L' ' || *v == L'\t') v++;
    wcsncpy(p, v, (size_t)cap - 1);
    p[cap - 1] = 0;
    size_t n = wcslen(p);
    while (n && (p[n - 1] == L' ' || p[n - 1] == L'\t')) p[--n] = 0;
}

float setting_get(const Config *c, const Setting *s)
{
    const char *p = (const char *)c + s->offset;
    switch (s->type) {
    case SET_TEXT:  return 0.f;
    case SET_FLOAT: return *(const float *)p;
    case SET_BOOL:  return *(const bool *)p ? 1.f : 0.f;
    default:        return (float)*(const int *)p;
    }
}

void setting_put(Config *c, const Setting *s, float v)
{
    char *p = (char *)c + s->offset;
    if (s->type == SET_TEXT) return;
    v = clampf(v, s->lo, s->hi);
    switch (s->type) {
    case SET_FLOAT: *(float *)p = v; break;
    case SET_BOOL:  *(bool *)p = v >= 0.5f; break;
    default:        *(int *)p = (int)(v + 0.5f); break;
    }
}

static bool list_item(const char *list, int n, char *out, int cap)
{
    for (int i = 0; list && i < n; i++) {
        list = strchr(list, '|');
        if (list) list++;
    }
    if (!list) return false;
    int k = 0;
    while (list[k] && list[k] != '|' && k < cap - 1) { out[k] = list[k]; k++; }
    out[k] = 0;
    return k > 0;
}

bool config_has_place(const Config *c)
{
    return c->weather_lat != 0.f || c->weather_lon != 0.f || c->weather_place[0];
}

static void setting_format(const Config *c, const Setting *s, wchar_t *out, int cap)
{
    float v = setting_get(c, s);
    if (s->type == SET_TEXT) {
        wcsncpy(out, setting_text(c, s), (size_t)cap - 1);
        out[cap - 1] = 0;
    } else if (s->type == SET_BOOL) {
        swprintf(out, (size_t)cap, L"%d", v >= 0.5f ? 1 : 0);
    } else if (s->type == SET_ENUM) {
        char name[32];
        if (!list_item(s->names, (int)v, name, 32)) strcpy(name, "0");
        swprintf(out, (size_t)cap, L"%hs", name);
    } else if (fabsf(v - roundf(v)) < 0.001f) {
        swprintf(out, (size_t)cap, L"%d", (int)roundf(v));
    } else {
        swprintf(out, (size_t)cap, L"%.4f", (double)v);
        size_t n = wcslen(out);
        while (n > 1 && out[n - 1] == L'0') out[--n] = 0;
        if (n && out[n - 1] == L'.') out[--n] = 0;
    }
}

static void setting_parse(Config *c, const Setting *s, const char *v)
{
    while (*v == ' ' || *v == '\t') v++;
    if (s->type == SET_TEXT) {
        wchar_t w[1100];
        if (MultiByteToWideChar(CP_UTF8, 0, v, -1, w, 1100)) setting_put_text(c, s, w);
        return;
    }
    if (s->type == SET_BOOL) {
        bool b = !_stricmp(v, "1") || !_stricmp(v, "true") || !_stricmp(v, "yes") || !_stricmp(v, "on");
        setting_put(c, s, b ? 1.f : 0.f);
    } else if (s->type == SET_ENUM) {
        char name[32];
        for (int i = 0; list_item(s->names, i, name, 32); i++)
            if (!_stricmp(name, v)) { setting_put(c, s, (float)i); return; }
        if (s->offset == OFF(style) && !_stricmp(v, "none")) setting_put(c, s, STYLE_SOLID);
    } else {
        char *end = NULL;
        double d = strtod(v, &end);
        if (end != v) setting_put(c, s, (float)d);
    }
}

bool config_color(const wchar_t *text, COLORREF *out)
{
    if (text[0] != L'#' || wcslen(text) != 7) return false;
    unsigned code = 0;
    for (int i = 1; i <= 6; i++) {
        wchar_t c = towlower(text[i]);
        unsigned n;
        if (c >= L'0' && c <= L'9') n = (unsigned)(c - L'0');
        else if (c >= L'a' && c <= L'f') n = (unsigned)(c - L'a') + 10u;
        else return false;
        code = code * 16u + n;
    }
    *out = RGB(code >> 16, (code >> 8) & 255u, code & 255u);
    return true;
}

void config_defaults(Config *c)
{
    memset(c, 0, sizeof *c);
    for (int i = 0; i < kSettingCount; i++) {
        const Setting *s = &kSettings[i];
        if (s->type == SET_TEXT) {
            wchar_t w[256];
            MultiByteToWideChar(CP_UTF8, 0, s->names ? s->names : "", -1, w, 256);
            setting_put_text(c, s, w);
        } else {
            setting_put(c, s, s->def);
        }
    }
}


static wchar_t *read_text(const wchar_t *file)
{
    int got = 0;
    char *buf = file_read(file, &got);
    if (!buf) return NULL;

    char *s = buf;
    int len = (int)got;
    if (len >= 3 && (unsigned char)s[0] == 0xEF && (unsigned char)s[1] == 0xBB && (unsigned char)s[2] == 0xBF) {
        s += 3;
        len -= 3;
    }
    int wn = MultiByteToWideChar(CP_UTF8, 0, s, len, NULL, 0);
    wchar_t *w = (wchar_t *)malloc(((size_t)wn + 1) * sizeof(wchar_t));
    if (w) {
        MultiByteToWideChar(CP_UTF8, 0, s, len, w, wn);
        w[wn] = 0;
    }
    free(buf);
    return w;
}

static bool write_text(const wchar_t *file, const wchar_t *text)
{
    int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, NULL, 0, NULL, NULL);
    if (n <= 0) return false;
    char *buf = (char *)malloc((size_t)n);
    if (!buf) return false;
    WideCharToMultiByte(CP_UTF8, 0, text, -1, buf, n, NULL, NULL);
    bool ok = file_write(file, buf, n - 1);
    free(buf);
    return ok;
}



static const char *const kSections[] = { "dock", "menubar", "corners", "stats", "search" };
static const int kSectionCount = 5;

static bool first_of_section(int i)
{
    for (int j = 0; j < i; j++)
        if (!strcmp(kSettings[j].section, kSettings[i].section)) return false;
    return true;
}

static const wchar_t *const kDefaultApps[] = {
    L"%windir%\\explorer.exe | File Explorer",
    L"%ProgramFiles(x86)%\\Microsoft\\Edge\\Application\\msedge.exe | Microsoft Edge",
    L"%ProgramFiles%\\Google\\Chrome\\Application\\chrome.exe | Google Chrome",
    L"shell:AppsFolder\\Microsoft.WindowsTerminal_8wekyb3d8bbwe!App | Terminal",
    L"shell:AppsFolder\\Microsoft.WindowsNotepad_8wekyb3d8bbwe!App | Notepad",
    L"shell:AppsFolder\\Microsoft.WindowsCalculator_8wekyb3d8bbwe!App | Calculator",
    L"shell:AppsFolder\\windows.immersivecontrolpanel_cw5n1h2txyewy!microsoft.windows.immersivecontrolpanel | Settings",
    NULL,
    L"shell:Downloads | Downloads",
    L"shell:RecycleBinFolder | Recycle Bin",
};

bool config_write_default(const wchar_t *file)
{
    Config c;
    config_defaults(&c);
    size_t cap = 16384, n = 0;
    wchar_t *t = (wchar_t *)malloc(cap * sizeof(wchar_t));
    if (!t) return false;
#define PUT(...) do { n += (size_t)swprintf(t + n, cap - n, __VA_ARGS__); } while (0)
    PUT(L"; " APP_NAME L" settings. Right-click the dock > Dock Settings to change them with a\r\n");
    PUT(L"; live preview, or edit this file: the dock reloads the moment it is saved.\r\n");
    PUT(L"; Sizes are in pixels at 100%% display scaling; times are in milliseconds.\r\n");
    for (int si = 0; si < kSectionCount; si++)
    for (int i = 0; i < kSettingCount; i++) {
        const Setting *s = &kSettings[i];
        if (strcmp(kSections[si], s->section)) continue;
        if (first_of_section(i)) PUT(L"\r\n[%hs]\r\n", s->section);
        wchar_t v[1100];
        setting_format(&c, s, v, 1100);
        if (s->type == SET_ENUM && strlen(s->names) < 50) PUT(L"%-18hs = %-8ls ; %hs\r\n", s->key, v, s->names);
        else                     PUT(L"%-18hs = %ls\r\n", s->key, v);
    }
    PUT(L"\r\n[apps]\r\n");
    PUT(L"; app = path | label (optional) | arguments (optional)\r\n");
    PUT(L"; Paths may be .exe, .lnk, folders, files, %%ENV%% paths or shell: locations.\r\n");
    PUT(L"; Store apps: shell:AppsFolder\\<AppUserModelID>, see Get-StartApps in PowerShell.\r\n");
    for (size_t i = 0; i < sizeof kDefaultApps / sizeof kDefaultApps[0]; i++) {
        if (kDefaultApps[i]) PUT(L"app = %ls\r\n", kDefaultApps[i]);
        else PUT(L"separator =\r\n");
    }
#undef PUT
    bool ok = write_text(file, t);
    free(t);
    return ok;
}


static wchar_t *trim(wchar_t *s)
{
    while (*s && iswspace(*s)) s++;
    size_t n = wcslen(s);
    while (n && iswspace(s[n - 1])) s[--n] = 0;
    return s;
}

static int split_bar(wchar_t *s, wchar_t **parts, int max)
{
    int n = 0;
    parts[n++] = s;
    for (wchar_t *p = s; *p && n < max; p++)
        if (*p == L'|') {
            *p = 0;
            parts[n++] = p + 1;
        }
    for (int i = 0; i < n; i++) parts[i] = trim(parts[i]);
    return n;
}

static bool path_exists(const wchar_t *p)
{
    if (_wcsnicmp(p, L"shell:", 6) == 0 || (p[0] == L':' && p[1] == L':')) {
        PIDLIST_ABSOLUTE pidl = NULL;
        if (FAILED(SHParseDisplayName(p, NULL, &pidl, 0, NULL)) || !pidl) return false;
        CoTaskMemFree(pidl);
        return true;
    }
    return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES;
}

static bool app_line_value(const char *name, const char *value, char *out, size_t cap, bool *sep)
{
    *sep = false;
    if (!_stricmp(name, "app")) {
        if (!value) return false;
        snprintf(out, cap, "%s", value);
        return true;
    }
    if (!_stricmp(name, "separator") || !strcmp(name, "-") || !strcmp(name, "---")) {
        *sep = true;
        return true;
    }
    if (value) snprintf(out, cap, "%s:%s", name, value);
    else snprintf(out, cap, "%s", name);
    return true;
}

static const wchar_t kIconField[] = L" | @icon=";

static wchar_t *inline_comment(wchar_t *line)
{
    for (wchar_t *s = line + (*line != 0); *s; s++) {
        if (*s != L';' || (s[-1] != L' ' && s[-1] != L'\t')) continue;
        while (s > line && (s[-1] == L' ' || s[-1] == L'\t')) s--;
        return s;
    }
    return line + wcslen(line);
}

static wchar_t *icon_field(wchar_t *line, const wchar_t *end)
{
    wchar_t *hit = NULL;
    for (wchar_t *p = wcsstr(line, kIconField); p && p < end; p = wcsstr(p + 1, kIconField))
        hit = p;
    return hit;
}

static void read_icon_name(wchar_t *out, const wchar_t *in)
{
    int i = 0;
    while (*in && i < MAX_PATH - 1) {
        if (in[0] == L'%' && in[1] == L'2' && in[2] == L'5') {
            out[i++] = L'%';
            in += 3;
        } else if (in[0] == L'%' && in[1] == L'3' && in[2] == L'B') {
            out[i++] = L';';
            in += 3;
        } else {
            out[i++] = *in++;
        }
    }
    out[*in ? 0 : i] = 0;
}


typedef struct LoadCtx {
    Config   *c;
    AppEntry *apps;
    int      *n;
    int       cap;
    int       entry;
    bool      preview_set;
} LoadCtx;

static int on_ini(void *user, const char *section, const char *name, const char *value)
{
    LoadCtx *L = (LoadCtx *)user;
    if (!_stricmp(section, "apps")) {
        char line[PATH_CAP * 2];
        bool sep;
        if (!app_line_value(name, value, line, sizeof line, &sep)) return 1;
        int entry = L->entry++;
        if (*L->n >= L->cap) return 1;
        AppEntry *a = &L->apps[*L->n];
        memset(a, 0, sizeof *a);
        a->entry = entry;
        if (sep) {
            a->separator = true;
            (*L->n)++;
            return 1;
        }
        wchar_t w[PATH_CAP * 2];
        if (!MultiByteToWideChar(CP_UTF8, 0, line, -1, w, PATH_CAP * 2)) return 1;
        wchar_t *ic = icon_field(w, w + wcslen(w));
        if (ic) {
            read_icon_name(a->icon_file, ic + ARRAYSIZE(kIconField) - 1);
            *ic = 0;
        }
        wchar_t *parts[3] = { NULL, NULL, NULL };
        int np = split_bar(w, parts, 3);
        if (!parts[0][0]) return 1;
        ExpandEnvironmentStringsW(parts[0], a->path, PATH_CAP);
        if (!path_exists(a->path)) return 1;
        if (np > 1) wcsncpy(a->label, parts[1], 127);
        if (np > 2) wcsncpy(a->args, parts[2], 511);
        (*L->n)++;
        return 1;
    }
    if (!value) return 1;
    for (int i = 0; i < kSettingCount; i++) {
        const Setting *s = &kSettings[i];
        if (_stricmp(section, s->section)) continue;
        if (!_stricmp(name, s->key)) {
            setting_parse(L->c, s, value);
            if (s->offset == OFF(preview_delay)) L->preview_set = true;
            break;
        }
        if (s->alias && !_stricmp(name, s->alias)) {
            if (s->offset == OFF(preview_delay)) {
                if (!L->preview_set) {
                    setting_parse(L->c, s, value);
                    if (L->c->preview_delay == 1250.f) L->c->preview_delay = s->def;
                }
                break;
            }
            if (strcmp(s->key, "style")) setting_parse(L->c, s, value);
            L->c->legacy_file = true;
            break;
        }
    }
    return 1;
}

typedef struct { const char *section; ConfigSectionEntry entry; void *ctx; } SectionReader;

static int on_section_entry(void *ctx, const char *section, const char *key, const char *value)
{
    SectionReader *reader = ctx;
    if (key && value && !_stricmp(section, reader->section)) reader->entry(reader->ctx, key, value);
    return 1;
}

void config_read_section(const wchar_t *file, const char *section, ConfigSectionEntry entry, void *ctx)
{
    char *text = file_read(file, NULL);
    if (!text) return;
    SectionReader reader = { section, entry, ctx };
    ini_parse_string(text, on_section_entry, &reader);
    free(text);
}

bool config_load(const wchar_t *file, Config *c, AppEntry *apps, int *napps, int cap)
{
    config_defaults(c);
    *napps = 0;
    char *text = file_read(file, NULL);
    if (!text) return false;
    LoadCtx L = { c, apps, napps, cap, 0, false };
    ini_parse_string(text, on_ini, &L);
    free(text);
    if (c->max_size < c->icon_size) c->max_size = c->icon_size;

    return true;
}


typedef struct Lines {
    wchar_t **v;
    int n, cap;
    wchar_t *buf;
} Lines;

static bool lines_read(const wchar_t *file, Lines *L)
{
    memset(L, 0, sizeof *L);
    L->buf = read_text(file);
    if (!L->buf) return false;
    for (wchar_t *p = L->buf;;) {
        if (L->n == L->cap) {
            int nc = L->cap ? L->cap * 2 : 64;
            wchar_t **nv = (wchar_t **)realloc(L->v, (size_t)nc * sizeof(wchar_t *));
            if (!nv) return false;
            L->v = nv;
            L->cap = nc;
        }
        L->v[L->n++] = p;
        wchar_t *nl = wcschr(p, L'\n');
        if (!nl) break;
        *nl = 0;
        if (nl > p && nl[-1] == L'\r') nl[-1] = 0;
        p = nl + 1;
    }
    if (L->n && !L->v[L->n - 1][0]) L->n--;
    return true;
}

static bool lines_insert(Lines *L, int at, wchar_t *s)
{
    if (L->n == L->cap) {
        int nc = L->cap ? L->cap * 2 : 64;
        wchar_t **nv = (wchar_t **)realloc(L->v, (size_t)nc * sizeof(wchar_t *));
        if (!nv) return false;
        L->v = nv;
        L->cap = nc;
    }
    memmove(&L->v[at + 1], &L->v[at], (size_t)(L->n - at) * sizeof(wchar_t *));
    L->v[at] = s;
    L->n++;
    return true;
}

static bool lines_write(const wchar_t *file, const Lines *L)
{
    size_t total = 1;
    for (int i = 0; i < L->n; i++) total += wcslen(L->v[i]) + 2;
    wchar_t *out = (wchar_t *)malloc(total * sizeof(wchar_t));
    if (!out) return false;
    wchar_t *p = out;
    for (int i = 0; i < L->n; i++) {
        size_t k = wcslen(L->v[i]);
        memcpy(p, L->v[i], k * sizeof(wchar_t));
        p += k;
        *p++ = L'\r';
        *p++ = L'\n';
    }
    *p = 0;
    bool ok = write_text(file, out);
    free(out);
    return ok;
}

static void lines_free(Lines *L)
{
    free(L->v);
    free(L->buf);
    memset(L, 0, sizeof *L);
}

static int find_section(const Lines *L, const wchar_t *name, int *end)
{
    int start = -1;
    size_t nl = wcslen(name);
    for (int i = 0; i < L->n; i++) {
        const wchar_t *s = L->v[i];
        while (*s && iswspace(*s)) s++;
        if (*s != L'[') continue;
        if (start >= 0) { *end = i; return start; }
        if (!_wcsnicmp(s, name, nl)) start = i;
    }
    *end = L->n;
    return start;
}

static bool app_entry_line(const wchar_t *line, wchar_t *path, int cap, bool *sep)
{
    wchar_t tmp[PATH_CAP];
    wcsncpy(tmp, line, PATH_CAP - 1);
    tmp[PATH_CAP - 1] = 0;
    wchar_t *s = trim(tmp);
    *sep = false;
    if (!*s || *s == L';' || *s == L'#' || *s == L'[') return false;
    if (!_wcsnicmp(s, L"separator", 9) || !wcscmp(s, L"-") || !wcscmp(s, L"---")) {
        *sep = true;
        return true;
    }
    if (!_wcsnicmp(s, L"app", 3)) {
        wchar_t *q = trim(s + 3);
        if (*q == L'=' || *q == L':') s = trim(q + 1);
    }
    *inline_comment(s) = 0;
    wchar_t *bar = wcschr(s, L'|');
    if (bar) *bar = 0;
    s = trim(s);
    if (path) ExpandEnvironmentStringsW(s, path, (DWORD)cap);
    return true;
}

static void section_name(const char *sec, wchar_t *out, int cap)
{
    swprintf(out, (size_t)cap, L"[%hs]", sec);
}

bool config_pin(const wchar_t *file, const wchar_t *path)
{
    if (!path || !*path) return false;
    Lines L;
    if (!lines_read(file, &L)) return false;
    wchar_t line[PATH_CAP + 16];
    swprintf(line, PATH_CAP + 16, L"app = %ls", path);
    int end, sec = find_section(&L, L"[apps]", &end);
    bool ok;
    if (sec < 0) {
        static wchar_t hdr[] = L"[apps]";
        lines_insert(&L, L.n, hdr);
        ok = lines_insert(&L, L.n, line);
    } else {
        int at = end;
        while (at > sec + 1 && !trim(L.v[at - 1])[0]) at--;
        ok = lines_insert(&L, at, line);
    }
    ok = ok && lines_write(file, &L);
    lines_free(&L);
    return ok;
}

bool config_unpin(const wchar_t *file, const wchar_t *path)
{
    Lines L;
    if (!lines_read(file, &L)) return false;
    int end, sec = find_section(&L, L"[apps]", &end);
    bool ok = false;
    for (int i = sec + 1; sec >= 0 && i < end; i++) {
        wchar_t p[PATH_CAP];
        bool sep;
        if (app_entry_line(L.v[i], p, PATH_CAP, &sep) && !sep && !_wcsicmp(p, path)) {
            memmove(&L.v[i], &L.v[i + 1], (size_t)(L.n - i - 1) * sizeof(wchar_t *));
            L.n--;
            ok = lines_write(file, &L);
            break;
        }
    }
    lines_free(&L);
    return ok;
}

bool config_set_app_icon(const wchar_t *file, int entry, const wchar_t *path, const wchar_t *icon)
{
    if (entry < 0 || wcslen(icon) >= MAX_PATH || wcspbrk(icon, L"|\r\n")) return false;
    Lines L;
    if (!lines_read(file, &L)) return false;
    int end, sec = find_section(&L, L"[apps]", &end);
    bool ok = false;
    for (int i = sec + 1; sec >= 0 && i < end; i++) {
        wchar_t p[PATH_CAP];
        bool sep;
        if (!app_entry_line(L.v[i], p, PATH_CAP, &sep) || entry-- != 0) continue;
        if (sep || _wcsicmp(p, path)) break;
        wchar_t updated[PATH_CAP * 2];
        wchar_t *suffix = inline_comment(L.v[i]);
        wchar_t *existing = icon_field(L.v[i], suffix);
        size_t base = (size_t)((existing ? existing : suffix) - L.v[i]);
        if (base + ARRAYSIZE(kIconField) + wcslen(icon) * 3 + wcslen(suffix) >= ARRAYSIZE(updated)) break;
        memcpy(updated, L.v[i], base * sizeof *updated);
        wchar_t *at = updated + base;
        if (*icon) {
            memcpy(at, kIconField, (ARRAYSIZE(kIconField) - 1) * sizeof *at);
            at += ARRAYSIZE(kIconField) - 1;
            while (*icon) {
                if (*icon == L'%' || *icon == L';') {
                    memcpy(at, *icon == L'%' ? L"%25" : L"%3B", 3 * sizeof *at);
                    at += 3;
                    icon++;
                } else *at++ = *icon++;
            }
        }
        wcscpy(at, suffix);
        int bytes = WideCharToMultiByte(CP_UTF8, 0, updated, -1, NULL, 0, NULL, NULL);
        if (!bytes || bytes >= INI_MAX_LINE - 1) break;
        L.v[i] = updated;
        ok = lines_write(file, &L);
        break;
    }
    lines_free(&L);
    return ok;
}

bool config_separator(const wchar_t *file, int entry, bool remove)
{
    Lines L;
    if (!lines_read(file, &L)) return false;
    int end, sec = find_section(&L, L"[apps]", &end);
    int target = -1;
    bool separator = false;
    if (sec >= 0 && entry == -1 && !remove) target = end;
    else if (sec >= 0 && entry >= 0) {
        for (int i = sec + 1, n = 0; i < end; i++) {
            if (!app_entry_line(L.v[i], NULL, 0, &separator)) continue;
            if (n++ == entry) { target = i; break; }
        }
    }
    bool ok = false;
    if (target >= 0 && !remove) {
        static wchar_t row[] = L"separator =";
        ok = lines_insert(&L, target, row) && lines_write(file, &L);
    } else if (target >= 0 && separator) {
        memmove(&L.v[target], &L.v[target + 1], (size_t)(L.n - target - 1) * sizeof *L.v);
        L.n--;
        ok = lines_write(file, &L);
    }
    lines_free(&L);
    return ok;
}

static int cmp_int(const void *a, const void *b)
{
    return *(const int *)a - *(const int *)b;
}

bool config_reorder(const wchar_t *file, const int *entries, int n)
{
    if (n <= 0) return true;
    Lines L;
    if (!lines_read(file, &L)) return false;
    int end, sec = find_section(&L, L"[apps]", &end);
    bool ok = false;
    int *line_of = (int *)malloc(sizeof(int) * (size_t)(L.n + 1));
    int *slots = (int *)malloc(sizeof(int) * (size_t)n);
    wchar_t **orig = (wchar_t **)malloc(sizeof(wchar_t *) * (size_t)(L.n + 1));
    if (sec >= 0 && line_of && slots && orig) {
        int ne = 0;
        for (int i = sec + 1; i < end; i++) {
            bool sep;
            if (app_entry_line(L.v[i], NULL, 0, &sep)) line_of[ne++] = i;
        }
        memcpy(orig, L.v, sizeof(wchar_t *) * (size_t)L.n);
        bool valid = true;
        for (int i = 0; i < n; i++) {
            if (entries[i] < 0 || entries[i] >= ne) valid = false;
            slots[i] = entries[i];
        }
        if (valid) {
            qsort(slots, (size_t)n, sizeof(int), cmp_int);
            for (int i = 0; i < n; i++) L.v[line_of[slots[i]]] = orig[line_of[entries[i]]];
            ok = lines_write(file, &L);
        }
    }
    free(line_of);
    free(slots);
    free(orig);
    lines_free(&L);
    return ok;
}

static bool line_has_key(const wchar_t *line, const char *key)
{
    const wchar_t *s = line;
    while (*s && iswspace(*s)) s++;
    size_t kl = strlen(key);
    for (size_t j = 0; j < kl; j++)
        if (towlower(s[j]) != (wchar_t)tolower((unsigned char)key[j])) return false;
    return s[kl] == L'=' || iswspace(s[kl]);
}

static bool set_keys(Lines *L, const char *section, const char *const *keys, const char *const *aliases,
                     wchar_t *const *values, int n)
{
    wchar_t hdr[64];
    section_name(section, hdr, 64);
    int end, sec = find_section(L, hdr, &end);
    if (sec < 0) {
        wchar_t *h = _wcsdup(hdr);
        static wchar_t blank[] = L"";
        if (!h) return false;
        int at = L->n, aend;
        int apps = find_section(L, L"[apps]", &aend);
        if (apps >= 0) at = apps;
        lines_insert(L, at, h);
        lines_insert(L, at + 1, blank);
        sec = at;
        end = at + 1;
    }
    for (int k = 0; k < n; k++) {
        bool done = false;
        for (int i = sec + 1; i < end; i++) {
            if (line_has_key(L->v[i], keys[k])) {
                L->v[i] = values[k];
                done = true;
                break;
            }
        }
        if (aliases && aliases[k]) {
            static wchar_t gone[] = L"";
            for (int i = sec + 1; i < end; i++) {
                if (!line_has_key(L->v[i], aliases[k])) continue;
                L->v[i] = done ? gone : values[k];
                done = true;
            }
        }
        if (!done) {
            int at = end;
            while (at > sec + 1 && !trim(L->v[at - 1])[0]) at--;
            lines_insert(L, at, values[k]);
            end++;
        }
    }
    return true;
}

bool config_set_many(const wchar_t *file, const char *section, const char *const *keys,
                     const wchar_t *const *values, int count)
{
    if (count <= 0) return false;
    wchar_t (*text)[512] = malloc((size_t)count * sizeof *text);
    wchar_t **lines = malloc((size_t)count * sizeof *lines);
    Lines L;
    bool ok = text && lines && lines_read(file, &L);
    if (ok) {
        for (int i = 0; i < count; i++) {
            swprintf(text[i], 512, L"%hs = %ls", keys[i], values[i]);
            lines[i] = text[i];
        }
        ok = set_keys(&L, section, (const char **)keys, NULL, lines, count) && lines_write(file, &L);
        lines_free(&L);
    }
    free(text);
    free(lines);
    return ok;
}

bool config_set(const wchar_t *file, const char *section, const char *key, const wchar_t *value)
{
    return config_set_many(file, section, &key, &value, 1);
}

bool config_set_launchpad_size(const wchar_t *file, Config *cfg, float w, float h, unsigned axes)
{
    if (!(axes & 3u)) return true;
    const char *keys[2];
    wchar_t buf[2][48], *values[2];
    Config next = *cfg;
    int n = 0;
    for (int i = 0; i < kSettingCount; ++i) {
        const Setting *s = &kSettings[i];
        bool width = s->offset == OFF(lp_width);
        unsigned axis = width ? 1u : s->offset == OFF(lp_height) ? 2u : 0;
        if (!(axes & axis)) continue;
        float value = width ? w : h;
        if (value < s->lo) value = (float)s->lo;
        if (value > s->hi) value = (float)s->hi;
        value = roundf(value);
        if (width) next.lp_width = value;
        else next.lp_height = value;
        keys[n] = s->key;
        setting_format(&next, s, buf[n], ARRAYSIZE(buf[n]));
        wchar_t formatted[48];
        wcscpy(formatted, buf[n]);
        swprintf(buf[n], ARRAYSIZE(buf[n]), L"%hs = %ls", s->key, formatted);
        values[n] = buf[n];
        ++n;
    }
    Lines l;
    if (!n || !lines_read(file, &l)) return false;
    bool ok = set_keys(&l, "dock", keys, NULL, values, n) && lines_write(file, &l);
    lines_free(&l);
    if (ok) { cfg->lp_width = next.lp_width; cfg->lp_height = next.lp_height; }
    return ok;
}

bool config_save(const wchar_t *file, const Config *c)
{
    Lines L;
    if (!lines_read(file, &L)) return false;
    wchar_t (*lines_buf)[1200] = malloc(ARRAYSIZE(kSettings) * sizeof *lines_buf);
    if (!lines_buf) { lines_free(&L); return false; }
    const char *keys[ARRAYSIZE(kSettings)], *aliases[ARRAYSIZE(kSettings)];
    wchar_t *vals[ARRAYSIZE(kSettings)];
    bool ok = true;
    for (int si = 0; si < kSectionCount && ok; si++) {
        int n = 0;
        for (int i = 0; i < kSettingCount; i++) {
            const Setting *s = &kSettings[i];
            if (strcmp(s->section, kSections[si])) continue;
            wchar_t v[1100];
            setting_format(c, s, v, 1100);
            swprintf(lines_buf[i], 1200, L"%-18hs = %ls", s->key, v);
            keys[n] = s->key;
            aliases[n] = s->alias;
            vals[n] = lines_buf[i];
            n++;
        }
        ok = set_keys(&L, kSections[si], keys, aliases, vals, n);
    }
    ok = ok && lines_write(file, &L);
    lines_free(&L);
    free(lines_buf);
    return ok;
}
