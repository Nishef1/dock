#ifndef DOCK_DOCK_H
#define DOCK_DOCK_H

#include "app/app.h"
#include "render/image.h"

#define WM_DOCK_EDGE (WM_APP + 4)
#define WM_DOCK_OVERLAY (WM_APP + 5)

bool dock_create(void);
void dock_destroy(void);
void dock_apply(bool apps_changed);
void dock_preview_refresh(bool layout, bool blur);
void dock_theme_changed(void);
void dock_fullscreen_changed(void);
void dock_foreground_changed(HWND active);
void dock_windows_changed(void);
void dock_window_minimized(HWND window);
void dock_preview_closed(void);
void dock_background_changed(void);
UINT dock_glass_poll(UINT base, ULONGLONG now);
bool dock_frame(float dt);
bool dock_busy(void);
bool dock_sliding(void);
bool dock_animating(void);
bool dock_edge_hit(POINT point);
HWND dock_hwnd(void);
bool dock_show_app(const wchar_t *app_id, const wchar_t *name);
const IconMips *dock_window_art(HWND window, const wchar_t **label);
bool dock_bottom_shelf(RECT *out);

#endif
