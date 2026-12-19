#ifndef LITEDOCK_PREVIEW_H
#define LITEDOCK_PREVIEW_H

#include "core/item.h"

void preview_show(const Item *it, RECT anchor, int place);
void preview_hide(void);
bool preview_visible(void);
bool preview_is_for(const Item *it);
HWND preview_hwnd(void);

#endif
