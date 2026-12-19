#ifndef LITEDOCK_LAUNCHPAD_H
#define LITEDOCK_LAUNCHPAD_H

#include "core/common.h"
#include "render/image.h"

void launchpad_show(bool search);
void launchpad_refresh(void);
void launchpad_add_folder(HWND owner, bool games);

typedef struct AppHit {
    wchar_t name[96];
    wchar_t path[300];
    int     score;
} AppHit;
int  launchpad_find(const wchar_t *query, AppHit *out, int cap);
const Image *launchpad_icon(const wchar_t *path, float px, int *budget, bool *pending);

#endif
