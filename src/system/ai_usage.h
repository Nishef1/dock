#ifndef LITEDOCK_AI_USAGE_H
#define LITEDOCK_AI_USAGE_H

#include "core/common.h"

#define AI_USAGE_PROVIDERS 4
#define AI_USAGE_WINDOWS 3

typedef struct AiUsageWindow {
    double used;
    int minutes;
    int64_t reset_at;
} AiUsageWindow;

typedef struct AiUsageProvider {
    wchar_t name[40];
    int windows;
    int64_t observed_at;
    AiUsageWindow window[AI_USAGE_WINDOWS];
} AiUsageProvider;

typedef enum AiCodexState {
    AI_CODEX_IDLE, AI_CODEX_READY, AI_CODEX_MISSING, AI_CODEX_UNAVAILABLE
} AiCodexState;

typedef struct AiUsage {
    AiUsageProvider provider[AI_USAGE_PROVIDERS];
    int count;
    AiCodexState codex;
    bool busy;
} AiUsage;

bool ai_usage_path(const wchar_t *name, wchar_t out[PATH_CAP]);
int64_t ai_usage_now(void);
void ai_usage_request(bool force);
void ai_usage_snapshot(AiUsage *out);
int ai_usage_claude_status(void);

#endif
