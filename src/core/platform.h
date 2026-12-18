/*
 * platform.h - thin wrappers over Windows APIs used by several modules.
 */
#ifndef LITEDOCK_PLATFORM_H
#define LITEDOCK_PLATFORM_H

#include "common.h"

#define PI_F 3.14159265f

void  enable_per_monitor_dpi(void);
bool  is_shell_path(const wchar_t *p);
bool  file_time(const wchar_t *path, FILETIME *ft);

/* DWM backdrop for a popup: 0 none, 1 blur, 2 acrylic (tinted) */
void  set_window_backdrop(HWND h, int kind, bool dark);
/* no Windows 11 rounding or border on a popup */
void  set_window_plain(HWND h);
void  set_window_dark_title(HWND h, bool dark);

/* send a key chord such as Win+A to the shell */
void  send_chord(WORD mod1, WORD mod2, WORD key);

/* smooth (exponential) or spring motion toward a target over roughly
   `duration` seconds; returns true while still moving */
bool  animate(float *v, float *vel, float target, float dt, float duration, bool spring);

int   display_list(wchar_t (*names)[CCHDEVICENAME], int cap);
void  display_select(const wchar_t *name);
bool  display_selected_available(void);

/* Is h a window that covers the whole selected display? */
bool  is_fullscreen_window(HWND h);

/* append a line to the file named by %LITEDOCK_TRACE%, if set */
void  trace(const char *fmt, ...);

#endif
