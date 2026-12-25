#ifndef DOCK_LAUNCHPAD_H
#define DOCK_LAUNCHPAD_H

#include "core/common.h"
#include "render/image.h"

void launchpad_grid(void);
void launchpad_refresh(void);
bool launchpad_folders_changed(void);
bool launchpad_trim_idle_icons(void);
void launchpad_add_folder(HWND owner, bool games);

typedef struct AppHit {
    wchar_t name[96];
    wchar_t path[300];
    wchar_t artwork[MAX_PATH];
    int     score;
    bool    pinned, hidden;
    uint32_t launches;
    uint64_t last;
} AppHit;
enum { LP_FIND_MAX = 32 };
enum { LP_RESULT_PIN = 1, LP_RESULT_HIDE = 2, LP_RESULT_RANK = 4 };
int  launchpad_result_policy(const wchar_t *path);
bool launchpad_result_option(const wchar_t *path, int option);
bool launchpad_home_move(const wchar_t *path, int to);
int  launchpad_find(const wchar_t *query, AppHit *out, int cap, bool include_hidden, int *page, int *total);
void launchpad_note_launch(const wchar_t *path);
const Image *launchpad_app_icon(const wchar_t *path, const wchar_t *artwork, float px, int *budget);
const Image *launchpad_icon(const wchar_t *path, float px, int *budget, bool *pending);

#endif
