#ifndef LITEDOCK_TRAY_PIXELS_H
#define LITEDOCK_TRAY_PIXELS_H

#include <stdbool.h>
#include <stdint.h>

#define TRAY_PX 48

bool tray_pixels(const uint32_t *src, int n, uint32_t *out);
int tray_trim(uint32_t *px, int n);

uint8_t tray_pixels_lightness(const uint32_t *px, int n);

#endif
