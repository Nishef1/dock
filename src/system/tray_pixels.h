#ifndef LITEDOCK_TRAY_PIXELS_H
#define LITEDOCK_TRAY_PIXELS_H

#include <stdbool.h>
#include <stdint.h>

/* largest capture the matte handles; the buffer in TrayMirrorEntry is this big */
#define TRAY_PX 48

/* Cut the top-left n*n block of src into a packed n*n premultiplied BGRA image
   in out (rows of n, the rest of out untouched). n must be in [2, TRAY_PX].
   Returns false when no icon was found (or the whole capture is foreground). */
bool tray_pixels(const uint32_t *src, int n, uint32_t *out);
int tray_trim(uint32_t *px, int n);

#endif
