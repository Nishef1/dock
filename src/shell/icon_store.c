#include "icon_store.h"
#include "core/platform.h"
#include <string.h>
#include <wchar.h>

enum { STORE_MAX_SIZE = 128 };

static SRWLOCK store_lock = SRWLOCK_INIT;

static uint64_t ticks(FILETIME time)
{
    return ((uint64_t)time.dwHighDateTime << 32) | time.dwLowDateTime;
}

static uint64_t ticks_now(void)
{
    FILETIME now;
    GetSystemTimeAsFileTime(&now);
    return ticks(now);
}

static HANDLE store_open(int size, bool write)
{
    wchar_t name[32], path[PATH_CAP], folder[PATH_CAP];
    if (size > STORE_MAX_SIZE || swprintf(name, ARRAYSIZE(name), L"icons-%d.bin", size) < 0 ||
        !app_data_path(name, path)) return INVALID_HANDLE_VALUE;
    if (write && app_data_path(NULL, folder)) CreateDirectoryW(folder, NULL);
    return CreateFileW(path, write ? GENERIC_READ | GENERIC_WRITE : GENERIC_READ, FILE_SHARE_READ, NULL,
                       write ? OPEN_ALWAYS : OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
}

static bool transfer(HANDLE file, uint64_t at, void *data, DWORD bytes, bool write)
{
    DWORD done = 0;
    OVERLAPPED where = {.Offset = (DWORD)at, .OffsetHigh = (DWORD)(at >> 32)};
    return (write ? WriteFile(file, data, bytes, &done, &where) : ReadFile(file, data, bytes, &done, &where)) &&
           done == bytes;
}

static uint64_t pixels_at(int slot, DWORD bytes)
{
    return sizeof(IconStoreEntry) * ICON_STORE_ENTRIES + (uint64_t)slot * bytes;
}

bool icon_store_read(const char *key, const wchar_t *path, int size, IconMips *out, bool *stale)
{
    IconStoreEntry entries[ICON_STORE_ENTRIES];
    Image base = {0};
    DWORD bytes = (DWORD)size * (DWORD)size * (DWORD)sizeof *base.px;
    FILETIME changed;
    bool ok = false;
    AcquireSRWLockExclusive(&store_lock);
    HANDLE file = store_open(size, false);
    if (file != INVALID_HANDLE_VALUE) {
        int slot = transfer(file, 0, entries, sizeof entries, false) ? icon_store_find(entries, key) : -1;
        if (slot >= 0 && (is_shell_path(path) || !file_time(path, &changed) || ticks(changed) <= entries[slot].saved)) {
            ok = image_alloc(&base, size, size) && transfer(file, pixels_at(slot, bytes), base.px, bytes, false);
            *stale = icon_store_stale(entries[slot].saved, ticks_now());
        }
        CloseHandle(file);
    }
    ReleaseSRWLockExclusive(&store_lock);
    if (ok) ok = icon_from_image(&base, false, out);
    image_free(&base);
    return ok;
}

void icon_store_write(const char *key, const IconMips *icon)
{
    IconStoreEntry entries[ICON_STORE_ENTRIES];
    const Image *base = &icon->lv[0];
    DWORD bytes = (DWORD)base->w * (DWORD)base->h * (DWORD)sizeof *base->px;
    AcquireSRWLockExclusive(&store_lock);
    HANDLE file = store_open(base->w, true);
    if (file != INVALID_HANDLE_VALUE) {
        bool ready = transfer(file, 0, entries, sizeof entries, false);
        if (!ready) {
            memset(entries, 0, sizeof entries);
            ready = transfer(file, 0, entries, sizeof entries, true);
        }
        int slot = icon_store_slot(entries, key);
        IconStoreEntry entry = {.saved = ticks_now()};
        strncpy(entry.key, key, sizeof entry.key - 1);
        if (ready && transfer(file, pixels_at(slot, bytes), base->px, bytes, true))
            transfer(file, (uint64_t)slot * sizeof entry, &entry, sizeof entry, true);
        CloseHandle(file);
    }
    ReleaseSRWLockExclusive(&store_lock);
}
