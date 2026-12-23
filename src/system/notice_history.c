#include "notice_history.h"
#include "winrt.h"
#include <shlobj.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

enum {
    LISTENER_ACCESS = 7, LISTENER_LIST = 10, LIST_AT = 6, LIST_SIZE = 7,
    ITEM_NOTIFICATION = 6, ITEM_APP = 7, ITEM_ID = 8, NOTIFICATION_VISUAL = 8,
    VISUAL_BINDING = 9, BINDING_TEXTS = 11, APP_DISPLAY = 8, DISPLAY_NAME = 6, TEXT_VALUE = 6,
    ACCESS_ALLOWED = 1, KIND_TOAST = 1
};

struct NoticeHistory {
    WinRt rt;
    RtObject *listener;
    wchar_t journal[MAX_PATH];
};

NoticeHistory *notice_history_open(void)
{
    static const IID statics = {0xff6123cf,0x4386,0x4aa3,{0xb7,0x3d,0xb8,0x04,0xe5,0xb6,0x3b,0x23}};
    NoticeHistory *h = calloc(1, sizeof *h);
    if (!h) return NULL;
    if (rt_start(&h->rt)) {
        RtObject *factory = rt_factory(&h->rt, L"Windows.UI.Notifications.Management.UserNotificationListener", &statics);
        if (FAILED(rt_out(factory, RT_FIRST, &h->listener))) h->listener = NULL;
        rt_drop(factory);
    }
    PWSTR local = NULL;
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, KF_FLAG_DEFAULT, NULL, &local)) && local)
        swprintf(h->journal, ARRAYSIZE(h->journal), L"%ls\\Microsoft\\Windows\\Notifications\\wpndatabase.db-wal", local);
    CoTaskMemFree(local);
    if (h->listener) return h;
    free(h);
    return NULL;
}

void notice_history_close(NoticeHistory *history)
{
    if (!history) return;
    rt_drop(history->listener);
    free(history);
}

uint64_t notice_history_stamp(const NoticeHistory *history)
{
    if (!history) return 0;
    BY_HANDLE_FILE_INFORMATION info;
    HANDLE file = CreateFileW(history->journal, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    bool known = file != INVALID_HANDLE_VALUE && GetFileInformationByHandle(file, &info);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    return known ? (uint64_t)info.ftLastWriteTime.dwHighDateTime << 32 | info.ftLastWriteTime.dwLowDateTime : 1;
}

static RtObject *text_list(const WinRt *rt, RtObject *item)
{
    typedef HRESULT (WINAPI *Binding)(RtObject *, void *, RtObject **);
    static const wchar_t generic[] = L"ToastGeneric";
    RtObject *notification = NULL, *visual = NULL, *binding = NULL, *texts = NULL;
    void *name = NULL;
    if (SUCCEEDED(rt_out(item, ITEM_NOTIFICATION, &notification)) &&
        SUCCEEDED(rt_out(notification, NOTIFICATION_VISUAL, &visual)) && visual &&
        SUCCEEDED(rt->make(generic, ARRAYSIZE(generic) - 1, &name)) &&
        SUCCEEDED(((Binding)visual->v[VISUAL_BINDING])(visual, name, &binding)))
        rt_out(binding, BINDING_TEXTS, &texts);
    if (name) rt->del(name);
    rt_drop(binding);
    rt_drop(visual);
    rt_drop(notification);
    return texts;
}

static void read_text(const WinRt *rt, RtObject *texts, UINT32 index, wchar_t *dest, size_t cap)
{
    UINT32 size = 0;
    RtObject *text = NULL;
    if (SUCCEEDED(rt_out(texts, LIST_SIZE, &size)) && index < size &&
        SUCCEEDED(((RtAt)texts->v[LIST_AT])(texts, index, &text)))
        rt_string(rt, text, TEXT_VALUE, dest, cap);
    rt_drop(text);
    for (wchar_t *p = dest; *p; p++) if (*p < L' ') *p = L' ';
}

static bool read_entry(const WinRt *rt, RtObject *item, NoticeEntry *e)
{
    memset(e, 0, sizeof *e);
    if (FAILED(rt_out(item, ITEM_ID, &e->id))) return false;
    RtObject *info = NULL, *display = NULL;
    if (SUCCEEDED(rt_out(item, ITEM_APP, &info)) && SUCCEEDED(rt_out(info, APP_DISPLAY, &display)))
        rt_string(rt, display, DISPLAY_NAME, e->source, ARRAYSIZE(e->source));
    rt_drop(display);
    rt_drop(info);
    RtObject *texts = text_list(rt, item);
    read_text(rt, texts, 0, e->title, ARRAYSIZE(e->title));
    read_text(rt, texts, 1, e->body, ARRAYSIZE(e->body));
    rt_drop(texts);
    if (!e->title[0]) wcscpy(e->title, L"New notification");
    return true;
}

void notice_history_read(NoticeHistory *history, NoticeSnapshot *out)
{
    typedef HRESULT (WINAPI *List)(RtObject *, int, RtObject **);
    out->connected = out->count = 0;
    int access = 0;
    if (!history || FAILED(rt_out(history->listener, LISTENER_ACCESS, &access)) || access != ACCESS_ALLOWED) return;
    RtObject *operation = NULL, *items = NULL;
    UINT32 size = 0;
    if (SUCCEEDED(((List)history->listener->v[LISTENER_LIST])(history->listener, KIND_TOAST, &operation)) &&
        rt_await(operation, &items) && SUCCEEDED(rt_out(items, LIST_SIZE, &size))) {
        out->connected = 1;
        while (size && out->count < NOTICE_LIMIT) {
            RtObject *item = NULL;
            if (SUCCEEDED(((RtAt)items->v[LIST_AT])(items, --size, &item)) && item &&
                read_entry(&history->rt, item, &out->entries[out->count])) out->count++;
            rt_drop(item);
        }
    }
    rt_drop(items);
    rt_drop(operation);
}
