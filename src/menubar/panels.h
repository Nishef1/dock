/*
 * panels.h - the popups the menu bar opens: Control Center and its Wi-Fi,
 * sound and Bluetooth pages, battery, keyboard, calendar and weather.
 * Every one is LiteDock's own glass popup, never a Windows flyout.
 */
#ifndef LITEDOCK_PANELS_H
#define LITEDOCK_PANELS_H

#include "ui/popup.h"

enum {
    PANEL_CONTROL, PANEL_WIFI, PANEL_SOUND, PANEL_BLUETOOTH,
    PANEL_BATTERY, PANEL_KEYBOARD, PANEL_CALENDAR, PANEL_WEATHER, PANEL_STATS,
    PANEL_MEMORY, PANEL_THERMALS, PANEL_CPU, PANEL_GPU, PANEL_DISK, PANEL_CPU_PREFS, PANEL_RAM_PREFS
};

typedef struct PanelHost {
    RECT  anchor;                 /* the menu bar item, in screen pixels */
    HWND  bar;
    int (*bar_hit)(POINT pt, void *ctx);
    void *bar_ctx;
    int   bar_current;
    HWND  target;                 /* the app in front (keyboard layouts) */
} PanelHost;

/* show a panel and wait until it closes; returns the menu bar item to open
   next (the pointer moved to another item), or -1 */
int  panel_show(int which, const PanelHost *h);
int  stats_panel_for(int kind);
void stats_sparkline(Canvas *c, float x, float y, float w, float h,
                     const float *v, int n, float max, Rgba col, float s);

/* green, orange or red for a load in percent (or the accent colour when the
   user turned the colours off) */
Rgba panel_load_color(float pct, Rgba accent);

/* a small weather symbol for a WMO code, drawn with shapes */
void panel_volume_icon(Canvas *c, float x, float cy, float scale, float level, Rgba color);
void panel_weather_icon(Canvas *c, float cx, float cy, float size, int code, bool day, Rgba col);

#endif
