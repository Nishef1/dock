#ifndef DOCK_KEYS_H
#define DOCK_KEYS_H

#include "core/common.h"

enum { KEYS_LAYOUT = 1u, KEYS_LAUNCHER = 2u, KEYS_VOLUME = 4u, KEYS_SWITCHER = 8u, KEYS_INDICATORS = 16u };

void keys_apply(HWND target, UINT message, unsigned wanted);
void keys_switch_end(void);

#endif
