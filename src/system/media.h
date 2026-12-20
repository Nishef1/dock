#ifndef DOCK_MEDIA_H
#define DOCK_MEDIA_H
#include "core/common.h"
#include "media_model.h"
#include <wchar.h>

enum { MEDIA_PLAY = 1, MEDIA_PAUSE, MEDIA_TOGGLE, MEDIA_PREVIOUS, MEDIA_NEXT, MEDIA_SEEK, MEDIA_SOURCE };
#define MEDIA_BIT(x) (1u << (x))
#define MEDIA_ART_SIDE 48
#define WM_MEDIA_CHANGED (WM_APP + 57)
typedef struct {
    wchar_t title[200], artist[120], source[96];
    uint64_t token, track;
    int64_t position, start, end, left, right, updated;
    double rate;
    unsigned controls, count, index;
    int status;
    bool ready, connected, playing, have_time, rejected, have_art, bar_visible;
    uint32_t artwork[MEDIA_ART_SIDE * MEDIA_ART_SIDE];
} MediaState;

void media_watch(bool visible);
void media_watch_menubar(HWND bar);
void media_state(MediaState *state);
void media_timeline_state(MediaState *state);
bool media_action(uint64_t token, int action, int64_t target);
int64_t media_now(void);
#endif
