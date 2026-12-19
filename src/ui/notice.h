#ifndef LITEDOCK_NOTICE_H
#define LITEDOCK_NOTICE_H

#include "core/common.h"

void notice_preview(void);
void notice_device_event(WPARAM event, LPARAM detail);
void notice_shutdown(void);
void notice_frame(float dt);
bool notice_busy(void);
HWND notice_hwnd(void);

#endif
