#ifndef DOCK_AI_USAGE_H
#define DOCK_AI_USAGE_H

#include "core/common.h"
#include "ai_usage_model.h"

#define WM_AI_USAGE_CHANGED (WM_APP + 64)

enum { AI_PROVIDER_CODEX, AI_PROVIDER_CLAUDE, AI_PROVIDER_GROK, AI_PROVIDER_ANTIGRAVITY, AI_BUILTIN_PROVIDERS };
#define AI_USAGE_PROVIDERS (AI_BUILTIN_PROVIDERS + 2)
#define AI_USAGE_WINDOWS 3
#define AI_ICON_SIDE 24

typedef struct AiUsageWindow {
    double used;
    int minutes;
    int64_t reset_at;
} AiUsageWindow;

typedef struct AiUsageProvider {
    wchar_t name[40];
    int windows;
    bool installed, have_icon;
    uint32_t icon[AI_ICON_SIDE * AI_ICON_SIDE];
    int64_t observed_at;
    AiUsageWindow window[AI_USAGE_WINDOWS];
    AiQuota quota[AI_USAGE_WINDOWS];
} AiUsageProvider;

typedef enum AiCodexState {
    AI_CODEX_IDLE, AI_CODEX_READY, AI_CODEX_MISSING, AI_CODEX_UNAVAILABLE, AI_CODEX_MANUAL
} AiCodexState;

typedef struct AiUsage {
    AiUsageProvider provider[AI_USAGE_PROVIDERS];
    int count;
    AiCodexState codex;
    bool busy;
} AiUsage;

bool ai_usage_path(const wchar_t *name, wchar_t out[PATH_CAP]);
int64_t ai_usage_now(void);
void ai_usage_watch(HWND window);
void ai_usage_request(bool force);
double ai_usage_remaining(const AiUsageProvider *provider, int64_t now);
bool ai_usage_provider_visible(const AiUsageProvider *provider, bool enabled, int64_t now);
void ai_usage_reset_short(const AiUsageProvider *provider, int64_t now, wchar_t *label, size_t cap);
void ai_usage_percent(double remaining, wchar_t *label, size_t cap);
void ai_usage_snapshot(AiUsage *out);
int ai_usage_claude_status(void);

#endif
