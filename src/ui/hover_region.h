#ifndef LITEDOCK_HOVER_REGION_H
#define LITEDOCK_HOVER_REGION_H

#include <stdbool.h>

typedef struct HoverRegion {
    float left, top, right, bottom;
} HoverRegion;

#define HOVER_EVERYWHERE ((HoverRegion){-1e9f, -1e9f, 1e9f, 1e9f})
#define HOVER_NOWHERE ((HoverRegion){0.f, 0.f, 0.f, 0.f})

static inline bool hover_contains(const HoverRegion *r, float x, float y)
{
    return x >= r->left && x < r->right && y >= r->top && y < r->bottom;
}

static inline bool hover_test(HoverRegion *steady, float mx, float my,
                              float left, float top, float right, float bottom)
{
    HoverRegion target = {left, top, right, bottom};
    if (hover_contains(&target, mx, my)) {
        if (steady->left < left) steady->left = left;
        if (steady->top < top) steady->top = top;
        if (steady->right > right) steady->right = right;
        if (steady->bottom > bottom) steady->bottom = bottom;
        return true;
    }
    float before = left - mx, after = mx - right, above = top - my, below = my - bottom;
    float across = before > after ? before : after, along = above > below ? above : below;
    if (across >= along) {
        if (before > after) { if (steady->right > left) steady->right = left; }
        else if (steady->left < right) steady->left = right;
    } else if (above > below) {
        if (steady->bottom > top) steady->bottom = top;
    } else if (steady->top < bottom) steady->top = bottom;
    return false;
}

#endif
