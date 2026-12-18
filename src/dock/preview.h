/*
 * preview.h - live window previews above a dock icon, like the Windows
 * taskbar's: one thumbnail per window, click to switch, x to close.
 */
#ifndef LITEDOCK_PREVIEW_H
#define LITEDOCK_PREVIEW_H

#include "core/item.h"

/* show previews of the item's windows next to anchor (screen pixels);
   place is POP_ABOVE, POP_RIGHT or POP_LEFT */
void preview_show(const Item *it, RECT anchor, int place);
void preview_hide(void);
bool preview_visible(void);
/* is the preview showing this item's windows? */
bool preview_is_for(const Item *it);
HWND preview_hwnd(void);

#endif
