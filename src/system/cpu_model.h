#ifndef LITEDOCK_CPU_MODEL_H
#define LITEDOCK_CPU_MODEL_H
#include <stdint.h>

static inline float cpu_process_pct(uint64_t before, uint64_t after, uint64_t ms, unsigned threads)
{
    if (after < before || !ms || !threads) return -1.f;
    double p = (double)(after - before) / ((double)ms * 100.0 * (double)threads);
    return p > 100.0 ? 100.f : (float)p;
}
#endif
