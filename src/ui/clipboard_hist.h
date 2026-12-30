#ifndef DOCK_CLIPBOARD_HIST_H
#define DOCK_CLIPBOARD_HIST_H

#include "core/common.h"

int  clipboard_hist_count(void);
void clipboard_hist_capture(HWND owner);
void clipboard_hist_clear(void);
void clipboard_hist_open(RECT anchor);

#endif
