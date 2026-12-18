/*
 * index.h - LiteDock's own file index for Spotlight-style search.
 *
 * It does not use Windows Search. A background-priority thread walks the
 * chosen drives or folders once (FindFirstFileEx with large fetches), keeps
 * every name in a compact pool (UTF-8, one small node per file with its
 * parent), saves it to %LOCALAPPDATA%\LiteDock\index.bin so the next start
 * has results at once, and then follows changes with ReadDirectoryChangesW.
 * Queries are fuzzy (fzy) and run on their own thread.
 */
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

/* start (or restart after a settings change) the index; cheap if nothing changed */
void index_apply(void);
void index_shutdown(void);

/* files and folders in the index, and whether a scan is running */
int  index_count(bool *scanning);

/* ask for the best matches of a query; the answer comes back on the
   app's thread through system_changed(); index_results copies the latest */
void index_query(const wchar_t *query);
int  index_results(SearchHit *out, int cap, wchar_t *for_query, int qcap);

#endif
