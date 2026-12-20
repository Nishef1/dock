#ifndef DOCK_ICON_WORKER_H
#define DOCK_ICON_WORKER_H
#include "shell.h"

typedef struct IconWorker {
    HANDLE input, output, child;
    bool failed;
} IconWorker;

typedef enum IconWorkerResult {
    ICON_WORKER_ERROR = -1, ICON_WORKER_MISSING = 0, ICON_WORKER_READY = 1
} IconWorkerResult;

IconWorkerResult icon_worker_load(IconWorker *worker, const wchar_t *path, unsigned size, IconMips *mips, IconLoadTiming *timing);
void icon_worker_stop(IconWorker *worker);
int icon_worker_run(void);
#endif
