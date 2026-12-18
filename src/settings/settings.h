/*
 * settings.h - the Dock Settings window (native controls, live preview).
 */
#ifndef LITEDOCK_SETTINGS_H
#define LITEDOCK_SETTINGS_H

#include "app/app.h"

void settings_open(void);
/* dock.ini was reloaded: refresh the controls */
void settings_sync(void);
HWND settings_hwnd(void);
/* a backend has new data (the city search) */
void settings_system_changed(void);

#endif
