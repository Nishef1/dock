#ifndef DOCK_SHELF_H
#define DOCK_SHELF_H

#include "core/common.h"
#include <shellapi.h>

typedef struct PopupBar PopupBar;

int  shelf_count(void);
bool shelf_dragging(void);
int  shelf_add_drop(HDROP drop);
void shelf_set_hover(bool over);
void shelf_clear(void);
int  shelf_open(RECT anchor, const PopupBar *bar);

#endif
