#include "clipboard_hist.h"
#include "popup.h"
#include "ui.h"
#include "core/platform.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>

enum { CLIP_CAP = 32, CLIP_MAX_CHARS = 2048, CLIP_ROW_H = 44, CLIP_WIDTH = 340, CLIP_TOP = 84, CLIP_FOOTER = 42 };

typedef struct ClipItem {
    wchar_t *text;
    wchar_t  preview[96];
    int      len;
} ClipItem;

static struct {
    ClipItem items[CLIP_CAP];
    int      count;
    wchar_t  query[64];
    float    scroll;
    bool     focused;
} C;

int clipboard_hist_count(void) { return C.count; }

static void make_preview(const wchar_t *src, wchar_t out[96])
{
    int n = 0;
    bool space = true;
    for (; *src && n < 95; src++) {
        wchar_t ch = *src;
        if (ch == L'\r' || ch == L'\n' || ch == L'\t' || ch == L' ') {
            if (!space) {
                out[n++] = L' ';
                space = true;
            }
            continue;
        }
        out[n++] = ch;
        space = false;
    }
    while (n && out[n - 1] == L' ') n--;
    out[n] = 0;
}

static void free_item(ClipItem *item)
{
    free(item->text);
    item->text = NULL;
    item->preview[0] = 0;
    item->len = 0;
}

void clipboard_hist_clear(void)
{
    for (int i = 0; i < C.count; i++) free_item(&C.items[i]);
    C.count = 0;
    C.scroll = 0.f;
}

static bool excluded_format(void)
{
    static UINT exclude_fmt, can_upload;
    if (!exclude_fmt) {
        exclude_fmt = RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing");
        can_upload = RegisterClipboardFormatW(L"CanIncludeInClipboardHistory");
    }
    if (exclude_fmt && IsClipboardFormatAvailable(exclude_fmt)) return true;
    if (can_upload && IsClipboardFormatAvailable(can_upload)) {
        HANDLE h = GetClipboardData(can_upload);
        const DWORD *flag = h ? GlobalLock(h) : NULL;
        bool deny = flag && *flag == 0;
        if (flag) GlobalUnlock(h);
        if (deny) return true;
    }
    return false;
}

void clipboard_hist_capture(HWND owner)
{
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT) || !OpenClipboard(owner)) return;
    if (excluded_format()) {
        CloseClipboard();
        return;
    }
    HANDLE h = GetClipboardData(CF_UNICODETEXT);
    const wchar_t *src = h ? GlobalLock(h) : NULL;
    wchar_t *copy = NULL;
    int len = 0;
    if (src) {
        size_t full = wcsnlen(src, CLIP_MAX_CHARS);
        len = (int)full;
        if (len > 0) {
            copy = malloc(((size_t)len + 1) * sizeof *copy);
            if (copy) {
                memcpy(copy, src, (size_t)len * sizeof *copy);
                copy[len] = 0;
            }
        }
        GlobalUnlock(h);
    }
    CloseClipboard();
    if (!copy) return;
    wchar_t preview[96];
    make_preview(copy, preview);
    if (!preview[0]) {
        free(copy);
        return;
    }
    int found = -1;
    for (int i = 0; i < C.count; i++) {
        if (C.items[i].len == len && !wcscmp(C.items[i].text, copy)) {
            found = i;
            break;
        }
    }
    if (found == 0) {
        free(copy);
        return;
    }
    if (found > 0) {
        ClipItem moved = C.items[found];
        memmove(&C.items[1], &C.items[0], (size_t)found * sizeof C.items[0]);
        C.items[0] = moved;
        free(copy);
        return;
    }
    if (C.count == CLIP_CAP) {
        free_item(&C.items[CLIP_CAP - 1]);
        C.count--;
    }
    if (C.count > 0) memmove(&C.items[1], &C.items[0], (size_t)C.count * sizeof C.items[0]);
    C.items[0].text = copy;
    C.items[0].len = len;
    wcscpy(C.items[0].preview, preview);
    C.count++;
}

static bool matches_query(const ClipItem *item, const wchar_t *query)
{
    if (!query[0]) return true;
    size_t qlen = wcslen(query);
    for (const wchar_t *at = item->text; *at; at++) {
        size_t i = 0;
        while (i < qlen && at[i] && towlower(at[i]) == towlower(query[i])) i++;
        if (i == qlen) return true;
    }
    return false;
}

static void remove_at(int idx)
{
    if (idx < 0 || idx >= C.count) return;
    free_item(&C.items[idx]);
    memmove(&C.items[idx], &C.items[idx + 1], (size_t)(C.count - idx - 1) * sizeof C.items[0]);
    C.count--;
}

static void draw_history(Popup *p, Ui *u)
{
    float s = u->s, x = p->ox + UI_INSET_CARD * s, w = (p->w - 2.f * UI_INSET_CARD) * s;
    wchar_t title[48];
    if (C.count) swprintf(title, ARRAYSIZE(title), L"Clipboard  (%d)", C.count);
    else wcscpy(title, L"Clipboard");
    ui_draw_text(u->c, title, x + 4.f * s, p->oy + 22.f * s, (int)lroundf(13.f * s), FW_SEMIBOLD,
                 u->th.text, UI_LEFT, w);
    if (!C.focused) {
        u->focus = 10;
        C.focused = true;
    }
    ui_text_field(u, 10, x, p->oy + 40.f * s, w, 30.f * s, C.query, ARRAYSIZE(C.query),
                  L"Search copied text…", GL_SEARCH, false);
    ui_separator(u, x, p->oy + 78.f * s, w);

    int matched[CLIP_CAP], nmatch = 0;
    for (int i = 0; i < C.count; i++)
        if (matches_query(&C.items[i], C.query)) matched[nmatch++] = i;

    float list_top = p->oy + CLIP_TOP * s;
    float footer_top = p->oy + (p->h - CLIP_FOOTER) * s;
    float list_h = footer_top - list_top - 4.f * s;
    float row_h = CLIP_ROW_H * s;
    if (!nmatch) {
        ui_draw_glyph(u->c, L"\xF160", x + w * 0.5f, list_top + list_h * 0.36f, (int)lroundf(26.f * s), u->th.text3);
        ui_draw_text(u->c, C.count ? L"No matches" : L"Copied text appears here", x + w * 0.5f,
                     list_top + list_h * 0.68f, (int)lroundf(12.f * s), FW_NORMAL, u->th.text2, UI_CENTER, w);
    } else {
        int visible = (int)(list_h / row_h);
        if (visible < 1) visible = 1;
        int max_scroll = nmatch > visible ? nmatch - visible : 0;
        if (u->wheel != 0.f) {
            C.scroll -= u->wheel;
            if (C.scroll < 0.f) C.scroll = 0.f;
            if (C.scroll > (float)max_scroll) C.scroll = (float)max_scroll;
            u->wheel = 0.f;
        }
        int first = (int)C.scroll;
        for (int k = 0; k < visible && first + k < nmatch; k++) {
            int idx = matched[first + k];
            ClipItem *item = &C.items[idx];
            float ry = list_top + (float)k * row_h;
            bool inside = ui_inside(u, x, ry, w, row_h);
            if (inside)
                canvas_rrect(u->c, x, ry + 2.f * s, w, row_h - 4.f * s, UI_RADIUS_CONTROL * s,
                             u->th.hover, u->th.hover, 0.f);
            float right_pad = inside ? 30.f * s : 10.f * s;
            ui_draw_text(u->c, item->preview, x + 10.f * s, ry + row_h * 0.5f - 6.f * s, (int)lroundf(13.f * s),
                         FW_NORMAL, u->th.text, UI_LEFT, w - 10.f * s - right_pad);
            wchar_t meta[32];
            swprintf(meta, ARRAYSIZE(meta), L"%d chars", item->len);
            ui_draw_text(u->c, meta, x + 10.f * s, ry + row_h * 0.5f + 10.f * s, (int)lroundf(10.5f * s),
                         FW_NORMAL, u->th.text3, UI_LEFT, w - 20.f * s);
            bool hit_del = false;
            if (inside)
                hit_del = ui_plain_button(u, 300 + idx, x + w - 16.f * s, ry + row_h * 0.5f, 11.f * s, GL_CLOSE, true);
            if (hit_del) {
                remove_at(idx);
                u->again = true;
                return;
            }
            if (inside && u->released && !u->consumed && !hit_del && u->active == 0) {
                clipboard_set_text(p->hwnd, item->text);
                p->done = true;
                return;
            }
        }
    }

    ui_separator(u, x, footer_top, w);
    if (ui_row(u, 400, x, footer_top + 7.f * s, w, 28.f * s, NULL, L"Clear History", NULL, false, C.count > 0, false)) {
        clipboard_hist_clear();
        p->done = true;
    }
}

void clipboard_hist_open(RECT anchor)
{
    C.query[0] = 0;
    C.scroll = 0.f;
    C.focused = false;
    int shown = C.count > 6 ? 6 : C.count < 3 ? 3 : C.count;
    Popup p = {0};
    p.draw = draw_history;
    p.place = POP_BELOW_RIGHT;
    p.anchor = anchor;
    p.w = CLIP_WIDTH;
    p.h = CLIP_TOP + (float)shown * CLIP_ROW_H + 8.f + CLIP_FOOTER;
    p.radius = UI_RADIUS_PANEL;
    p.first_glass = true;
    popup_run(&p);
}
