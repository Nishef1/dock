/*
 * tray.h - the usage icon in the notification area: four small bars for
 * CPU, memory, graphics and disk, a tooltip with the numbers, and a click
 * that opens the Activity panel.
 */
#ifndef LITEDOCK_TRAY_H
#define LITEDOCK_TRAY_H

#include "core/common.h"

#define WM_TRAY (WM_APP + 60)

/* owner is the hidden app window; it forwards WM_TRAY and TaskbarCreated */
void tray_apply(HWND owner);          /* add, update or remove after a config change */
void tray_update(void);               /* new readings */
bool tray_message(UINT msg, WPARAM wp, LPARAM lp);   /* true if handled */
void tray_remove(void);

#endif
