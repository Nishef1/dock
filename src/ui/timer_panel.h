#ifndef DOCK_TIMER_PANEL_H
#define DOCK_TIMER_PANEL_H

#include "ui/popup.h"

void timer_panel_draw(Popup *p, Ui *u);
void timer_panel_tick(void);
unsigned timer_panel_due_ms(void);
bool timer_panel_badge(wchar_t out[16]);
void timer_panel_start_minutes(int minutes);

#endif
