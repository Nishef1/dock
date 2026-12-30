#ifndef DOCK_SWITCHER_H
#define DOCK_SWITCHER_H

#include "core/common.h"

void switcher_key(DWORD key, wchar_t typed);
void switcher_note_foreground(HWND window);
void switcher_expose(HWND target);

#endif
