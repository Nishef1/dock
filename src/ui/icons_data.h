#ifndef LITEDOCK_ICONS_DATA_H
#define LITEDOCK_ICONS_DATA_H
#include <wchar.h>

typedef struct IconSvg {
    unsigned    code;
    const char *svg;
    const wchar_t *alias;
} IconSvg;

extern const IconSvg kIconSvgs[];
extern const int kIconSvgCount;

#endif
