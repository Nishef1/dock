#ifndef DOCK_PLATFORM_H
#define DOCK_PLATFORM_H

#include "common.h"

bool system_allows_transparency(void);
bool system_reduces_motion(void);
void system_motion_changed(void);
bool app_data_path(const wchar_t *relative, wchar_t out[PATH_CAP]);
HWND win_overlay(const wchar_t *class_name, DWORD style);
HWND win_backdrop(const wchar_t *class_name, int x, int y);
bool window_is_desktop(HWND h);
bool window_is_taskbar(HWND h);
bool text_ends_with(const wchar_t *text, const wchar_t *tail);
char *file_read(const wchar_t *file, int *len_out);
bool file_write(const wchar_t *file, const char *data, int len);

#define PI_F 3.14159265f

void  enable_per_monitor_dpi(void);
bool  is_shell_path(const wchar_t *p);
bool  file_time(const wchar_t *path, FILETIME *ft);

void  set_window_backdrop(HWND h, int kind, bool dark);
void  set_window_plain(HWND h);
void  set_window_dark_title(HWND h, bool dark);

bool  open_uri(const wchar_t *target);
bool  reveal_in_explorer(const wchar_t *path);
void  open_task_manager(void);
bool  clipboard_set_handle(HWND owner, UINT fmt, HGLOBAL memory);
bool  clipboard_set_bytes(HWND owner, UINT fmt, const void *data, size_t size);
bool  clipboard_set_text(HWND owner, const wchar_t *text);
int   clipboard_append(HWND owner, wchar_t *text, int count, int cap);
UINT  send_shortcut_input(INPUT *events, UINT count);
void  send_chord(WORD mod1, WORD mod2, WORD key);

void  frame_sync(int limit);
bool  animate(float *v, float *vel, float target, float dt, float duration, bool spring);

int   display_list(wchar_t (*names)[CCHDEVICENAME], int cap);
void  display_select(const wchar_t *name);
void  display_follow(POINT pt);
bool  display_selected_available(void);

bool  is_fullscreen_window(HWND h);

#define SHELL_HOST_PROP L"Dock.ShellHost"

HWND  win_taskbar(void);
void  trace(const char *fmt, ...);
uint64_t trace_time_us(void);

#endif
