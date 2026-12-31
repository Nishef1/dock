#include "thumbnail.h"
#include <math.h>

bool thumbnail_live(HTHUMBNAIL thumb, HWND window)
{
    SIZE source = { 0, 0 };
    if (!thumb || FAILED(DwmQueryThumbnailSourceSize(thumb, &source))) return false;
    if (!IsIconic(window)) return true;
    WINDOWPLACEMENT placement = { .length = sizeof placement };
    if (!GetWindowPlacement(window, &placement)) return source.cy >= 60;
    RECT normal = placement.rcNormalPosition;
    return source.cx * 2 >= normal.right - normal.left && source.cy * 2 >= normal.bottom - normal.top;
}

void thumbnail_crop(HTHUMBNAIL thumb, RECT source, RECT box, BYTE opacity, bool shown)
{
    if (!thumb) return;
    DWM_THUMBNAIL_PROPERTIES properties = {0};
    properties.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
    if (source.right > source.left && source.bottom > source.top) properties.dwFlags |= DWM_TNP_RECTSOURCE;
    properties.rcSource = source;
    properties.rcDestination = box;
    properties.fVisible = shown;
    properties.opacity = opacity;
    properties.fSourceClientAreaOnly = FALSE;
    DwmUpdateThumbnailProperties(thumb, &properties);
}

void thumbnail_place(HTHUMBNAIL thumb, RECT box, bool shown)
{
    if (!thumb) return;
    SIZE source = { 0, 0 };
    DwmQueryThumbnailSourceSize(thumb, &source);
    if (source.cx > 0 && source.cy > 0) {
        float width = (float)(box.right - box.left), height = (float)(box.bottom - box.top);
        float scale = fminf(width / (float)source.cx, height / (float)source.cy);
        int w = (int)((float)source.cx * scale), h = (int)((float)source.cy * scale);
        box.left += (LONG)((width - (float)w) * 0.5f);
        box.top += (LONG)((height - (float)h) * 0.5f);
        box.right = box.left + w;
        box.bottom = box.top + h;
    }
    thumbnail_crop(thumb, (RECT){ 0, 0, source.cx, source.cy }, box, 255, shown);
}
