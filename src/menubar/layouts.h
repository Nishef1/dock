#ifndef DOCK_LAYOUTS_H
#define DOCK_LAYOUTS_H

#include "core/common.h"

enum { LAYOUTS_MAX = 5, LAYOUT_LABEL = 80 };

bool layouts_save(HWND settings);
int  layouts_list(wchar_t label[LAYOUTS_MAX][LAYOUT_LABEL], int slot[LAYOUTS_MAX]);
void layouts_restore(int slot, HWND settings);
void layouts_forget(void);
void layouts_tile_active(int layout);
void layouts_restore_active(void);

#endif
