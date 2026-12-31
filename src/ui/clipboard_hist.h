#ifndef DOCK_CLIPBOARD_HIST_H
#define DOCK_CLIPBOARD_HIST_H

#include "core/common.h"

typedef struct PopupBar PopupBar;

int  clipboard_hist_count(void);
void clipboard_hist_load(void);
void clipboard_hist_capture(HWND owner);
void clipboard_hist_clear(void);
int  clipboard_hist_open(RECT anchor, const PopupBar *bar);
void clipboard_hist_open_snippets(RECT anchor);
int  clipboard_snippets_match(const wchar_t *query, wchar_t (*triggers)[32], wchar_t (*expanded)[256], int cap);

#endif
