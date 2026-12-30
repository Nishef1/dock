#include "drop_target.h"
#include <ole2.h>
#include <shlobj.h>
#include <string.h>

static struct {
    IDropTarget target;
    HWND      window;
    DropHover hover;
    DropLeave leave;
    bool      files, ole;
} T;

static FORMATETC file_format(void)
{
    return (FORMATETC){ CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
}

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

static DWORD effect_for(DWORD allowed)
{
    if (!T.files) return DROPEFFECT_NONE;
    return allowed & DROPEFFECT_COPY ? DROPEFFECT_COPY : allowed & DROPEFFECT_LINK;
}

static HRESULT STDMETHODCALLTYPE drag_over(IDropTarget *self, DWORD keys, POINTL at, DWORD *effect)
{
    (void)self; (void)keys;
    T.hover((POINT){ at.x, at.y });
    *effect = effect_for(*effect);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE drag_enter(IDropTarget *self, IDataObject *data, DWORD keys, POINTL at, DWORD *effect)
{
    FORMATETC format = file_format();
    T.files = data && IDataObject_QueryGetData(data, &format) == S_OK;
    return drag_over(self, keys, at, effect);
}

static HRESULT STDMETHODCALLTYPE drag_leave(IDropTarget *self)
{
    (void)self;
    T.leave();
    return S_OK;
}

static bool post_files(HGLOBAL source, POINT client)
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
    if (to && PostMessageW(T.window, WM_DROPFILES, (WPARAM)copy, 0)) return true;
    if (copy) GlobalFree(copy);
    return false;
}

static HRESULT STDMETHODCALLTYPE drop(IDropTarget *self, IDataObject *data, DWORD keys, POINTL at, DWORD *effect)
{
    (void)self; (void)keys;
    FORMATETC format = file_format();
    STGMEDIUM medium = {0};
    POINT client = { at.x, at.y };
    ScreenToClient(T.window, &client);
    bool taken = false;
    if (T.files && SUCCEEDED(IDataObject_GetData(data, &format, &medium))) {
        taken = post_files(medium.hGlobal, client);
        ReleaseStgMedium(&medium);
    }
    *effect = taken ? effect_for(*effect) : DROPEFFECT_NONE;
    T.leave();
    return S_OK;
}

static IDropTargetVtbl kTable = { query, keep, keep, drag_enter, drag_over, drag_leave, drop };

bool drop_target_register(HWND window, DropHover hover, DropLeave leave)
{
    T.target.lpVtbl = &kTable;
    T.window = window;
    T.hover = hover;
    T.leave = leave;
    T.ole = SUCCEEDED(OleInitialize(NULL));
    return T.ole && SUCCEEDED(RegisterDragDrop(window, &T.target));
}

void drop_target_revoke(HWND window)
{
    RevokeDragDrop(window);
    if (T.ole) OleUninitialize();
    T.ole = false;
}
