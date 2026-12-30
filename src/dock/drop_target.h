#ifndef DOCK_DROP_TARGET_H
#define DOCK_DROP_TARGET_H

#include "core/common.h"

typedef void (*DropHover)(POINT screen);
typedef void (*DropLeave)(void);

bool drop_target_register(HWND window, DropHover hover, DropLeave leave);
void drop_target_revoke(HWND window);

#endif
