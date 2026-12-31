#ifndef DOCK_PANELS_H
#define DOCK_PANELS_H

#include "ui/popup.h"
#include "system/ai_usage.h"

enum {
    PANEL_CONTROL, PANEL_WIFI, PANEL_SOUND, PANEL_BLUETOOTH,
    PANEL_BATTERY, PANEL_KEYBOARD, PANEL_CALENDAR, PANEL_WEATHER, PANEL_MEDIA, PANEL_AI_USAGE, PANEL_WINDOWS, PANEL_FOCUS, PANEL_TIMER, PANEL_STATS,
    PANEL_MEMORY, PANEL_THERMALS, PANEL_CPU, PANEL_GPU, PANEL_DISK, PANEL_CPU_PREFS, PANEL_RAM_PREFS, PANEL_GPU_PREFS, PANEL_DISK_PREFS
};

typedef struct PanelHost {
    RECT  anchor;
    HWND  bar;
    int (*bar_hit)(POINT pt, void *ctx);
    void *bar_ctx;
    int   bar_current;
    HWND  target;
    int   cal_grid;
} PanelHost;

int  panel_show(int which, const PanelHost *h);
void panel_volume_changed(float level, bool mute);
int  stats_panel_for(int kind);
void stats_sparkline(Canvas *c, float x, float y, float w, float h,
                     const float *v, int n, float max, Rgba col, float s);

Rgba panel_load_color(float pct, Rgba accent);

void panel_ai_icon(Canvas *c, const AiUsageProvider *provider, int kind, float cx, float cy, float size, Rgba color);
void panel_volume_icon(Canvas *c, float x, float cy, float scale, float level, Rgba color);
void panel_weather_icon(Canvas *c, float cx, float cy, float size, int code, bool day, Rgba col);

#endif
