#ifndef LITEDOCK_TRAY_MIRROR_H
#define LITEDOCK_TRAY_MIRROR_H

#include "core/common.h"
#include "tray_pixels.h"

#define TRAY_MIRROR_MAX 16
#define WM_TRAY_MIRROR (WM_APP + 56)

typedef struct TrayMirrorEntry {
    uint64_t id;
    wchar_t name[96];
    bool has_pixels;
    int size;                /* cropped native size; px holds size*size pixels */
    uint32_t px[TRAY_PX * TRAY_PX];
} TrayMirrorEntry;

void tray_mirror_request(HWND notify, int limit);
void tray_mirror_invoke(const TrayMirrorEntry *item);
void tray_mirror_open_context(const TrayMirrorEntry *item);
int  tray_mirror_snapshot(TrayMirrorEntry *out);
bool tray_mirror_copy_diagnostics(HWND owner);
void tray_mirror_stop(void);

#endif
