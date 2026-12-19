/*
 * launchpad.h - every app on the computer in one full-screen grid.
 *
 * Apps come from the shell's Applications folder (shell:AppsFolder: the Start
 * menu's desktop programs and Store apps), plus .exe and shortcut files in
 * folders the user adds in settings. The list is read on a worker thread.
 */
#ifndef LITEDOCK_LAUNCHPAD_H
#define LITEDOCK_LAUNCHPAD_H

#include "core/common.h"
#include "render/image.h"

/* open Launchpad; search starts with the keyboard in the search field */
void launchpad_show(bool search);
/* read the app list again in the background (settings changed the folders) */
void launchpad_refresh(void);
#define WM_LAUNCHPAD_WARM (WM_APP + 73)
void launchpad_warm_start(HWND notify);
void launchpad_warm_icons(UINT dpi);

/* apps whose names match a query, best first (Spotlight uses the same list) */
typedef struct AppHit {
    wchar_t name[96];
    wchar_t path[300];
    int     score;
} AppHit;
int  launchpad_find(const wchar_t *query, AppHit *out, int cap);
/* an app's icon from Launchpad's cache; loads at most *budget new icons and
   returns NULL with *pending set for one it had no budget for yet */
const Image *launchpad_icon(const wchar_t *path, float px, int *budget, bool *pending);

#endif
