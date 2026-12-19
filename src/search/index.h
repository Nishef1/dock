#ifndef LITEDOCK_INDEX_H
#define LITEDOCK_INDEX_H

#include "core/common.h"

#define HIT_MAX 64

typedef struct SearchHit {
    wchar_t path[MAX_PATH];
    wchar_t name[128];
    bool    dir;
    double  score;
} SearchHit;

void index_apply(void);
void index_shutdown(void);

int  index_count(bool *scanning);

void index_query(const wchar_t *query);
int  index_results(SearchHit *out, int cap, wchar_t *for_query, int qcap);

#endif
