#ifndef DOCK_QUICKLOOK_H
#define DOCK_QUICKLOOK_H

#include "core/common.h"

enum { QUICKLOOK_PATH = 300, QUICKLOOK_NAME = 128 };
typedef bool (*QuickLookStep)(int direction, wchar_t path[QUICKLOOK_PATH], wchar_t name[QUICKLOOK_NAME]);

void quicklook_run(const RECT *anchor, const wchar_t *path, const wchar_t *name, QuickLookStep step);
bool quicklook_explorer(HWND view);

#endif
