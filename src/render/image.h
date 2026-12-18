/*
 * image.h - pixel types shared by the renderer and the icon loader.
 */
#ifndef LITEDOCK_IMAGE_H
#define LITEDOCK_IMAGE_H

#include "core/common.h"

/* 32-bit premultiplied BGRA, top-down, tightly packed. */
typedef struct Image {
    int w, h;
    uint32_t *px;
} Image;

/* 8-bit coverage mask (used for text). */
typedef struct Mask {
    int w, h;
    uint8_t *a;
} Mask;

/* A square icon kept as a small mip chain so any size can be drawn sharply,
   plus a pre-blurred silhouette used as its drop shadow. */
typedef struct IconMips {
    int   levels;
    Image lv[8];          /* lv[0] is the largest */
    Image shadow;         /* black, blurred; covers the icon plus shadow_pad on each side */
    float shadow_pad;     /* as a fraction of the icon size */
} IconMips;

/* Straight (non-premultiplied) colour, components 0..1. */
typedef struct Rgba {
    float r, g, b, a;
} Rgba;

bool image_alloc(Image *img, int w, int h);
void image_free(Image *img);
void mask_free(Mask *m);

/* separable box blur of a premultiplied image, run three times ~ gaussian */
void image_blur(Image *img, int radius);

#endif
