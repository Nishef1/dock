#ifndef DOCK_APPEARANCE_H
#define DOCK_APPEARANCE_H

#include <stdbool.h>

enum { STYLE_GLASS = 0, STYLE_FROSTED, STYLE_BLUR, STYLE_ACRYLIC, STYLE_SOLID, STYLE_CLEAR };
enum { THEME_AUTO = 0, THEME_LIGHT, THEME_DARK };

typedef enum AppearanceSurface { SURFACE_DOCK, SURFACE_MENUBAR, SURFACE_POPUP } AppearanceSurface;

typedef struct GlassParams {
    bool dark;
    float tint, refraction, highlight, saturation, scale, background_limit, rim;
    float glow, glow_x, glow_y, glow_radius;
} GlassParams;

static inline bool appearance_dark(int theme, bool system_dark)
{
    return theme == THEME_DARK || (theme == THEME_AUTO && system_dark);
}

static inline int appearance_surface_style(int style, bool transparency)
{
    return transparency ? style : STYLE_SOLID;
}

static inline int appearance_popup_style(bool menu, int dock_style, int bar_style)
{
    int style = menu ? bar_style : dock_style;
    return style == STYLE_CLEAR ? STYLE_GLASS : style;
}

static inline float appearance_blur(AppearanceSurface surface, int style, float blur)
{
    if (style == STYLE_GLASS) {
        if (surface == SURFACE_POPUP) return 12.f + (blur < 4.f ? 4.f : blur);
        if (blur <= 0.f) return 0.f;
        float floor = surface == SURFACE_MENUBAR ? 8.f : 6.f;
        return blur < floor ? floor : blur;
    }
    if (surface == SURFACE_POPUP) {
        if (style == STYLE_FROSTED) return 36.f + blur;
        if (style == STYLE_ACRYLIC) return 42.f + blur;
        if (style == STYLE_BLUR) return 30.f + blur;
        return 26.f + blur;
    }
    float minimum = style == STYLE_FROSTED ? 16.f : surface == SURFACE_MENUBAR ? 8.f : 0.f;
    return blur < minimum ? minimum : blur;
}

static inline float appearance_fraction(float percent)
{
    if (!(percent > 0.f)) return 0.f;
    return percent >= 100.f ? 1.f : percent / 100.f;
}

static inline float appearance_luma(float r, float g, float b)
{
    return 0.2126f * r + 0.7152f * g + 0.0722f * b;
}

static inline GlassParams appearance_glass(AppearanceSurface surface, int style, bool dark,
                                          float scale, float tint, float refraction, float highlight)
{
    float milk = appearance_fraction(tint), bend = appearance_fraction(refraction);
    float shine = appearance_fraction(highlight);
    bool frosted = style == STYLE_FROSTED;
    GlassParams p = {dark, 0.f, 0.f, 0.f, 1.f, scale, 0.f, 0.f, 0.f, 0.f, 0.f, 0.f};
    if (style == STYLE_GLASS) {
        bool bar = surface == SURFACE_MENUBAR;
        p.tint = (dark ? 0.60f : 0.53f) + milk * 0.35f;
        if (surface == SURFACE_DOCK) p.tint = dark ? 0.46f + milk * 0.50f : 0.24f + milk * 0.56f;
        if (milk < .14f) {
            float floor = surface == SURFACE_POPUP ? (dark ? .28f : .22f) : 0.f;
            p.tint = floor + (p.tint - floor) * (milk / .14f);
        }
        p.refraction = bend * (bar ? 7.f : 13.f) * scale;
        p.highlight = shine * 1.6f;
        p.rim = shine * 0.58f;
        p.saturation = 1.65f;
        if (surface != SURFACE_DOCK) p.background_limit = dark ? 0.40f : 0.60f;
    } else if (surface == SURFACE_DOCK) {
        p.tint = milk * (frosted ? 1.6f : 0.80f) + (frosted ? 0.18f : 0.04f);
        p.refraction = bend * (frosted ? 3.f : 9.f) * scale;
        p.highlight = shine;
        p.saturation = 1.15f;
    } else if (surface == SURFACE_MENUBAR) {
        p.tint = (frosted ? 0.34f : 0.12f) + milk * 0.65f;
        p.refraction = bend * (frosted ? 2.2f : 7.f) * scale;
        p.highlight = shine * (frosted ? 0.55f : 0.90f);
        p.saturation = frosted ? 1.0f : 1.12f;
        p.background_limit = dark ? 0.39f : 0.64f;
    } else {
        p.tint = (dark ? 0.40f : 0.48f) + milk * 0.25f;
        p.refraction = bend * 7.f * scale;
        p.highlight = shine * 0.55f;
        p.saturation = 1.28f;
        if (frosted) {
            p.tint += 0.12f;
            p.refraction *= 0.3f;
        } else if (style == STYLE_BLUR || style == STYLE_ACRYLIC) {
            p.tint += style == STYLE_ACRYLIC ? 0.16f : 0.04f;
            p.refraction = 0.f;
            p.highlight *= 0.2f;
        }
    }
    return p;
}

static inline float appearance_readable_tint(const GlassParams *p, float tint, float backdrop, float fill)
{
    if (!(p->background_limit > 0.f)) return tint;
    float limit = p->background_limit;
    float blended = backdrop + (fill - backdrop) * tint;
    if (p->dark ? blended > limit && fill < limit : blended < limit && fill > limit)
        return (limit - backdrop) / (fill - backdrop);
    return tint;
}

#endif
