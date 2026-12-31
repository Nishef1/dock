#define COBJMACROS
#include "shelf.h"
#include "popup.h"
#include "ui.h"
#include "app/app.h"
#include "core/platform.h"
#include "shell/shell.h"
#include <ole2.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum { SHELF_CAP = 24, SHELF_ROW_H = 44, SHELF_WIDTH = 310, SHELF_PAD = 12, SHELF_HEADER = 38, SHELF_FOOTER = 42 };

typedef struct ShelfItem {
    wchar_t  path[PATH_CAP];
    wchar_t  name[128];
    IconMips icon;
    bool     tried;
} ShelfItem;

static struct {
    ShelfItem items[SHELF_CAP];
    int       count;
    bool      hover, drag_armed;
    int       drag_index;
    float     drag_x, drag_y, scroll;
} S;

int shelf_count(void) { return S.count; }
bool shelf_dragging(void) { return S.hover; }
void shelf_set_hover(bool over) { S.hover = over; }

static void free_icons(void)
{
    for (int i = 0; i < S.count; i++) {
        icon_free(&S.items[i].icon);
        S.items[i].tried = false;
    }
}

void shelf_clear(void)
{
    free_icons();
    S.count = 0;
    S.scroll = 0.f;
    S.drag_armed = false;
    app_schedule_idle_release();
}

static bool add_path(const wchar_t *path)
{
    if (!path || !path[0] || S.count >= SHELF_CAP || wcslen(path) >= PATH_CAP) return false;
    for (int i = 0; i < S.count; i++)
        if (!_wcsicmp(S.items[i].path, path)) return false;
    ShelfItem *item = &S.items[S.count++];
    memset(item, 0, sizeof *item);
    wcscpy(item->path, path);
    const wchar_t *base = PathFindFileNameW(path);
    wcsncpy(item->name, base && base[0] ? base : path, ARRAYSIZE(item->name) - 1);
    return true;
}

int shelf_add_drop(HDROP drop)
{
    UINT total = DragQueryFileW(drop, 0xFFFFFFFFu, NULL, 0);
    int added = 0;
    wchar_t path[PATH_CAP];
    for (UINT i = 0; i < total && S.count < SHELF_CAP; i++)
        if (DragQueryFileW(drop, i, path, ARRAYSIZE(path))) added += add_path(path);
    S.hover = false;
    return added;
}

static void remove_at(int index)
{
    if (index < 0 || index >= S.count) return;
    icon_free(&S.items[index].icon);
    memmove(&S.items[index], &S.items[index + 1], (size_t)(S.count - index - 1) * sizeof S.items[0]);
    S.count--;
    if (!S.count) S.scroll = 0.f;
}

static HGLOBAL make_hdrop(int single)
{
    int first = single >= 0 ? single : 0;
    int end = single >= 0 ? single + 1 : S.count;
    size_t chars = 1;
    for (int i = first; i < end; i++) chars += wcslen(S.items[i].path) + 1;
    SIZE_T bytes = sizeof(DROPFILES) + chars * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GHND, bytes);
    DROPFILES *df = mem ? GlobalLock(mem) : NULL;
    if (!df) {
        if (mem) GlobalFree(mem);
        return NULL;
    }
    df->pFiles = sizeof(DROPFILES);
    df->fWide = TRUE;
    wchar_t *at = (wchar_t *)((BYTE *)df + sizeof(DROPFILES));
    for (int i = first; i < end; i++) {
        size_t len = wcslen(S.items[i].path) + 1;
        memcpy(at, S.items[i].path, len * sizeof(wchar_t));
        at += len;
    }
    *at = 0;
    GlobalUnlock(mem);
    return mem;
}

static bool copy_all_files(HWND owner)
{
    if (!S.count) return false;
    HGLOBAL mem = make_hdrop(-1);
    if (!mem) return false;
    if (!OpenClipboard(owner)) {
        GlobalFree(mem);
        return false;
    }
    EmptyClipboard();
    bool ok = SetClipboardData(CF_HDROP, mem) != NULL;
    CloseClipboard();
    if (!ok) GlobalFree(mem);
    return ok;
}

typedef struct FileObject {
    IDataObject iface;
    LONG        refs;
    HGLOBAL     hdrop;
} FileObject;

static HRESULT STDMETHODCALLTYPE obj_query(IDataObject *self, REFIID id, void **out)
{
    if (!IsEqualIID(id, &IID_IUnknown) && !IsEqualIID(id, &IID_IDataObject)) {
        *out = NULL;
        return E_NOINTERFACE;
    }
    IDataObject_AddRef(self);
    *out = self;
    return S_OK;
}

static ULONG STDMETHODCALLTYPE obj_add(IDataObject *self)
{
    return (ULONG)InterlockedIncrement(&((FileObject *)self)->refs);
}

static ULONG STDMETHODCALLTYPE obj_release(IDataObject *self)
{
    FileObject *o = (FileObject *)self;
    LONG left = InterlockedDecrement(&o->refs);
    if (!left) {
        if (o->hdrop) GlobalFree(o->hdrop);
        free(o);
    }
    return (ULONG)left;
}

static bool is_hdrop(const FORMATETC *fmt)
{
    return fmt && fmt->cfFormat == CF_HDROP && fmt->dwAspect == DVASPECT_CONTENT &&
           (fmt->tymed & TYMED_HGLOBAL) != 0;
}

static HRESULT STDMETHODCALLTYPE obj_get_data(IDataObject *self, FORMATETC *fmt, STGMEDIUM *med)
{
    FileObject *o = (FileObject *)self;
    if (!is_hdrop(fmt) || !o->hdrop) return DV_E_FORMATETC;
    SIZE_T bytes = GlobalSize(o->hdrop);
    HGLOBAL copy = GlobalAlloc(GHND, bytes);
    const void *src = copy ? GlobalLock(o->hdrop) : NULL;
    void *dst = src ? GlobalLock(copy) : NULL;
    if (!dst) {
        if (src) GlobalUnlock(o->hdrop);
        if (copy) GlobalFree(copy);
        return E_OUTOFMEMORY;
    }
    memcpy(dst, src, bytes);
    GlobalUnlock(copy);
    GlobalUnlock(o->hdrop);
    med->tymed = TYMED_HGLOBAL;
    med->hGlobal = copy;
    med->pUnkForRelease = NULL;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE obj_get_here(IDataObject *self, FORMATETC *fmt, STGMEDIUM *med)
{
    (void)self; (void)fmt; (void)med;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE obj_query_get(IDataObject *self, FORMATETC *fmt)
{
    (void)self;
    return is_hdrop(fmt) ? S_OK : DV_E_FORMATETC;
}

static HRESULT STDMETHODCALLTYPE obj_canon(IDataObject *self, FORMATETC *in, FORMATETC *out)
{
    (void)self; (void)in; (void)out;
    return DATA_S_SAMEFORMATETC;
}

static HRESULT STDMETHODCALLTYPE obj_set_data(IDataObject *self, FORMATETC *fmt, STGMEDIUM *med, BOOL release)
{
    (void)self; (void)fmt; (void)med; (void)release;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE obj_enum(IDataObject *self, DWORD dir, IEnumFORMATETC **out)
{
    (void)self; (void)dir;
    *out = NULL;
    return E_NOTIMPL;
}

static HRESULT STDMETHODCALLTYPE obj_advise(IDataObject *self, FORMATETC *fmt, DWORD flags, IAdviseSink *sink, DWORD *conn)
{
    (void)self; (void)fmt; (void)flags; (void)sink; (void)conn;
    return OLE_E_ADVISENOTSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE obj_unadvise(IDataObject *self, DWORD conn)
{
    (void)self; (void)conn;
    return OLE_E_ADVISENOTSUPPORTED;
}

static HRESULT STDMETHODCALLTYPE obj_enum_advise(IDataObject *self, IEnumSTATDATA **out)
{
    (void)self;
    *out = NULL;
    return OLE_E_ADVISENOTSUPPORTED;
}

static IDataObjectVtbl kObjVtbl = {
    obj_query, obj_add, obj_release, obj_get_data, obj_get_here, obj_query_get,
    obj_canon, obj_set_data, obj_enum, obj_advise, obj_unadvise, obj_enum_advise
};

static HRESULT STDMETHODCALLTYPE src_query(IDropSource *self, REFIID id, void **out)
{
    if (!IsEqualIID(id, &IID_IUnknown) && !IsEqualIID(id, &IID_IDropSource)) {
        *out = NULL;
        return E_NOINTERFACE;
    }
    *out = self;
    return S_OK;
}

static ULONG STDMETHODCALLTYPE src_keep(IDropSource *self) { (void)self; return 1; }

static HRESULT STDMETHODCALLTYPE src_feedback(IDropSource *self, DWORD effect)
{
    (void)self; (void)effect;
    return DRAGDROP_S_USEDEFAULTCURSORS;
}

static HRESULT STDMETHODCALLTYPE src_continue(IDropSource *self, BOOL esc, DWORD keys)
{
    (void)self;
    if (esc) return DRAGDROP_S_CANCEL;
    if (!(keys & MK_LBUTTON)) return DRAGDROP_S_DROP;
    return S_OK;
}

static IDropSourceVtbl kSrcVtbl = { src_query, src_keep, src_keep, src_continue, src_feedback };

static void drag_item_out(int index)
{
    HGLOBAL mem = make_hdrop(index);
    if (!mem) return;
    FileObject *obj = calloc(1, sizeof *obj);
    if (!obj) {
        GlobalFree(mem);
        return;
    }
    obj->iface.lpVtbl = &kObjVtbl;
    obj->refs = 1;
    obj->hdrop = mem;
    IDropSource src = { &kSrcVtbl };
    DWORD effect = 0;
    DoDragDrop(&obj->iface, &src, DROPEFFECT_COPY | DROPEFFECT_LINK, &effect);
    IDataObject_Release(&obj->iface);
}

static void reveal_path(const wchar_t *path)
{
    wchar_t args[PATH_CAP + 16];
    swprintf(args, ARRAYSIZE(args), L"/select,\"%ls\"", path);
    ShellExecuteW(NULL, L"open", L"explorer.exe", args, NULL, SW_SHOWNORMAL);
}

static void ensure_icon(ShelfItem *item, float s)
{
    if (item->tried) return;
    item->tried = true;
    icon_load_without_shadow(item->path, (int)lroundf(32.f * s), &item->icon);
}

static void draw_shelf(Popup *p, Ui *u)
{
    float s = u->s, x = p->ox + SHELF_PAD * s, w = (p->w - 2.f * SHELF_PAD) * s;
    float header_y = p->oy + (SHELF_HEADER * 0.5f) * s;
    wchar_t title[48];
    if (S.count) swprintf(title, ARRAYSIZE(title), L"Drop Shelf  (%d)", S.count);
    else wcscpy(title, L"Drop Shelf");
    ui_draw_text(u->c, title, x + 4.f * s, header_y, (int)lroundf(13.f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, w);
    ui_separator(u, x, p->oy + SHELF_HEADER * s, w);

    float list_top = p->oy + (SHELF_HEADER + 6.f) * s;
    float footer_top = p->oy + (p->h - SHELF_FOOTER) * s;
    float list_h = footer_top - list_top - 6.f * s;
    float row_h = SHELF_ROW_H * s;
    if (!S.count) {
        ui_draw_glyph(u->c, GL_TRAY, x + w * 0.5f, list_top + list_h * 0.36f, (int)lroundf(26.f * s), u->th.text3);
        ui_draw_text(u->c, L"Drop files onto the menu bar", x + w * 0.5f, list_top + list_h * 0.68f,
                     (int)lroundf(12.f * s), FW_NORMAL, u->th.text2, UI_CENTER, w);
        return;
    }

    int visible = (int)(list_h / row_h);
    if (visible < 1) visible = 1;
    int max_scroll = S.count > visible ? S.count - visible : 0;
    if (u->wheel != 0.f) {
        S.scroll -= u->wheel;
        if (S.scroll < 0.f) S.scroll = 0.f;
        if (S.scroll > (float)max_scroll) S.scroll = (float)max_scroll;
        u->wheel = 0.f;
    }
    int first = (int)S.scroll;
    for (int k = 0; k < visible && first + k < S.count; k++) {
        int idx = first + k;
        ShelfItem *item = &S.items[idx];
        ensure_icon(item, s);
        float ry = list_top + (float)k * row_h;
        bool inside = ui_inside(u, x, ry, w, row_h);
        if (inside) canvas_rrect(u->c, x, ry + 2.f * s, w, row_h - 4.f * s, UI_RADIUS_CONTROL * s,
                                 u->th.hover, u->th.hover, 0.f);
        const Image *img = icon_pick(&item->icon, 26.f * s);
        if (img) canvas_image(u->c, img, roundf(x + 8.f * s), roundf(ry + (row_h - 26.f * s) * 0.5f), 26.f * s, 1.f, 1.f);
        else ui_draw_glyph(u->c, GL_FILE, x + 21.f * s, ry + row_h * 0.5f, (int)lroundf(18.f * s), u->th.text2);

        float rx_close = x + w - 16.f * s;
        float rx_reveal = rx_close - 26.f * s;
        float text_w = (inside ? rx_reveal - 16.f * s : x + w - 10.f * s) - (x + 42.f * s);
        ui_draw_text(u->c, item->name, x + 42.f * s, ry + row_h * 0.5f, (int)lroundf(13.f * s), FW_NORMAL,
                     u->th.text, UI_LEFT, text_w);
        bool hit_close = false, hit_reveal = false;
        if (inside) {
            hit_reveal = ui_plain_button(u, 200 + idx, rx_reveal, ry + row_h * 0.5f, 11.f * s, GL_FOLDER_OPEN, true);
            hit_close = ui_plain_button(u, 300 + idx, rx_close, ry + row_h * 0.5f, 11.f * s, GL_CLOSE, true);
        }
        if (hit_close) {
            remove_at(idx);
            u->again = true;
            return;
        }
        if (hit_reveal) {
            reveal_path(item->path);
            p->done = true;
            return;
        }
        if (inside && u->pressed && !hit_close && !hit_reveal) {
            S.drag_armed = true;
            S.drag_index = idx;
            S.drag_x = u->mx;
            S.drag_y = u->my;
        }
        if (S.drag_armed && S.drag_index == idx) {
            if (!u->down) {
                S.drag_armed = false;
                if (inside) {
                    open_uri(item->path);
                    p->done = true;
                    return;
                }
            } else if (hypotf(u->mx - S.drag_x, u->my - S.drag_y) > 6.f * s) {
                S.drag_armed = false;
                p->done = true;
                drag_item_out(idx);
                return;
            }
        }
    }
    if (!u->down) S.drag_armed = false;

    ui_separator(u, x, footer_top, w);
    float bw = (w - 8.f * s) * 0.5f, by = footer_top + 7.f * s, bh = 28.f * s;
    if (ui_row(u, 400, x, by, bw, bh, NULL, L"Copy All", NULL, false, true, false)) {
        copy_all_files(p->hwnd);
        p->done = true;
    }
    if (ui_row(u, 401, x + bw + 8.f * s, by, bw, bh, NULL, L"Clear", NULL, false, true, false)) {
        shelf_clear();
        p->done = true;
    }
}

int shelf_open(RECT anchor, const PopupBar *bar)
{
    int shown = S.count > 6 ? 6 : S.count;
    float height = S.count ? SHELF_HEADER + 12.f + (float)shown * SHELF_ROW_H + SHELF_FOOTER
                           : SHELF_HEADER + 108.f;
    Popup p = {0};
    p.draw = draw_shelf;
    p.place = POP_BELOW_RIGHT;
    p.anchor = anchor;
    p.w = SHELF_WIDTH;
    p.h = height;
    p.radius = UI_RADIUS_PANEL;
    p.first_glass = true;
    popup_set_bar(&p, bar);
    popup_run(&p);
    S.drag_armed = false;
    free_icons();
    return p.switch_to;
}
