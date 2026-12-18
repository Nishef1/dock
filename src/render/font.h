/*
 * font.h - LiteDock's own text renderer for the bundled Inter font.
 *
 * Inter is drawn with stb_truetype, without hinting and with sub-pixel glyph
 * positions, which is how macOS draws text. Text that Inter cannot show
 * (Chinese, emoji...) falls back to GDI and the system fonts, in canvas.c;
 * Arabic script goes to the bundled Vazirmatn through GDI, which can shape it.
 */
#ifndef LITEDOCK_FONT_H
#define LITEDOCK_FONT_H

#include "render/image.h"

#define FONT_BUILTIN L"Inter"

/* true when face names the bundled font (or is empty, meaning the default) */
bool font_is_builtin(const wchar_t *face);
/* draws text into a coverage mask laid out like text_mask(): 1 px of padding
   on each side, the line's full height. Returns false (and leaves out empty)
   when a character is missing from the font, so the caller can fall back. */
bool font_mask(const wchar_t *text, int px_height, int weight, Mask *out);
/* family name of the bundled Persian font ("Vazirmatn"), or NULL when it
   could not be registered. GDI draws it: stb_truetype cannot shape Arabic. */
const wchar_t *font_persian(void);

#endif
