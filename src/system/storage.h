#ifndef LITEDOCK_STORAGE_H
#define LITEDOCK_STORAGE_H

#include "core/common.h"

#define STORAGE_DISK_MAX 8

typedef struct DiskInfo {
    int number;
    wchar_t model[64], bus[12], kind[8], letters[32];
    unsigned long long size, used, total;
    int celsius;
    float busy;
    double read_bps, write_bps;
} DiskInfo;

typedef struct StorageReader StorageReader;

StorageReader *storage_open(void);
int storage_sample(StorageReader *r, DiskInfo *out, int cap, bool refresh_devices);
void storage_close(StorageReader *r);

#endif
