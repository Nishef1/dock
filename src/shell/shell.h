#ifndef LITEDOCK_SHELL_H
#define LITEDOCK_SHELL_H

#include "core/item.h"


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
bool launch_item(const Item *it);
bool apps_can_run_as_admin(const Item *it);
bool apps_run_as_admin(const Item *it, HWND owner);


bool folder_path(const wchar_t *path, wchar_t *out, int cap);
bool is_recycle_bin(const wchar_t *path);
bool recycle_bin_empty(void);

#endif
