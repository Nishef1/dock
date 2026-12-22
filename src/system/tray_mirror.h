#ifndef LITEDOCK_TRAY_MIRROR_H
#define LITEDOCK_TRAY_MIRROR_H

#include "core/common.h"
#include "tray_pixels.h"

#define TRAY_MIRROR_MAX 32
#define WM_TRAY_MIRROR (WM_APP + 56)

typedef struct TrayMirrorEntry {
    uint64_t id;
    RECT bounds;
    wchar_t name[96];
    bool has_pixels, hidden, cached;
    uint32_t source;
    wchar_t key[64];
    uint8_t lightness;
    int size;
    uint32_t px[TRAY_PX * TRAY_PX];
} TrayMirrorEntry;

void tray_mirror_request(HWND notify);
void tray_mirror_changed(bool rescan);
void tray_mirror_invoke(const TrayMirrorEntry *item, POINT anchor);
void tray_mirror_open_context(const TrayMirrorEntry *item, POINT anchor);
int  tray_mirror_snapshot(TrayMirrorEntry *out, int previous, bool *layout_changed);
bool tray_mirror_copy_diagnostics(HWND owner);
void tray_mirror_stop(bool clear);

#endif
