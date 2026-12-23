#ifndef LITEDOCK_KEYS_H
#define LITEDOCK_KEYS_H

#include "core/common.h"

enum { KEYS_LAYOUT = 1u, KEYS_LAUNCHER = 2u, KEYS_VOLUME = 4u };

void keys_apply(HWND target, UINT message, unsigned wanted);

#endif
