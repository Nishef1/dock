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

/* open Launchpad; search starts with the keyboard in the search field */
void launchpad_show(bool search);
/* read the app list again in the background (settings changed the folders) */
void launchpad_refresh(void);

#endif
