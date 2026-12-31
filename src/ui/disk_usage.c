#include "disk_usage.h"
#include "popup.h"
#include "ui.h"
#include "core/platform.h"
#include "search/match_model.h"
#include <shlobj.h>
#include <shlwapi.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

enum {
    DU_MAX_ITEMS = 96,
    DU_MAX_DRIVES = 6,
    DU_W = 480,
    DU_H = 510,
    DU_ROW_H = 40
};

typedef struct DuItem {
    wchar_t  name[MAX_PATH];
    uint64_t bytes;
    bool     dir;
} DuItem;

typedef struct DuDrive {
    wchar_t  root[8];
    uint64_t total, free;
} DuDrive;

static struct {
    SRWLOCK       lock;
    bool          lock_ok;
    HANDLE        thread;
    volatile LONG cancel, scanning;
    volatile LONG64 files_seen, total_bytes;
    wchar_t       dir[MAX_PATH];
    DuItem       *items;
    int           count;
    DuDrive       drives[DU_MAX_DRIVES];
    int           ndrives;
    float         scroll;
    volatile LONG64 last_poke;
    bool          dragging;
    POINT         drag_start;
    int           win_start_x, win_start_y;
} D;

static void fmt_bytes(uint64_t b, wchar_t out[32])
{
    StrFormatByteSizeW((LONGLONG)b, out, 32);
}

static int cmp_desc(const void *a, const void *b)
{
    const DuItem *x = a, *y = b;
    if (x->bytes != y->bytes) return x->bytes < y->bytes ? 1 : -1;
    return _wcsicmp(x->name, y->name);
}

static void load_drives(void)
{
    D.ndrives = 0;
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26 && D.ndrives < DU_MAX_DRIVES; i++) {
        if (!(mask & (1u << i))) continue;
        wchar_t r[4] = { (wchar_t)(L'A' + i), L':', L'\\', 0 };
        if (GetDriveTypeW(r) != DRIVE_FIXED) continue;
        ULARGE_INTEGER avail = {0}, total = {0};
        if (!GetDiskFreeSpaceExW(r, &avail, &total, NULL) || !total.QuadPart) continue;
        wcscpy(D.drives[D.ndrives].root, r);
        D.drives[D.ndrives].total = total.QuadPart;
        D.drives[D.ndrives].free = avail.QuadPart;
        D.ndrives++;
    }
}

static uint64_t folder_bytes(const wchar_t *root)
{
    int scap = 256, sp = 0;
    wchar_t (*stack)[MAX_PATH] = malloc((size_t)scap * sizeof *stack);
    if (!stack) return 0;
    wcsncpy(stack[sp++], root, MAX_PATH - 1);
    stack[sp - 1][MAX_PATH - 1] = 0;
    uint64_t sum = 0;
    WIN32_FIND_DATAW fd;
    wchar_t pat[MAX_PATH + 4];
    while (sp > 0 && !D.cancel) {
        wchar_t cur[MAX_PATH];
        wcscpy(cur, stack[--sp]);
        size_t len = wcslen(cur);
        while (len > 3 && cur[len - 1] == L'\\') cur[--len] = 0;
        if (len + 3 >= MAX_PATH) continue;
        swprintf(pat, ARRAYSIZE(pat), L"%ls%ls*", cur, cur[len - 1] == L'\\' ? L"" : L"\\");
        HANDLE h = FindFirstFileExW(pat, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) continue;
        do {
            const wchar_t *nm = fd.cFileName;
            if (nm[0] == L'.' && (!nm[1] || (nm[1] == L'.' && !nm[2]))) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                if (len + wcslen(nm) + 2 >= MAX_PATH) continue;
                if (sp == scap) {
                    int nc = scap * 2;
                    wchar_t (*g)[MAX_PATH] = realloc(stack, (size_t)nc * sizeof *stack);
                    if (!g) continue;
                    stack = g;
                    scap = nc;
                }
                swprintf(stack[sp], MAX_PATH, L"%ls%ls%ls", cur, cur[len - 1] == L'\\' ? L"" : L"\\", nm);
                sp++;
            } else {
                uint64_t sz = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
                sum += sz;
                InterlockedIncrement64(&D.files_seen);
                LONG64 now = (LONG64)GetTickCount64();
                LONG64 prev = InterlockedCompareExchange64(&D.last_poke, 0, 0);
                if (now - prev > 200 && InterlockedCompareExchange64(&D.last_poke, now, prev) == prev)
                    popup_invalidate();
            }
        } while (!D.cancel && FindNextFileW(h, &fd));
        FindClose(h);
    }
    free(stack);
    return sum;
}

typedef struct ScanReq { wchar_t dir[MAX_PATH]; } ScanReq;

static DWORD WINAPI scan_proc(void *arg)
{
    ScanReq *req = arg;
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
    wchar_t dir[MAX_PATH], pat[MAX_PATH + 4];
    wcscpy(dir, req->dir);
    free(req);

    size_t len = wcslen(dir);
    while (len > 3 && dir[len - 1] == L'\\') dir[--len] = 0;
    swprintf(pat, ARRAYSIZE(pat), L"%ls%ls*", dir, dir[len - 1] == L'\\' ? L"" : L"\\");

    int cap = 64, n = 0;
    DuItem *list = malloc((size_t)cap * sizeof *list);
    uint64_t total = 0;
    WIN32_FIND_DATAW fd;
    HANDLE h = list ? FindFirstFileExW(pat, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH) : INVALID_HANDLE_VALUE;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            const wchar_t *nm = fd.cFileName;
            if (nm[0] == L'.' && (!nm[1] || (nm[1] == L'.' && !nm[2]))) continue;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
            if (n == cap) {
                int nc = cap * 2;
                DuItem *g = realloc(list, (size_t)nc * sizeof *list);
                if (!g) break;
                list = g;
                cap = nc;
            }
            DuItem *it = &list[n];
            wcsncpy(it->name, nm, MAX_PATH - 1);
            it->name[MAX_PATH - 1] = 0;
            it->dir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            if (it->dir) {
                wchar_t sub[MAX_PATH];
                if (len + wcslen(nm) + 2 < MAX_PATH) {
                    swprintf(sub, ARRAYSIZE(sub), L"%ls%ls%ls", dir, dir[len - 1] == L'\\' ? L"" : L"\\", nm);
                    it->bytes = folder_bytes(sub);
                } else it->bytes = 0;
            } else {
                it->bytes = ((uint64_t)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
                InterlockedIncrement64(&D.files_seen);
            }
            total += it->bytes;
            n++;
            LONG64 now = (LONG64)GetTickCount64();
            LONG64 prev = InterlockedCompareExchange64(&D.last_poke, 0, 0);
            if (n == 1 || (now - prev > 250 && InterlockedCompareExchange64(&D.last_poke, now, prev) == prev)) {
                qsort(list, (size_t)n, sizeof list[0], cmp_desc);
                AcquireSRWLockExclusive(&D.lock);
                if (!D.cancel) {
                    free(D.items);
                    int keep = n > DU_MAX_ITEMS ? DU_MAX_ITEMS : n;
                    D.items = malloc((size_t)keep * sizeof *D.items);
                    if (D.items) {
                        memcpy(D.items, list, (size_t)keep * sizeof *D.items);
                        D.count = keep;
                    } else D.count = 0;
                    InterlockedExchange64(&D.total_bytes, (LONGLONG)total);
                }
                ReleaseSRWLockExclusive(&D.lock);
                popup_invalidate();
            }
        } while (!D.cancel && FindNextFileW(h, &fd));
        FindClose(h);
    }
    if (!D.cancel && list) {
        qsort(list, (size_t)n, sizeof list[0], cmp_desc);
        AcquireSRWLockExclusive(&D.lock);
        free(D.items);
        int keep = n > DU_MAX_ITEMS ? DU_MAX_ITEMS : n;
        D.items = keep ? malloc((size_t)keep * sizeof *D.items) : NULL;
        if (D.items && keep) {
            memcpy(D.items, list, (size_t)keep * sizeof *D.items);
            D.count = keep;
        } else D.count = 0;
        InterlockedExchange64(&D.total_bytes, (LONGLONG)total);
        ReleaseSRWLockExclusive(&D.lock);
    }
    free(list);
    SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_END);
    InterlockedExchange(&D.scanning, 0);
    popup_invalidate();
    return 0;
}

static void stop_scan(void)
{
    InterlockedExchange(&D.cancel, 1);
    if (D.thread) {
        WaitForSingleObject(D.thread, 3000);
        CloseHandle(D.thread);
        D.thread = NULL;
    }
    InterlockedExchange(&D.scanning, 0);
}

static void start_scan(const wchar_t *dir)
{
    stop_scan();
    D.dragging = false;
    wcsncpy(D.dir, dir, MAX_PATH - 1);
    D.dir[MAX_PATH - 1] = 0;
    size_t len = wcslen(D.dir);
    while (len > 3 && D.dir[len - 1] == L'\\') D.dir[--len] = 0;
    AcquireSRWLockExclusive(&D.lock);
    free(D.items);
    D.items = NULL;
    D.count = 0;
    ReleaseSRWLockExclusive(&D.lock);
    D.scroll = 0.f;
    InterlockedExchange64(&D.files_seen, 0);
    InterlockedExchange64(&D.total_bytes, 0);
    InterlockedExchange(&D.cancel, 0);
    ScanReq *req = calloc(1, sizeof *req);
    if (!req) return;
    wcscpy(req->dir, D.dir);
    InterlockedExchange(&D.scanning, 1);
    InterlockedExchange64(&D.last_poke, (LONG64)GetTickCount64());
    D.thread = CreateThread(NULL, 0, scan_proc, req, 0, NULL);
    if (!D.thread) {
        free(req);
        InterlockedExchange(&D.scanning, 0);
    }
}

static void go_up(void)
{
    size_t len = wcslen(D.dir);
    if (len <= 3) return;
    wchar_t next[MAX_PATH];
    wcscpy(next, D.dir);
    PathRemoveFileSpecW(next);
    if (wcslen(next) == 2 && next[1] == L':') wcscat(next, L"\\");
    start_scan(next);
}

static void draw_du(Popup *p, Ui *u)
{
    float s = u->s, pad = 14.f * s, x = p->ox + pad, w = p->w * s - 2.f * pad;
    float y = p->oy;
    p->tick_ms = D.scanning ? 200 : 0;

    float hcy = y + 22.f * s;
    Rgba pill = u->th.dark ? (Rgba){u->th.accent.r, u->th.accent.g, u->th.accent.b, 0.22f}
                           : (Rgba){u->th.accent.r, u->th.accent.g, u->th.accent.b, 0.14f};
    canvas_rrect(u->c, x, hcy - 13.f * s, 26.f * s, 26.f * s, 8.f * s, pill, pill, 0.f);
    ui_draw_glyph(u->c, GL_DISK, x + 13.f * s, hcy, (int)lroundf(14.f * s), u->th.accent);
    ui_draw_text(u->c, L"Disk Space", x + 34.f * s, hcy, (int)lroundf(14.f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, 160.f * s);
    if (ui_round_button(u, 800, x + w - 12.f * s, hcy, 11.f * s, GL_CLOSE, false, true)) {
        p->done = true;
        return;
    }
    if (ui_round_button(u, 801, x + w - 38.f * s, hcy, 11.f * s, GL_REFRESH, false, true)) {
        start_scan(D.dir);
        u->again = true;
        return;
    }
    if (ui_round_button(u, 802, x + w - 64.f * s, hcy, 11.f * s, GL_FOLDER_OPEN, false, true)) {
        reveal_in_explorer(D.dir);
        return;
    }
    if (u->pressed && !u->consumed && ui_inside(u, p->ox, p->oy, p->w * s - 82.f * s, 44.f * s)) {
        D.dragging = true;
        GetCursorPos(&D.drag_start);
        D.win_start_x = p->x;
        D.win_start_y = p->y;
        u->active = 850;
        u->consumed = true;
    }
    if (D.dragging) {
        if (!u->down || u->released) {
            D.dragging = false;
            if (u->active == 850) u->active = 0;
            popup_recapture(p);
        } else {
            POINT cur;
            GetCursorPos(&cur);
            int nx = D.win_start_x + (cur.x - D.drag_start.x);
            int ny = D.win_start_y + (cur.y - D.drag_start.y);
            if (nx != p->x || ny != p->y) {
                p->x = nx;
                p->y = ny;
                p->shown_at.x = nx;
                p->shown_at.y = ny;
                SetWindowPos(p->hwnd, NULL, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_SIZEALL));
            u->again = true;
        }
    }
    y += 44.f * s;

    if (D.ndrives > 0) {
        float gap = 6.f * s;
        float dw = (w - (float)(D.ndrives - 1) * gap) / (float)D.ndrives;
        for (int i = 0; i < D.ndrives; i++) {
            const DuDrive *dr = &D.drives[i];
            float dx = x + (float)i * (dw + gap);
            bool active = !_wcsnicmp(D.dir, dr->root, 2);
            Rgba bg = active ? u->th.tile_on : u->th.tile;
            Rgba rim = active ? u->th.accent : u->th.sep;
            canvas_rrect(u->c, dx, y, dw, 42.f * s, 9.f * s, bg, rim, active ? 1.2f * s : 0.7f * s);
            wchar_t lbl[16], free_s[32];
            swprintf(lbl, ARRAYSIZE(lbl), L"%c:", dr->root[0]);
            fmt_bytes(dr->free, free_s);
            ui_draw_text(u->c, lbl, dx + 8.f * s, y + 12.f * s, (int)lroundf(11.5f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, dw - 16.f * s);
            ui_draw_text(u->c, free_s, dx + dw - 8.f * s, y + 12.f * s, (int)lroundf(9.5f * s), FW_NORMAL, u->th.text2, UI_RIGHT, dw - 34.f * s);
            float frac = dr->total ? (float)((double)(dr->total - dr->free) / (double)dr->total) : 0.f;
            float bw = dw - 16.f * s;
            canvas_rrect(u->c, dx + 8.f * s, y + 27.f * s, bw, 6.f * s, 3.f * s, u->th.track, u->th.track, 0.f);
            if (frac > 0.01f) {
                Rgba bar = frac > 0.9f ? (Rgba){0.92f, 0.28f, 0.28f, 1.f} : u->th.accent;
                canvas_rrect(u->c, dx + 8.f * s, y + 27.f * s, fmaxf(6.f * s, bw * frac), 6.f * s, 3.f * s, bar, bar, 0.f);
            }
            if (ui_hit(u, 820 + i, dx, y, dw, 42.f * s)) {
                start_scan(dr->root);
                u->again = true;
                return;
            }
        }
        y += 50.f * s;
    }

    static const struct { const wchar_t *name; int csidl; } quick[] = {
        { L"Downloads", CSIDL_PROFILE },
        { L"Desktop", CSIDL_DESKTOPDIRECTORY },
        { L"Documents", CSIDL_MYDOCUMENTS },
        { L"Temp", -1 },
        { L"Home", CSIDL_PROFILE },
    };
    float qgap = 5.f * s, qw = (w - 4.f * qgap) / 5.f;
    for (int i = 0; i < 5; i++) {
        float qx = x + (float)i * (qw + qgap);
        bool over = ui_inside(u, qx, y, qw, 24.f * s);
        canvas_rrect(u->c, qx, y, qw, 24.f * s, 12.f * s, over ? u->th.hover : u->th.tile, u->th.sep, 0.7f * s);
        ui_draw_text(u->c, quick[i].name, qx + qw * 0.5f, y + 12.f * s, (int)lroundf(10.5f * s), FW_MEDIUM, u->th.text2, UI_CENTER, qw - 6.f * s);
        if (ui_hit(u, 830 + i, qx, y, qw, 24.f * s)) {
            wchar_t target[MAX_PATH] = L"";
            if (quick[i].csidl == -1) GetTempPathW(ARRAYSIZE(target), target);
            else if (i == 0 && SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_PROFILE, NULL, 0, target))) wcscat(target, L"\\Downloads");
            else SHGetFolderPathW(NULL, quick[i].csidl, NULL, 0, target);
            if (target[0]) start_scan(target);
            u->again = true;
            return;
        }
    }
    y += 32.f * s;

    bool can_up = wcslen(D.dir) > 3;
    if (can_up && ui_round_button(u, 810, x + 11.f * s, y + 12.f * s, 11.f * s, GL_LEFT, false, true)) {
        go_up();
        u->again = true;
        return;
    }
    float px_off = can_up ? 28.f * s : 2.f * s;
    ui_draw_text(u->c, D.dir, x + px_off, y + 12.f * s, (int)lroundf(11.5f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, w - px_off - 120.f * s);
    wchar_t tot_s[32], stat[64];
    uint64_t total = (uint64_t)InterlockedCompareExchange64(&D.total_bytes, 0, 0);
    fmt_bytes(total, tot_s);
    if (D.scanning) swprintf(stat, ARRAYSIZE(stat), L"Scanning\x2026 %ls", tot_s);
    else swprintf(stat, ARRAYSIZE(stat), L"%ls", tot_s);
    ui_draw_text(u->c, stat, x + w, y + 12.f * s, (int)lroundf(11.f * s), FW_MEDIUM, u->th.accent, UI_RIGHT, 118.f * s);
    y += 28.f * s;
    ui_separator(u, x, y, w);
    y += 4.f * s;

    AcquireSRWLockShared(&D.lock);
    int n = D.count;
    float footer_top = p->oy + p->h * s - 28.f * s;
    float list_h = footer_top - y - 4.f * s;
    float row_h = DU_ROW_H * s;
    int visible = (int)fmaxf(1.f, floorf(list_h / row_h));
    int max_scroll = n > visible ? n - visible : 0;
    if (u->wheel != 0.f && max_scroll > 0) {
        D.scroll -= u->wheel;
        D.scroll = clampf(D.scroll, 0.f, (float)max_scroll);
        u->wheel = 0.f;
    } else if (D.scroll > (float)max_scroll) {
        D.scroll = (float)max_scroll;
    }
    if (!n) {
        ui_draw_text(u->c, D.scanning ? L"Scanning folder sizes\x2026" : L"Empty folder", x + w * 0.5f,
                     y + list_h * 0.5f, (int)lroundf(12.5f * s), FW_NORMAL, u->th.text2, UI_CENTER, w);
    } else {
        uint64_t top_bytes = D.items[0].bytes ? D.items[0].bytes : 1;
        int first = (int)floorf(D.scroll + 0.001f);
        float rw = max_scroll > 0 ? w - 8.f * s : w;
        for (int k = 0; k < visible && first + k < n; k++) {
            const DuItem *it = &D.items[first + k];
            float ry = y + (float)k * row_h;
            bool inside = ui_inside(u, x, ry + 2.f * s, rw, row_h - 4.f * s);
            if (inside)
                canvas_rrect(u->c, x, ry + 2.f * s, rw, row_h - 4.f * s, 8.f * s, u->th.hover, u->th.hover, 0.f);
            float frac = (float)((double)it->bytes / (double)top_bytes);
            Rgba bar = { u->th.accent.r, u->th.accent.g, u->th.accent.b, 0.16f };
            canvas_rrect(u->c, x + 2.f * s, ry + 4.f * s, fmaxf(4.f * s, (rw - 4.f * s) * frac), row_h - 8.f * s, 6.f * s, bar, bar, 0.f);
            ui_draw_glyph(u->c, it->dir ? GL_FOLDER : GL_FILE, x + 16.f * s, ry + row_h * 0.5f,
                          (int)lroundf(15.f * s), it->dir ? u->th.accent : u->th.text2);
            wchar_t sz[32];
            fmt_bytes(it->bytes, sz);
            float pct = total ? (float)((double)it->bytes * 100.0 / (double)total) : 0.f;
            wchar_t meta[48];
            swprintf(meta, ARRAYSIZE(meta), L"%ls  (%.0f%%)", sz, pct);
            float right_pad = inside ? 30.f * s : 10.f * s;
            ui_draw_text(u->c, it->name, x + 32.f * s, ry + row_h * 0.5f, (int)lroundf(12.f * s),
                         FW_MEDIUM, u->th.text, UI_LEFT, rw - 150.f * s);
            ui_draw_text(u->c, meta, x + rw - right_pad, ry + row_h * 0.5f, (int)lroundf(11.f * s),
                         FW_NORMAL, u->th.text2, UI_RIGHT, 108.f * s);
            bool hit_open = inside && ui_plain_button(u, 900 + k, x + rw - 14.f * s, ry + row_h * 0.5f, 10.f * s, GL_FOLDER_OPEN, true);
            bool hit_row = !hit_open && ui_hit(u, 1000 + k, x, ry + 2.f * s, rw - (inside ? 28.f * s : 0.f), row_h - 4.f * s);
            if (hit_open || hit_row) {
                wchar_t full[MAX_PATH];
                size_t dl = wcslen(D.dir);
                swprintf(full, ARRAYSIZE(full), L"%ls%ls%ls", D.dir, D.dir[dl - 1] == L'\\' ? L"" : L"\\", it->name);
                ReleaseSRWLockShared(&D.lock);
                if (hit_open || !it->dir) reveal_in_explorer(full);
                else start_scan(full);
                u->again = true;
                return;
            }
        }
        if (max_scroll > 0) {
            float thumb_h = fmaxf(20.f * s, (list_h - 6.f * s) * ((float)visible / (float)n));
            float thumb_y = y + 3.f * s + (list_h - 6.f * s - thumb_h) * (D.scroll / (float)max_scroll);
            canvas_rrect(u->c, x + w - 3.f * s, thumb_y, 3.f * s, thumb_h, 1.5f * s, u->th.text3, u->th.text3, 0.f);
        }
    }
    ReleaseSRWLockShared(&D.lock);

    ui_separator(u, x, footer_top, w);
    wchar_t foot[96];
    swprintf(foot, ARRAYSIZE(foot), L"%lld files  \x00B7  Click folder to drill down", (long long)InterlockedCompareExchange64(&D.files_seen, 0, 0));
    ui_draw_text(u->c, foot, x, footer_top + 14.f * s, (int)lroundf(10.5f * s), FW_NORMAL, u->th.text3, UI_LEFT, w - 40.f * s);
    ui_draw_text(u->c, L"Esc", x + w, footer_top + 14.f * s, (int)lroundf(10.5f * s), FW_MEDIUM, u->th.text3, UI_RIGHT, 32.f * s);
}

void disk_usage_open(void)
{
    if (!D.lock_ok) {
        InitializeSRWLock(&D.lock);
        D.lock_ok = true;
    }
    load_drives();
    wchar_t start[MAX_PATH] = L"";
    if (SUCCEEDED(SHGetFolderPathW(NULL, CSIDL_PROFILE, NULL, 0, start))) wcscat(start, L"\\Downloads");
    else if (D.ndrives) wcscpy(start, D.drives[0].root);
    else wcscpy(start, L"C:\\");
    start_scan(start);

    POINT pt;
    GetCursorPos(&pt);
    MONITORINFO mi = { .cbSize = sizeof mi };
    GetMonitorInfoW(MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST), &mi);
    Popup p = {0};
    p.draw = draw_du;
    p.place = POP_CENTER;
    p.anchor = mi.rcWork;
    p.w = DU_W;
    p.h = DU_H;
    p.radius = UI_RADIUS_PANEL;
    p.first_glass = true;
    popup_run(&p);

    stop_scan();
    D.dragging = false;
    AcquireSRWLockExclusive(&D.lock);
    free(D.items);
    D.items = NULL;
    D.count = 0;
    ReleaseSRWLockExclusive(&D.lock);
}
