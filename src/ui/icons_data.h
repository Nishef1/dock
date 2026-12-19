#ifndef LITEDOCK_ICONS_DATA_H
#define LITEDOCK_ICONS_DATA_H

typedef struct IconSvg {
    unsigned    code;
    const char *svg;
} IconSvg;

extern const IconSvg kIconSvgs[];
extern const int kIconSvgCount;

#endif
