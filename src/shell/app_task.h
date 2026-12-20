#ifndef DOCK_APP_TASK_H
#define DOCK_APP_TASK_H

#include "core/item.h"

typedef struct AppTaskTarget {
    HWND window;
    DWORD pid;
    FILETIME created;
} AppTaskTarget;

bool apps_task_target(const Item *item, AppTaskTarget *target);
HANDLE apps_task_open(const AppTaskTarget *target);
bool apps_task_terminate(HANDLE process, const AppTaskTarget *target);

#endif
