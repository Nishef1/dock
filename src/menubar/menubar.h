#ifndef DOCK_MENUBAR_H
#define DOCK_MENUBAR_H

#include "app/app.h"

bool menubar_create(void);
void menubar_destroy(void);
void menubar_apply(void);
void menubar_preview_refresh(bool layout, bool blur);
void menubar_theme_changed(void);
void menubar_fullscreen_changed(void);
void menubar_foreground_changed(HWND fg);
void menubar_background_changed(void);
UINT menubar_glass_poll(UINT base, ULONGLONG now);
bool menubar_frame(float dt, bool dock_sliding);
bool menubar_busy(void);
HWND menubar_hwnd(void);
void menubar_system_changed(void);
void menubar_usage_changed(void);
void menubar_repaint(void);
void menubar_timer_changed(void);
void menubar_volume_changed(float volume, bool mute);
void menubar_layout_key(bool up);
void menubar_open_panel(int which);
void menubar_reveal(void);

struct Popup;
struct Ui;
void menubar_power_menu(struct Popup *parent, RECT anchor);
bool menubar_power_button(struct Popup *p, struct Ui *u, float x, float y, RECT *anchor);

#endif
