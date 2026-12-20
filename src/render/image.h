#ifndef LITEDOCK_IMAGE_H
#define LITEDOCK_IMAGE_H

#include "core/common.h"
#include <stdlib.h>

enum { IMAGE_PAGE_THRESHOLD = 128 * 1024 / sizeof(uint32_t) };

static inline uint32_t *image_pixels_alloc(size_t count, bool zero)
{
    if (!count || count > SIZE_MAX / sizeof(uint32_t)) return NULL;
    if (count >= IMAGE_PAGE_THRESHOLD)
        return VirtualAlloc(NULL, count * sizeof(uint32_t), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    return zero ? calloc(count, sizeof(uint32_t)) : malloc(count * sizeof(uint32_t));
}

static inline void image_pixels_free(uint32_t *pixels, size_t count)
{
    if (!pixels) return;
    if (count >= IMAGE_PAGE_THRESHOLD)
        VirtualFree(pixels, 0, MEM_RELEASE);
    else
        free(pixels);
}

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
