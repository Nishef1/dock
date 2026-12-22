#ifndef LITEDOCK_TRAY_HOST_H
#define LITEDOCK_TRAY_HOST_H

#include "tray_mirror.h"

void tray_host_start(HWND listener, UINT message);
void tray_host_stop(void);
int  tray_host_match(TrayMirrorEntry *entries, int count, int cap);
bool tray_host_identity(uint32_t source, HWND *owner, UINT *uid, GUID *guid);
bool tray_host_activate(uint32_t source, bool context, POINT anchor);
void tray_host_paint(TrayMirrorEntry *entry);
int  tray_host_overlay(HWND window, uint32_t px[TRAY_PX * TRAY_PX]);

#endif
