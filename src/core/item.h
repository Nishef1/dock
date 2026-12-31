#ifndef DOCK_ITEM_H
#define DOCK_ITEM_H

#include "common.h"
#include "render/image.h"

#define ITEM_MAX_WINDOWS 24

typedef enum { ITEM_APP = 0, ITEM_SEPARATOR = 1, ITEM_WINDOW = 2 } ItemKind;

typedef struct Item {
    ItemKind kind;
    bool     pinned;
    bool     alive;
    bool     recycle_bin;
    int      entry;
    wchar_t  path[PATH_CAP];
    wchar_t  args[512];
    wchar_t  icon_file[MAX_PATH];
    wchar_t  label[128];
    wchar_t  match_exe[MAX_PATH];
    wchar_t  match_aumid[256];
    IconMips icon;
    bool     has_icon;

    HWND     transient_window;
    DWORD    transient_pid;
    HWND     wins[ITEM_MAX_WINDOWS], order[ITEM_MAX_WINDOWS];
    int      nwin, minimized;
    HANDLE   thumb, thumb_low;
    RECT     thumb_box;
    bool     thumb_shown, thumb_live;
    bool     attention;

    float    presence;
    float    presence_target;
    float    bounce_t;
    float    front, front_vel;
    bool     seen;
} Item;

#endif
