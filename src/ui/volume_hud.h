#ifndef DOCK_VOLUME_HUD_H
#define DOCK_VOLUME_HUD_H

#include "core/common.h"

void volume_hud_show(float level, bool mute);
void volume_hud_show_brightness(float level);
void volume_hud_show_layout(const wchar_t *country, const wchar_t *name);
void volume_hud_show_message(const wchar_t *glyph, const wchar_t *title);
void volume_hud_show_media(DWORD key);
void volume_hud_frame(float dt);
bool volume_hud_busy(void);

#endif
