#ifndef DOCK_AI_USAGE_MODEL_H
#define DOCK_AI_USAGE_MODEL_H

#include <stdbool.h>
#include <stdint.h>

enum { AI_QUOTA_LOW = 1, AI_QUOTA_REFILLED = 2 };

static inline bool ai_provider_visible(bool enabled, bool installed, double remaining)
{
    return enabled && (installed || (remaining >= 0.0 && remaining <= 100.0));
}

typedef struct AiQuota {
    int64_t reset, observed;
    double used;
    bool warned;
} AiQuota;

static inline bool ai_quota_fresh(int64_t observed, int64_t reset, int64_t now)
{
    return observed > 0 && observed <= now+60 && now-observed < 1800 && (!reset || reset > now);
}

static inline unsigned ai_quota_step(AiQuota *last, double used, int64_t reset, int64_t observed)
{
    if (observed <= last->observed || (reset && reset <= observed) || !(used >= 0 && used <= 100)) return 0;
    unsigned event = 0;
    bool refill = last->observed && last->reset > 0 && reset > last->reset && last->reset <= observed &&
                  last->reset > last->observed && used <= last->used-8.0;
    bool same = !last->reset || !reset || last->reset == reset || last->reset > observed+60;
    bool warned = last->warned;
    if (!last->observed || refill || !same) warned = used >= 85.0;
    else if (used <= 78.0) warned = false;
    else if (used >= 85.0 && !warned) { warned = true; event = AI_QUOTA_LOW; }
    if (refill) event = AI_QUOTA_REFILLED;
    *last = (AiQuota){ reset, observed, used, warned };
    return event;
}

#endif
