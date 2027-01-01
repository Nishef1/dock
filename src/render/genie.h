#ifndef DOCK_GENIE_H
#define DOCK_GENIE_H

#include "core/common.h"

typedef enum GenieSide { GENIE_BOTTOM, GENIE_LEFT, GENIE_RIGHT } GenieSide;

typedef struct GenieScene {
    HWND overlay, source;
    SIZE size;
    RECT from, to;
    GenieSide side;
    float seconds;
} GenieScene;

bool  genie_start(const GenieScene *scene);
void  genie_aim(RECT to);
float genie_progress(void);
void  genie_stop(void);

#endif
