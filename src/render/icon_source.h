#ifndef LITEDOCK_ICON_SOURCE_H
#define LITEDOCK_ICON_SOURCE_H
#include "image.h"

/* Render the actual Windows icon into a freshly allocated premultiplied image.
   Caller owns the resulting pixels and its original HICON. */
bool icon_render_hicon(HICON icon, Image *out);
#endif
