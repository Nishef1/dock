#ifndef LITEDOCK_WORKSPACE_POLICY_H
#define LITEDOCK_WORKSPACE_POLICY_H

enum {
    WORKSPACE_BUTTONS = 6,
    WORKSPACE_ICONS_PER_DESKTOP = 4,
    WORKSPACE_WINDOWS = WORKSPACE_BUTTONS * WORKSPACE_ICONS_PER_DESKTOP,
    WORKSPACE_MAX_DESKTOPS = 64,
};

typedef enum WorkspaceAction {
    WORKSPACE_KEEP, WORKSPACE_PREVIOUS, WORKSPACE_NEXT, WORKSPACE_OVERVIEW,
} WorkspaceAction;

static inline int workspace_first(int count, int current, int visible)
{
    if (visible < 1 || count <= visible || current < 0) return 0;
    int first = current - visible / 2;
    if (first < 0) return 0;
    return first > count - visible ? count - visible : first;
}

static inline WorkspaceAction workspace_action(int count, int current, int target)
{
    if (current < 0 || current >= count || target < 0 || target >= count) return WORKSPACE_OVERVIEW;
    if (target == current) return WORKSPACE_KEEP;
    if (target == current - 1) return WORKSPACE_PREVIOUS;
    if (target == current + 1) return WORKSPACE_NEXT;
    return WORKSPACE_OVERVIEW;
}

#endif
