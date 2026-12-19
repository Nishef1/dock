/*
 * shell.h - talking to the Windows shell: app icons and names, which apps
 * are running, launching and activating them, folders and the Recycle Bin.
 */
#ifndef LITEDOCK_SHELL_H
#define LITEDOCK_SHELL_H

#include "core/item.h"

/* ---------- icons.c ---------- */

/* the shell's icon for a path, as a mip chain whose largest level is at
   least max_px, plus a soft shadow silhouette */
bool icon_load(const wchar_t *path, int max_px, IconMips *out);
typedef struct { int64_t lookup, acquire, convert, finish; } IconLoadTiming;
bool icon_load_timed(const wchar_t *path, int max_px, IconMips *out, IconLoadTiming *timing);
bool icon_load_without_shadow(const wchar_t *path, int max_px, IconMips *out);
bool icon_load_file(const wchar_t *path, int max_px, IconMips *out);
void icon_free(IconMips *m);
bool icon_from_image(Image *base, IconMips *out);
const Image *icon_pick(const IconMips *m, float size);
bool exe_description(const wchar_t *exe, wchar_t *out, int cap);
/* fill label and match keys of an item from its path */
void item_resolve(Item *it);

/* ---------- apps.c ---------- */

typedef struct ScanResult {
    bool changed;   /* any item's running state changed */
    bool added;     /* new running items were appended */
} ScanResult;

/* match top-level windows to items; unpinned running apps are appended when
   show_running is set; closed apps are not kept. */
ScanResult apps_scan(Item *items, int *count, int cap, bool show_running,
                     const HWND *self, int nself);
bool apps_owns_window(const Item *it, HWND h);
void apps_click(Item *it);
void apps_close(Item *it);
void apps_activate(HWND h);
bool launch_item(const Item *it);

/* ---------- folders.c ---------- */

/* file-system folder behind a path (also shell:Downloads and the like) */
bool folder_path(const wchar_t *path, wchar_t *out, int cap);
bool is_recycle_bin(const wchar_t *path);
bool recycle_bin_empty(void);

#endif
