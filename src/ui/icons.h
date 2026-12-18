/*
 * icons.h - the icon set (Phosphor, drawn with NanoSVG).
 *
 * An icon is named by a one-character string such as GL_WIFI (ui.h); the
 * characters are private keys, listed in res/icons.list next to the Phosphor
 * icon each one stands for.
 */
#ifndef LITEDOCK_ICONS_H
#define LITEDOCK_ICONS_H

#include "render/image.h"

/* renders the icon to a px-by-px coverage mask; false if there is no such icon */
bool icon_mask(unsigned code, int px, Mask *out);
bool icon_exists(unsigned code);

#endif
