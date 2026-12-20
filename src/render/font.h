#ifndef LITEDOCK_FONT_H
#define LITEDOCK_FONT_H

#include "core/common.h"

#define FONT_BUILTIN L"Vazirmatn"
#define FONT_PREFERRED L"Inter"
#define FONT_DEFAULT L"Segoe UI Variable Text"

typedef wchar_t FontFamily[LF_FACESIZE];
int font_family_list(FontFamily **families);
bool font_available(const wchar_t *face);
bool font_configure(bool quality, bool bold, float scale);
int font_render_style(int *pixels, int *weight);
const wchar_t *font_face(const wchar_t *face);
const wchar_t *font_face_for_text(const wchar_t *face, const wchar_t *text);
const wchar_t *font_face_for_weight(const wchar_t *face, int *weight);

#endif
