#include "drop_target.h"
#include <ole2.h>
#include <shlobj.h>
#include <string.h>

enum { DROP_SLOTS = 4 };

typedef struct DropSlot {
    IDropTarget target;
    HWND        window;
    DropHover   hover;
    DropLeave   leave;
    bool        used, files;
} DropSlot;

static DropSlot g_slots[DROP_SLOTS];
static int g_ole_refs;

static FORMATETC file_format(void)
{
    return (FORMATETC){ CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
}

static DropSlot *slot_of(IDropTarget *self) { return (DropSlot *)self; }

static HRESULT STDMETHODCALLTYPE query(IDropTarget *self, REFIID id, void **out)
{
    if (!IsEqualIID(id, &IID_IUnknown) && !IsEqualIID(id, &IID_IDropTarget)) {
        *out = NULL;
        return E_NOINTERFACE;
    }
    *out = self;
    return S_OK;
}

static ULONG STDMETHODCALLTYPE keep(IDropTarget *self) { (void)self; return 1; }

static DWORD effect_for(const DropSlot *slot, DWORD allowed)
{
    if (!slot->files) return DROPEFFECT_NONE;
    return allowed & DROPEFFECT_COPY ? DROPEFFECT_COPY : allowed & DROPEFFECT_LINK;
}

static HRESULT STDMETHODCALLTYPE drag_over(IDropTarget *self, DWORD keys, POINTL at, DWORD *effect)
{
    (void)keys;
    DropSlot *slot = slot_of(self);
    if (slot->hover) slot->hover((POINT){ at.x, at.y });
    *effect = effect_for(slot, *effect);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE drag_enter(IDropTarget *self, IDataObject *data, DWORD keys, POINTL at, DWORD *effect)
{
    DropSlot *slot = slot_of(self);
    FORMATETC format = file_format();
    slot->files = data && IDataObject_QueryGetData(data, &format) == S_OK;
    return drag_over(self, keys, at, effect);
}

static HRESULT STDMETHODCALLTYPE drag_leave(IDropTarget *self)
{
    DropSlot *slot = slot_of(self);
    if (slot->leave) slot->leave();
    return S_OK;
}

static bool post_files(HWND window, HGLOBAL source, POINT client)
{
    SIZE_T size = GlobalSize(source);
    HGLOBAL copy = size >= sizeof(DROPFILES) ? GlobalAlloc(GHND, size) : NULL;
    const void *from = copy ? GlobalLock(source) : NULL;
    DROPFILES *to = from ? GlobalLock(copy) : NULL;
    if (to) {
        memcpy(to, from, size);
        to->pt = client;
        to->fNC = FALSE;
        GlobalUnlock(copy);
    }
    if (from) GlobalUnlock(source);
    if (to && PostMessageW(window, WM_DROPFILES, (WPARAM)copy, 0)) return true;
    if (copy) GlobalFree(copy);
    return false;
}

static HRESULT STDMETHODCALLTYPE drop(IDropTarget *self, IDataObject *data, DWORD keys, POINTL at, DWORD *effect)
{
    (void)keys;
    DropSlot *slot = slot_of(self);
    FORMATETC format = file_format();
    STGMEDIUM medium = {0};
    POINT client = { at.x, at.y };
    ScreenToClient(slot->window, &client);
    bool taken = false;
    if (slot->files && SUCCEEDED(IDataObject_GetData(data, &format, &medium))) {
        taken = post_files(slot->window, medium.hGlobal, client);
        ReleaseStgMedium(&medium);
    }
    *effect = taken ? effect_for(slot, *effect) : DROPEFFECT_NONE;
    if (slot->leave) slot->leave();
    return S_OK;
}

static IDropTargetVtbl kTable = { query, keep, keep, drag_enter, drag_over, drag_leave, drop };

bool drop_target_register(HWND window, DropHover hover, DropLeave leave)
{
    DropSlot *slot = NULL;
    for (int i = 0; i < DROP_SLOTS; i++) {
        if (g_slots[i].used && g_slots[i].window == window) return true;
        if (!slot && !g_slots[i].used) slot = &g_slots[i];
    }
    if (!slot) return false;
    bool ole_ok = g_ole_refs > 0 || SUCCEEDED(OleInitialize(NULL));
    if (!ole_ok) return false;
    g_ole_refs++;
    slot->target.lpVtbl = &kTable;
    slot->window = window;
    slot->hover = hover;
    slot->leave = leave;
    slot->files = false;
    slot->used = true;
    if (SUCCEEDED(RegisterDragDrop(window, &slot->target))) return true;
    slot->used = false;
    if (--g_ole_refs == 0) OleUninitialize();
    return false;
}

void drop_target_revoke(HWND window)
{
    for (int i = 0; i < DROP_SLOTS; i++) {
        if (!g_slots[i].used || g_slots[i].window != window) continue;
        RevokeDragDrop(window);
        g_slots[i].used = false;
        g_slots[i].window = NULL;
        if (g_ole_refs > 0 && --g_ole_refs == 0) OleUninitialize();
        return;
    }
}
