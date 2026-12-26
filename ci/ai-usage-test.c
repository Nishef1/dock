#include "system/ai_usage_model.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>

int main(void)
{
    assert(!ai_provider_visible(true, false, -1.0));
    assert(ai_provider_visible(true, true, -1.0));
    assert(!ai_provider_visible(false, true, 72.0));
    assert(ai_provider_visible(true, false, 0.0));
    assert(ai_provider_visible(true, false, 72.0));
    assert(!ai_provider_visible(true, false, 101.0));
    AiQuota prior = {0};
    assert(ai_quota_step(&prior, 90, 1200, 1000) == 0);
    assert(ai_quota_step(&prior, 92, 1200, 1040) == 0);
    assert(ai_quota_step(&prior, 61, 1200, 1060) == 0);
    assert(ai_quota_step(&prior, 85, 1200, 1080) == AI_QUOTA_LOW);
    assert(ai_quota_step(&prior, 84, 1200, 1100) == 0);
    assert(ai_quota_step(&prior, 86, 1200, 1120) == 0);
    assert(ai_quota_step(&prior, 30, 2100, 1150) == 0);
    assert(ai_quota_step(&prior, 98, 2100, 2101) == 0);
    assert(ai_quota_step(&prior, 10, 3000, 2120) == AI_QUOTA_REFILLED);
    assert(ai_quota_step(&prior, 10, 3000, 2120) == 0);
    assert(ai_quota_step(&prior, 15, 3000, 2100) == 0);
    assert(ai_quota_fresh(1000, 1200, 1100));
    assert(!ai_quota_fresh(1000, 1200, 1200));
    assert(!ai_quota_fresh(1000, 0, 4000));
    return 0;
}
