#ifndef DOCK_THUMBNAIL_H
#define DOCK_THUMBNAIL_H

#include "core/common.h"
#include <dwmapi.h>

bool thumbnail_live(HTHUMBNAIL thumb, HWND source);
void thumbnail_place(HTHUMBNAIL thumb, RECT box, bool shown);

#endif
