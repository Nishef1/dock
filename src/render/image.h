#ifndef LITEDOCK_IMAGE_H
#define LITEDOCK_IMAGE_H

#include "core/common.h"

typedef struct Image {
    int w, h;
    uint32_t *px;
} Image;

typedef struct Mask {
    int w, h;
    uint8_t *a;
} Mask;

typedef struct IconMips {
    int   levels;
    Image lv[8];
    Image shadow;
    float shadow_pad;
} IconMips;

typedef struct Rgba {
    float r, g, b, a;
} Rgba;

bool image_alloc(Image *img, int w, int h);
void image_free(Image *img);
void mask_free(Mask *m);

void image_blur(Image *img, int radius);

#endif
