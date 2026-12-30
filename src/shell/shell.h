#ifndef DOCK_SHELL_H
#define DOCK_SHELL_H

#include "core/item.h"


bool icon_load(const wchar_t *path, int max_px, IconMips *out);
typedef struct { int64_t lookup, acquire, convert, finish; } IconLoadTiming;
bool icon_load_timed(const wchar_t *path, int max_px, IconMips *out, IconLoadTiming *timing);
bool icon_load_without_shadow(const wchar_t *path, int max_px, IconMips *out);
bool icon_load_file(const wchar_t *path, int max_px, IconMips *out);
bool icon_from_window(HWND window, IconMips *out);
void icon_free(IconMips *m);
bool icon_from_image(Image *base, bool shadow, IconMips *out);
const Image *icon_pick(const IconMips *m, float size);
bool exe_description(const wchar_t *exe, wchar_t *out, int cap);
void item_resolve(Item *it);
typedef bool (*ShellAppVisitor)(const wchar_t *name, const wchar_t *path, void *ctx);
void apps_visit_start(ShellAppVisitor visit, void *ctx);


typedef struct ScanResult {
    bool changed;
    bool added;
} ScanResult;

ScanResult apps_scan(Item *items, int *count, int cap, bool show_running,
                     const HWND *self, int nself, HWND settings);
bool apps_owns_window(const Item *it, HWND h);
void apps_click(Item *it);
void apps_close(Item *it);
void apps_activate(HWND h);
void apps_minimize(HWND h);
bool apps_place(HWND h, RECT visible);
RECT apps_visible_bounds(HWND h);
typedef struct SwitchWindow {
    HWND    hwnd;
    wchar_t title[160];
    wchar_t exe[MAX_PATH];
    wchar_t aumid[256];
} SwitchWindow;
int apps_switch_windows(SwitchWindow *out, int cap, HMONITOR only, HWND settings);
enum { WORKSPACE_MAX = 8, WORKSPACE_APPS = 12 };
typedef struct WorkspaceApps {
    int     count, current;
    int     apps[WORKSPACE_MAX];
    wchar_t exe[WORKSPACE_MAX][WORKSPACE_APPS][MAX_PATH];
} WorkspaceApps;
bool apps_workspace_snapshot(WorkspaceApps *out);
void window_process_path(HWND h, wchar_t *out, DWORD cap);
int apps_menu_windows(HWND target, HWND *windows, int cap);
bool launch_item(const Item *it);
bool apps_can_run_as_admin(const Item *it);
bool apps_run_as_admin(const Item *it, HWND owner);
bool apps_windows_menu(const Item *it, HWND owner, POINT pt);


typedef struct ProjectPath {
    wchar_t path[MAX_PATH];
    FILETIME modified;
    bool folder, frequent;
} ProjectPath;

int apps_recent(const Item *app_item, ProjectPath *out, int cap);

bool folder_pick(HWND owner, const wchar_t *title, wchar_t out[MAX_PATH]);
int project_folders(const wchar_t *root, ProjectPath **out);
bool vscode_app(const Item *it, bool *insiders);
bool vscode_local_path(const char *uri, wchar_t path[MAX_PATH]);
int vscode_recent(bool insiders, ProjectPath *out, int cap);
bool folder_path(const wchar_t *path, wchar_t *out, int cap);
bool is_recycle_bin(const wchar_t *path);
int recycle_bin_state(void);

#endif
