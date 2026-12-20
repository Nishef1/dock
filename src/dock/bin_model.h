#ifndef LITEDOCK_BIN_MODEL_H
#define LITEDOCK_BIN_MODEL_H

#include <stdbool.h>
#include <stdint.h>

typedef struct BinProbe {
    uint32_t generation;
    bool pending, busy;
} BinProbe;

static inline bool bin_probe_request(BinProbe *p)
{
    bool schedule = !p->busy && !p->pending;
    p->generation++;
    p->pending = true;
    return schedule;
}

static inline bool bin_probe_start(BinProbe *p, uint32_t *generation)
{
    if (!p->pending || p->busy) return false;
    p->busy = true;
    p->pending = false;
    *generation = p->generation;
    return true;
}

static inline bool bin_probe_finish(BinProbe *p, uint32_t generation)
{
    p->busy = false;
    return generation == p->generation;
}

static inline void bin_probe_cancel(BinProbe *p)
{
    p->generation++;
    p->pending = false;
}

#endif
