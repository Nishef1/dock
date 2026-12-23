#ifndef LITEDOCK_BADGE_MEMORY_H
#define LITEDOCK_BADGE_MEMORY_H

#include "tray_pixels.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define BADGE_RECORDS 24
#define BADGE_MAGIC 0x31474442u

typedef struct TrayBitmap {
    int size;
    uint32_t px[TRAY_PX * TRAY_PX];
} TrayBitmap;

typedef struct BadgeRecord {
    uint64_t app, state;
    uint32_t conflicting;
    TrayBitmap badge;
} BadgeRecord;

typedef struct BadgeMemory {
    uint32_t magic, count;
    BadgeRecord records[BADGE_RECORDS];
} BadgeMemory;

static inline uint64_t badge_hash(const void *data, size_t size)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    const uint8_t *bytes = data;
    for (size_t i = 0; i < size; i++) hash = (hash ^ bytes[i]) * UINT64_C(1099511628211);
    return hash;
}

static inline size_t tray_bitmap_bytes(const TrayBitmap *art)
{
    return (size_t)art->size * (size_t)art->size * sizeof *art->px;
}

static inline bool tray_bitmap_equal(const TrayBitmap *a, const TrayBitmap *b)
{
    return a->size == b->size && !memcmp(a->px, b->px, tray_bitmap_bytes(a));
}

static inline size_t badge_memory_bytes(uint32_t count)
{
    return offsetof(BadgeMemory, records) + count * sizeof(BadgeRecord);
}

static inline bool badge_memory_valid(const BadgeMemory *memory, size_t size)
{
    if (size < badge_memory_bytes(0) || memory->magic != BADGE_MAGIC || memory->count > BADGE_RECORDS ||
        size != badge_memory_bytes(memory->count)) return false;
    for (uint32_t i = 0; i < memory->count; i++)
        if (memory->records[i].badge.size < 0 || memory->records[i].badge.size > TRAY_PX) return false;
    return true;
}

static inline bool badge_knows_app(const BadgeMemory *memory, uint64_t app)
{
    for (uint32_t i = 0; memory && i < memory->count; i++)
        if (memory->records[i].app == app) return true;
    return false;
}

static inline const TrayBitmap *badge_recall(const BadgeMemory *memory, uint64_t app, uint64_t state)
{
    for (uint32_t i = 0; memory && i < memory->count; i++) {
        const BadgeRecord *record = &memory->records[i];
        if (record->app == app && record->state == state)
            return record->conflicting || !record->badge.size ? NULL : &record->badge;
    }
    return NULL;
}

static inline bool badge_learn(BadgeMemory *memory, uint64_t app, uint64_t state, const TrayBitmap *badge)
{
    for (uint32_t i = 0; i < memory->count; i++) {
        BadgeRecord *record = &memory->records[i];
        if (record->app != app || record->state != state) continue;
        if (record->conflicting || tray_bitmap_equal(&record->badge, badge)) return false;
        record->conflicting = 1;
        return true;
    }
    if (memory->count == BADGE_RECORDS) {
        memmove(memory->records, memory->records + 1, (BADGE_RECORDS - 1) * sizeof *memory->records);
        memory->count--;
    }
    memory->magic = BADGE_MAGIC;
    BadgeRecord *record = &memory->records[memory->count++];
    memset(record, 0, sizeof *record);
    record->app = app;
    record->state = state;
    record->badge.size = badge->size;
    memcpy(record->badge.px, badge->px, tray_bitmap_bytes(badge));
    return true;
}

#endif
