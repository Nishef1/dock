#ifndef LITEDOCK_GLASS_GEOMETRY_H
#define LITEDOCK_GLASS_GEOMETRY_H

typedef struct GlassBounds {
    long left, top, right, bottom;
} GlassBounds;

static inline GlassBounds glass_body_bounds(int x, int y, int width, int height, int inset_x, int inset_y)
{
    return (GlassBounds){x + inset_x, y + inset_y, x + width - inset_x, y + height - inset_y};
}

static inline float glass_texel_scale(int pixels, long extent)
{
    return extent > 0 ? (float)pixels / (float)extent : 0.f;
}

static inline float glass_texel_position(float position, float offset, float scale)
{
    return (position + offset) * scale;
}

#endif
