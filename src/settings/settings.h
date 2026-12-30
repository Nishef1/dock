#ifndef DOCK_SETTINGS_H
#define DOCK_SETTINGS_H

#include "app/app.h"

const Config *settings_visual_config(void);
bool settings_preview_magnification(void);
void settings_open(void);
void settings_open_group(int page);
bool settings_pin_picker(HWND owner);
void settings_edit_dock_icon(HWND owner, int entry, const wchar_t *path, bool reset);
void settings_sync(void);
HWND settings_hwnd(void);
bool settings_busy(void);
void settings_tick(void);
void settings_system_changed(void);

#endif
