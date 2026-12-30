#ifndef DOCK_INDEX_H
#define DOCK_INDEX_H

#include "core/common.h"
#include <string.h>

#define HIT_MAX 64

typedef struct SearchHit {
    wchar_t path[MAX_PATH];
    wchar_t name[128];
    bool    dir, executable_match;
    double  score;
} SearchHit;

static inline bool search_executable_match(const char *name, int len, bool dir, const char *query, int ql)
{
    if (dir || len <= 4 || ql < 3 || _stricmp(name + len - 4, ".exe")) return false;
    int stem = ql > 4 && !_stricmp(query + ql - 4, ".exe") ? ql - 4 : ql;
    return stem <= len - 4 && !_strnicmp(name, query, (size_t)stem);
}

static inline bool search_matches_folder(const char *name, int stem, const char *folder)
{
    int i = 0;
    while (*folder) {
        if (*folder != ' ') {
            if (i == stem || _strnicmp(name + i, folder, 1)) return false;
            i++;
        }
        folder++;
    }
    return i == stem;
}

void index_apply(void);
void index_shutdown(void);
bool index_release_idle(void);
void index_pause(bool pause);

int  index_count(bool *scanning);

void index_query(const wchar_t *query);
bool index_details(const wchar_t *path, WIN32_FILE_ATTRIBUTE_DATA *data);
int  index_results(SearchHit *out, int cap, wchar_t *for_query, int qcap);

#endif
