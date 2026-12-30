#ifndef DOCK_APP_H
#define DOCK_APP_H

#include "core/config.h"

#define APP_MAX_ITEMS 64

typedef struct App {
    HINSTANCE inst;
    Config    cfg;
    AppEntry  apps[APP_MAX_ITEMS];
    int       napps;
    wchar_t   cfg_path[PATH_CAP];
    bool      dark;
    bool      transparency;
    bool      fullscreen;
    HWND      last_app;
} App;

extern App app;

static inline void app_window_icons(WNDCLASSEXW *wc)
{
    wc->hIcon = LoadIconW(wc->hInstance, MAKEINTRESOURCEW(1));
    wc->hIconSm = (HICON)LoadImageW(wc->hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);
}

void app_wake(void);
void app_schedule_idle_release(void);
void app_set_config(const Config *c);
void app_reload(void);
bool app_set_pin_icon(int entry, const wchar_t *path, const wchar_t *icon);
void app_open_settings(void);
void app_edit_ini(void);
void app_quit(void);
void app_restart(void);
void app_toggle_taskbar(void);
int app_surface_style(int style);
const wchar_t *app_taskbar_action(void);

bool app_startup_enabled(void);
void app_set_startup(bool on);

bool app_owns(HWND h);
void app_displays_changed(void);
void app_frame_now(void);
void app_frame_submission(HWND window, bool submitted);
bool app_busy(void);
int  app_windows(HWND *out, int cap);

#endif
