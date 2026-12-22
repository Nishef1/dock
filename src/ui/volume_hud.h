#ifndef LITEDOCK_VOLUME_HUD_H
#define LITEDOCK_VOLUME_HUD_H

#include "core/common.h"

void volume_hud_show(float level, bool mute);
void volume_hud_show_layout(const wchar_t *country, const wchar_t *name);
void volume_hud_frame(float dt);
bool volume_hud_busy(void);

#endif