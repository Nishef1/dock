/*
 * edges.h - the screen's edges and corners: the pointer at the top edge
 * brings back a hidden menu bar, and resting it in a corner runs that
 * corner's action (hot corners, as on macOS and GNOME).
 */
#ifndef LITEDOCK_EDGES_H
#define LITEDOCK_EDGES_H

#include "core/common.h"

/* watch the pointer only while something needs it; call after a settings change */
void edges_apply(void);
void edges_stop(void);

#endif
