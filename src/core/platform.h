#ifndef LITEDOCK_PLATFORM_H
#define LITEDOCK_PLATFORM_H

#include "common.h"

bool system_allows_transparency(void);
bool app_data_path(const wchar_t *relative, wchar_t out[PATH_CAP]);
HWND win_overlay(const wchar_t *class_name);
char *file_read(const wchar_t *file, int *len_out);
bool file_write(const wchar_t *file, const char *data, int len);

#define PI_F 3.14159265f

void  enable_per_monitor_dpi(void);
bool  is_shell_path(const wchar_t *p);
bool  file_time(const wchar_t *path, FILETIME *ft);

void  set_window_backdrop(HWND h, int kind, bool dark);
void  set_window_plain(HWND h);
void  set_window_dark_title(HWND h, bool dark);

void  open_task_manager(void);
bool clipboard_set_text(HWND owner, const wchar_t *text);
UINT  send_shortcut_input(INPUT *events, UINT count);
void  send_chord(WORD mod1, WORD mod2, WORD key);

bool  animate(float *v, float *vel, float target, float dt, float duration, bool spring);

int   display_list(wchar_t (*names)[CCHDEVICENAME], int cap);
void  display_select(const wchar_t *name);
bool  display_selected_available(void);

bool  is_fullscreen_window(HWND h);

#define SHELL_HOST_PROP L"LiteDock.ShellHost"

HWND  win_taskbar(void);
void  trace(const char *fmt, ...);
uint64_t trace_time_us(void);

#endif
