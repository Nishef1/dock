#ifndef DOCK_NOTICE_HISTORY_H
#define DOCK_NOTICE_HISTORY_H

#include "core/common.h"

#define NOTICE_LIMIT 128

typedef struct NoticeEntry {
    uint32_t id;
    wchar_t source[64], title[96], body[192];
    uint32_t flags;
} NoticeEntry;

typedef struct NoticeSnapshot {
    uint32_t version, connected, count;
    NoticeEntry entries[NOTICE_LIMIT];
} NoticeSnapshot;

typedef struct NoticeHistory NoticeHistory;

NoticeHistory *notice_history_open(void);
void notice_history_read(NoticeHistory *history, NoticeSnapshot *out);
uint64_t notice_history_stamp(const NoticeHistory *history);
void notice_history_close(NoticeHistory *history);

#endif
