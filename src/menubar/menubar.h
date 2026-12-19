/*
 * menubar.h - a macOS-style menu bar across the top of the selected display.
 */
#ifndef LITEDOCK_MENUBAR_H
#define LITEDOCK_MENUBAR_H

#include "app/app.h"

bool menubar_create(void);
void menubar_destroy(void);
void menubar_apply(void);
void menubar_theme_changed(void);
void menubar_fullscreen_changed(void);
void menubar_foreground_changed(HWND fg);
void menubar_background_changed(void);
bool menubar_frame(float dt);
bool menubar_busy(void);
HWND menubar_hwnd(void);
/* a backend has new data (Wi-Fi, volume, weather, ...) */
void menubar_system_changed(void);
void menubar_usage_changed(void);
void menubar_volume_changed(float volume, bool mute);
/* open a panel (PANEL_CONTROL, PANEL_CALENDAR) as if its item was clicked */
void menubar_open_panel(int which);
/* slide a hidden menu bar into view (the pointer reached the top edge) */
void menubar_reveal(void);

#endif
