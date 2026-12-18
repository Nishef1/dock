/*
 * app.h - the process: one Config shared by the dock, the menu bar and the
 * settings window, the dock.ini file, and the frame loop that drives them.
 */
#ifndef LITEDOCK_APP_H
#define LITEDOCK_APP_H

#include "core/config.h"

#define APP_MAX_ITEMS 64

typedef struct App {
    HINSTANCE inst;
    Config    cfg;
    AppEntry  apps[APP_MAX_ITEMS];
    int       napps;
    wchar_t   cfg_path[MAX_PATH];
    bool      dark;            /* resolved theme */
    bool      fullscreen;      /* a full-screen app covers the selected display */
    HWND      last_app;        /* last foreground window that is not ours */
} App;

extern App app;

/* something changed: render a frame soon */
void app_wake(void);
/* the settings window changed a value: apply it everywhere now and save it
   to dock.ini a moment later */
void app_set_config(const Config *c);
/* re-read dock.ini (after a pin, unpin or an edit by hand) */
void app_reload(void);
bool app_set_pin_icon(int entry, const wchar_t *path, const wchar_t *icon);
void app_open_settings(void);
void app_edit_ini(void);
void app_quit(void);

bool app_startup_enabled(void);
void app_set_startup(bool on);

/* is hwnd one of our own windows? */
bool app_owns(HWND h);
/* run one frame of the dock and menu bar now (popups call this from their
   own loop) and whether anything is animating */
void app_frame_now(void);
bool app_busy(void);
/* our visible windows, for leaving them out of glass captures */
int  app_windows(HWND *out, int cap);

#endif
