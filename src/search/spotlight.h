/*
 * spotlight.h - the search window: apps and files as you type.
 *
 * Apps come from Launchpad's list, files and folders from LiteDock's own
 * index (index.h). Windows Search is not used.
 */
#ifndef LITEDOCK_SPOTLIGHT_H
#define LITEDOCK_SPOTLIGHT_H

#include "core/common.h"

/* open the search window (or close it when it is open) */
void spotlight_toggle(void);
bool spotlight_open(void);

#endif
