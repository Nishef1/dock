/* the SVG icons built into dock.exe; the table is generated from res/icons.list */
#ifndef LITEDOCK_ICONS_DATA_H
#define LITEDOCK_ICONS_DATA_H

typedef struct IconSvg {
    unsigned    code;   /* the key used in the source (a private code point) */
    const char *svg;
} IconSvg;

extern const IconSvg kIconSvgs[];
extern const int kIconSvgCount;

#endif
