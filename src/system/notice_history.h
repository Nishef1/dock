#ifndef DOCK_NOTICE_HISTORY_H
#define DOCK_NOTICE_HISTORY_H

#include "core/common.h"

#define NOTICE_LIMIT 128

typedef struct NoticeEntry {
    uint32_t id;
    wchar_t source[64], title[96], body[192];
    uint32_t flags;
    wchar_t app[256];
    uint64_t time;
} NoticeEntry;

typedef struct NoticeSnapshot {
    uint32_t version, connected, count;
    NoticeEntry entries[NOTICE_LIMIT];
} NoticeSnapshot;

typedef struct NoticeHistory NoticeHistory;

NoticeHistory *notice_history_open(void);
void notice_history_read(NoticeHistory *history, NoticeSnapshot *out);
bool notice_history_has_actions(uint32_t id);
bool notice_history_remove(NoticeHistory *history, uint32_t id);
uint64_t notice_history_stamp(const NoticeHistory *history);
void notice_history_close(NoticeHistory *history);

#endif
