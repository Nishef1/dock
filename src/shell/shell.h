#ifndef LITEDOCK_SHELL_H
#define LITEDOCK_SHELL_H

#include "core/item.h"
#include "workspace_policy.h"
#include <stdint.h>


bool icon_load(const wchar_t *path, int max_px, IconMips *out);
typedef struct { int64_t lookup, acquire, convert, finish; } IconLoadTiming;
bool icon_load_timed(const wchar_t *path, int max_px, IconMips *out, IconLoadTiming *timing);
bool icon_load_without_shadow(const wchar_t *path, int max_px, IconMips *out);
bool icon_load_file(const wchar_t *path, int max_px, IconMips *out);
void icon_free(IconMips *m);
bool icon_from_image(Image *base, IconMips *out);
const Image *icon_pick(const IconMips *m, float size);
bool exe_description(const wchar_t *exe, wchar_t *out, int cap);
void item_resolve(Item *it);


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
int apps_workspace_state(int *active);
typedef struct WorkspaceWindow {
    HWND window;
    int desktop;
} WorkspaceWindow;

typedef struct WorkspaceSnapshot {
    int count, current, n;
    uint64_t overflow;
    WorkspaceWindow windows[WORKSPACE_WINDOWS];
} WorkspaceSnapshot;

void apps_workspace_snapshot(WorkspaceSnapshot *snapshot);
bool apps_workspace_contains(HWND window);
bool launch_item(const Item *it);
bool apps_can_run_as_admin(const Item *it);
bool apps_run_as_admin(const Item *it, HWND owner);


typedef struct ProjectPath {
    wchar_t path[MAX_PATH];
    FILETIME modified;
    bool folder;
} ProjectPath;

bool folder_pick(HWND owner, const wchar_t *title, wchar_t out[MAX_PATH]);
int project_folders(const wchar_t *root, ProjectPath **out);
bool vscode_app(const Item *it, bool *insiders);
int vscode_recent(bool insiders, ProjectPath *out, int cap);
bool folder_path(const wchar_t *path, wchar_t *out, int cap);
bool is_recycle_bin(const wchar_t *path);
bool recycle_bin_empty(void);

#endif
