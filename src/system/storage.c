#include "system/storage.h"
#include <windows.h>
#include <winioctl.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

struct StorageReader {
    PDH_HQUERY query;
    PDH_HCOUNTER idle, read, write;
    DiskInfo disks[STORAGE_DISK_MAX];
    int count;
    bool primed;
};

static const wchar_t *bus_name(STORAGE_BUS_TYPE type)
{
    switch (type) {
    case BusTypeNvme: return L"NVMe";
    case BusTypeSata: case BusTypeAta: case BusTypeAtapi: return L"SATA";
    case BusTypeUsb: return L"USB";
    case BusTypeScsi: case BusTypeSas: return L"SCSI";
    case BusTypeSd: case BusTypeMmc: return L"Card";
    case BusTypeVirtual: case BusTypeFileBackedVirtual: return L"Virtual";
    default: return L"Disk";
    }
}

static void trim_copy(wchar_t *out, int cap, const char *text)
{
    while (*text == ' ') text++;
    int n = MultiByteToWideChar(CP_ACP, 0, text, -1, out, cap);
    if (n <= 0) { out[0] = 0; return; }
    for (int i = (int)wcslen(out) - 1; i >= 0 && out[i] == L' '; i--) out[i] = 0;
}

static void read_device(DiskInfo *d)
{
    wchar_t path[48];
    swprintf(path, ARRAYSIZE(path), L"\\\\.\\PhysicalDrive%d", d->number);
    HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD got = 0;
    STORAGE_PROPERTY_QUERY q = {0};
    BYTE buf[1024];
    q.PropertyId = StorageDeviceProperty;
    q.QueryType = PropertyStandardQuery;
    if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof q, buf, sizeof buf, &got, NULL)) {
        const STORAGE_DEVICE_DESCRIPTOR *desc = (const void *)buf;
        char name[96] = {0};
        const char *vendor = desc->VendorIdOffset ? (const char *)buf + desc->VendorIdOffset : "";
        const char *product = desc->ProductIdOffset ? (const char *)buf + desc->ProductIdOffset : "";
        snprintf(name, sizeof name, "%s%s%s", vendor, vendor[0] && product[0] ? " " : "", product);
        trim_copy(d->model, ARRAYSIZE(d->model), name);
        wcscpy(d->bus, bus_name(desc->BusType));
    }
    q.PropertyId = StorageDeviceSeekPenaltyProperty;
    DEVICE_SEEK_PENALTY_DESCRIPTOR seek = {0};
    if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof q, &seek, sizeof seek, &got, NULL))
        wcscpy(d->kind, seek.IncursSeekPenalty ? L"HDD" : L"SSD");
    DISK_GEOMETRY_EX geometry = {0};
    if (DeviceIoControl(h, IOCTL_DISK_GET_DRIVE_GEOMETRY_EX, NULL, 0, &geometry, sizeof geometry, &got, NULL))
        d->size = (unsigned long long)geometry.DiskSize.QuadPart;
    CloseHandle(h);
}

static void read_temperature(DiskInfo *d)
{
    d->celsius = -1;
    wchar_t path[48];
    swprintf(path, ARRAYSIZE(path), L"\\\\.\\PhysicalDrive%d", d->number);
    HANDLE h = CreateFileW(path, 0, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    STORAGE_PROPERTY_QUERY q = {0};
    q.PropertyId = StorageDeviceTemperatureProperty;
    q.QueryType = PropertyStandardQuery;
    BYTE buf[256] = {0};
    DWORD got = 0;
    const STORAGE_TEMPERATURE_DATA_DESCRIPTOR *t = (const void *)buf;
    if (DeviceIoControl(h, IOCTL_STORAGE_QUERY_PROPERTY, &q, sizeof q, buf, sizeof buf, &got, NULL) &&
        t->InfoCount && t->TemperatureInfo[0].Temperature > 0 && t->TemperatureInfo[0].Temperature < 150)
        d->celsius = t->TemperatureInfo[0].Temperature;
    CloseHandle(h);
}

static void read_volumes(DiskInfo *d, const wchar_t *letters)
{
    d->used = d->total = 0;
    d->letters[0] = 0;
    for (const wchar_t *p = letters; *p; p++) {
        if (!iswalpha(*p)) continue;
        wchar_t root[4] = { *p, L':', L'\\', 0 };
        ULARGE_INTEGER avail, total, free_bytes;
        if (!GetDiskFreeSpaceExW(root, &avail, &total, &free_bytes) || free_bytes.QuadPart > total.QuadPart) continue;
        d->total += total.QuadPart;
        d->used += total.QuadPart - free_bytes.QuadPart;
        size_t len = wcslen(d->letters);
        if (len + 4 < ARRAYSIZE(d->letters)) swprintf(d->letters + len, ARRAYSIZE(d->letters) - len, L"%ls%lc:", len ? L" " : L"", *p);
    }
}

StorageReader *storage_open(void)
{
    StorageReader *r = calloc(1, sizeof *r);
    if (!r) return NULL;
    if (PdhOpenQueryW(NULL, 0, &r->query) != ERROR_SUCCESS) { free(r); return NULL; }
    if (PdhAddEnglishCounterW(r->query, L"\\PhysicalDisk(*)\\% Idle Time", 0, &r->idle) != ERROR_SUCCESS) r->idle = NULL;
    if (PdhAddEnglishCounterW(r->query, L"\\PhysicalDisk(*)\\Disk Read Bytes/sec", 0, &r->read) != ERROR_SUCCESS) r->read = NULL;
    if (PdhAddEnglishCounterW(r->query, L"\\PhysicalDisk(*)\\Disk Write Bytes/sec", 0, &r->write) != ERROR_SUCCESS) r->write = NULL;
    PdhCollectQueryData(r->query);
    return r;
}

void storage_close(StorageReader *r)
{
    if (!r) return;
    PdhCloseQuery(r->query);
    free(r);
}

typedef enum Metric { METRIC_IDLE, METRIC_READ, METRIC_WRITE } Metric;

static void apply_counter(StorageReader *r, PDH_HCOUNTER counter, Metric metric, bool discover, wchar_t (*letters_by_disk)[32])
{
    if (!counter) return;
    DWORD bytes = 0, count = 0;
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes, &count, NULL) != (PDH_STATUS)PDH_MORE_DATA || !bytes || bytes > (1u << 20)) return;
    PDH_FMT_COUNTERVALUE_ITEM_W *items = malloc(bytes);
    if (!items) return;
    if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes, &count, items) == ERROR_SUCCESS)
        for (DWORD i = 0; i < count; i++) {
            const PDH_FMT_COUNTERVALUE *v = &items[i].FmtValue;
            int number;
            if ((v->CStatus != PDH_CSTATUS_VALID_DATA && v->CStatus != PDH_CSTATUS_NEW_DATA) ||
                !items[i].szName || swscanf(items[i].szName, L"%d", &number) != 1) continue;
            int at = -1;
            for (int k = 0; k < r->count; k++) if (r->disks[k].number == number) at = k;
            if (at < 0 && discover && r->count < STORAGE_DISK_MAX) {
                at = r->count++;
                memset(&r->disks[at], 0, sizeof r->disks[at]);
                r->disks[at].number = number;
                r->disks[at].celsius = -1;
                read_device(&r->disks[at]);
            }
            if (at < 0) continue;
            DiskInfo *d = &r->disks[at];
            if (metric == METRIC_IDLE) {
                double busy = 100.0 - v->doubleValue;
                d->busy = (float)(busy < 0.0 ? 0.0 : busy > 100.0 ? 100.0 : busy);
                const wchar_t *space = wcschr(items[i].szName, L' ');
                wcsncpy(letters_by_disk[at], space ? space + 1 : L"", 31);
            } else if (metric == METRIC_READ) d->read_bps = v->doubleValue;
            else d->write_bps = v->doubleValue;
        }
    free(items);
}

int storage_sample(StorageReader *r, DiskInfo *out, int cap, bool refresh_devices)
{
    if (!r || PdhCollectQueryData(r->query) != ERROR_SUCCESS) return 0;
    wchar_t letters[STORAGE_DISK_MAX][32] = {{0}};
    bool discover = !r->primed || refresh_devices;
    if (discover) r->count = 0;
    apply_counter(r, r->idle, METRIC_IDLE, discover, letters);
    apply_counter(r, r->read, METRIC_READ, false, letters);
    apply_counter(r, r->write, METRIC_WRITE, false, letters);
    for (int i = 0; i < r->count; i++) {
        read_volumes(&r->disks[i], letters[i]);
        read_temperature(&r->disks[i]);
    }
    r->primed = true;
    int n = r->count < cap ? r->count : cap;
    memcpy(out, r->disks, (size_t)n * sizeof *out);
    return n;
}
