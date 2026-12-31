#ifndef DOCK_IMAGE_H
#define DOCK_IMAGE_H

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

static inline Rgba lerp_rgba(Rgba a, Rgba b, float t)
{
    return (Rgba){
        a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t
    };
}

bool image_alloc(Image *img, int w, int h);
void image_free(Image *img);
void mask_free(Mask *m);

void image_blur(Image *img, int radius);

#endif
