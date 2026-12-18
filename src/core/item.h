/*
 * item.h - one tile in the dock: a pinned app, a running app or a separator.
 */
#ifndef LITEDOCK_ITEM_H
#define LITEDOCK_ITEM_H

#include "common.h"
#include "render/image.h"

#define ITEM_MAX_WINDOWS 24

typedef enum { ITEM_APP = 0, ITEM_SEPARATOR = 1 } ItemKind;

typedef struct Item {
    ItemKind kind;
    bool     pinned;
    bool     alive;               /* false: fading out, removed when invisible */
    bool     recycle_bin;
    bool     recent;              /* not running, kept in the recent-apps area */
    int      entry;               /* [apps] entry index in dock.ini, -1 if not pinned */
    wchar_t  path[PATH_CAP];      /* what we launch (file, .lnk, folder, shell:) */
    wchar_t  args[512];
    wchar_t  icon_file[MAX_PATH];
    wchar_t  label[128];
    wchar_t  match_exe[MAX_PATH]; /* lower-case exe path used to find windows */
    wchar_t  match_aumid[256];    /* AppUserModelID used to find windows     */
    IconMips icon;
    bool     has_icon;

    HWND     wins[ITEM_MAX_WINDOWS];
    int      nwin;
    bool     attention;           /* a window flashed: show a badge until it is activated */
    ULONGLONG last_used;          /* GetTickCount64 when it last had a window */

    float    presence;            /* 0..1, animated */
    float    presence_target;
    float    bounce_t;            /* seconds since bounce began, <0 = idle */
    bool     seen;                /* scratch flag used while scanning windows */
} Item;

#endif
