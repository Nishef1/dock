/*
 * menubar.h - a macOS-style menu bar across the top of the primary monitor.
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

#endif
