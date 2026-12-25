#ifndef DOCK_ICON_STORE_H
#define DOCK_ICON_STORE_H

#include "shell.h"

typedef struct IconStoreEntry {
    char key[24];
    uint64_t saved;
} IconStoreEntry;

enum { ICON_STORE_ENTRIES = 256 };

static inline int icon_store_find(const IconStoreEntry *entries, const char *key)
{
    for (int i = 0; i < ICON_STORE_ENTRIES; i++)
        if (entries[i].saved && !strncmp(entries[i].key, key, sizeof entries[i].key)) return i;
    return -1;
}

static inline int icon_store_slot(const IconStoreEntry *entries, const char *key)
{
    int slot = icon_store_find(entries, key);
    if (slot >= 0) return slot;
    slot = 0;
    for (int i = 1; i < ICON_STORE_ENTRIES; i++)
        if (entries[i].saved < entries[slot].saved) slot = i;
    return slot;
}

static inline bool icon_store_stale(uint64_t saved, uint64_t now)
{
    const uint64_t day = UINT64_C(24) * 60 * 60 * 10000000;
    return now < saved || now - saved > day;
}

bool icon_store_read(const char *key, const wchar_t *path, int size, IconMips *out, bool *stale);
void icon_store_write(const char *key, const IconMips *icon);

#endif
