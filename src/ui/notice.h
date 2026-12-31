#ifndef DOCK_NOTICE_H
#define DOCK_NOTICE_H

#include "core/common.h"

typedef struct PopupBar PopupBar;

#define WM_NOTICE_SNAPSHOT (WM_APP + 63)

void notice_listen(HWND window);
void notice_snapshot_changed(void);
bool notice_unread(void);
bool notice_badge_busy(void);
void notice_badge_frame(float dt);
float notice_badge_scale(void);
float notice_bell_tilt(void);
int  notice_center(RECT anchor, bool open_native_if_disconnected, const PopupBar *bar);
void notice_preview(void);
void notice_device_event(WPARAM event, LPARAM detail);
void notice_shutdown(void);
void notice_frame(float dt);
bool notice_busy(void);
int notice_windows(HWND *out, int cap);
void notice_appearance_changed(void);
void notice_apply(void);
void notice_focus_set(int minutes);
bool notice_focus_active(void);
int  notice_focus_remaining_seconds(void);
void notice_focus_tick(void);
void notice_chime(void);

#endif
