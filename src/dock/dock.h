/*
 * dock.h - the dock window.
 */
#ifndef LITEDOCK_DOCK_H
#define LITEDOCK_DOCK_H

#include "app/app.h"

bool dock_create(void);
void dock_destroy(void);
/* settings or pinned apps changed */
void dock_apply(bool apps_changed);
void dock_theme_changed(void);
void dock_fullscreen_changed(void);
void dock_foreground_changed(HWND active);
void dock_preview_closed(void);
/* the screen behind the dock may have changed */
void dock_background_changed(void);
/* advance animations by dt and draw if needed; true while animating */
bool dock_frame(float dt);
bool dock_busy(void);
HWND dock_hwnd(void);

#endif
