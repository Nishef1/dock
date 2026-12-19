/*
 * tray.c - the usage icon in the notification area.
 *
 * The icon is drawn by hand into a small 32-bit DIB: one bar per metric the
 * user turned on, coloured green, orange or red by load. It is redrawn only
 * when a rounded reading changes, so an idle machine costs nothing.
 */
#include "tray.h"
#include "app.h"
#include "system/system.h"
#include "menubar/panels.h"
#include "ui/menu.h"
#include <shellapi.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

enum { TRAY_ID = 1, CMD_ACTIVITY = 1, CMD_SETTINGS, CMD_QUIT };

static struct {
    HWND  owner;
    bool  added;
    UINT  msg_created;
    HICON icon;
    int   sig;
    bool  in_panel;
} t;

static Rgba col4(float r, float g, float b, float a) { Rgba c = { r, g, b, a }; return c; }

static int kinds(int *out)
{
    const Config *c = &app.cfg;
    int n = 0;
    if (c->st_cpu) out[n++] = STAT_CPU;
    if (c->st_ram) out[n++] = STAT_RAM;
    if (c->st_gpu) out[n++] = STAT_GPU;
    if (c->st_disk) out[n++] = STAT_DISK;
    if (n == 0) out[n++] = STAT_CPU;
    return n;
}

static uint32_t argb(Rgba c)
{
    int a = (int)lroundf(c.a * 255.f);
    int r = (int)lroundf(c.r * c.a * 255.f), g = (int)lroundf(c.g * c.a * 255.f), b = (int)lroundf(c.b * c.a * 255.f);
    return (uint32_t)a << 24 | (uint32_t)r << 16 | (uint32_t)g << 8 | (uint32_t)b;
}

static void fill(uint32_t *px, int W, int x0, int y0, int x1, int y1, uint32_t v)
{
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            if (x >= 0 && y >= 0 && x < W && y < W) px[y * W + x] = v;
}

static HICON make_icon(const Stats *s)
{
    int W = GetSystemMetrics(SM_CXSMICON);
    if (W < 16) W = 16;
    BITMAPV5HEADER bh;
    memset(&bh, 0, sizeof bh);
    bh.bV5Size = sizeof bh;
    bh.bV5Width = W;
    bh.bV5Height = -W;
    bh.bV5Planes = 1;
    bh.bV5BitCount = 32;
    bh.bV5Compression = BI_BITFIELDS;
    bh.bV5RedMask = 0x00FF0000;
    bh.bV5GreenMask = 0x0000FF00;
    bh.bV5BlueMask = 0x000000FF;
    bh.bV5AlphaMask = 0xFF000000;
    void *bits = NULL;
    HDC dc = GetDC(NULL);
    HBITMAP color = CreateDIBSection(dc, (BITMAPINFO *)&bh, DIB_RGB_COLORS, &bits, NULL, 0);
    ReleaseDC(NULL, dc);
    if (!color || !bits) return NULL;
    uint32_t *px = bits;
    memset(px, 0, (size_t)W * W * 4);

    /* the taskbar is dark unless the system uses the light theme */
    DWORD light = 0, sz = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"SystemUsesLightTheme", RRF_RT_REG_DWORD, NULL, &light, &sz);
    Rgba fg = light ? col4(0.f, 0.f, 0.f, 1.f) : col4(1.f, 1.f, 1.f, 1.f);
    Rgba track = fg;
    track.a = 0.25f;

    int k[STAT_COUNT], n = kinds(k);
    int gap = W >= 24 ? 2 : 1;
    int bw = (W - gap * (n - 1)) / n;
    if (bw > W / 3) bw = W / 3;
    int total = n * bw + (n - 1) * gap, x = (W - total) / 2;
    int top = W / 8, bottom = W - W / 8, h = bottom - top;
    for (int i = 0; i < n; i++) {
        float v = s->valid ? s->pct[k[i]] : 0.f;
        if (v < 0.f) v = 0.f;
        if (v > 100.f) v = 100.f;
        int fh = (int)lroundf((float)h * v / 100.f);
        if (fh < 1) fh = 1;
        fill(px, W, x, top, x + bw, bottom, argb(track));
        fill(px, W, x, bottom - fh, x + bw, bottom, argb(panel_load_color(v, fg)));
        x += bw + gap;
    }

    HBITMAP mask = CreateBitmap(W, W, 1, 1, NULL);
    ICONINFO ii;
    memset(&ii, 0, sizeof ii);
    ii.fIcon = TRUE;
    ii.hbmColor = color;
    ii.hbmMask = mask;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    return icon;
}

static void tooltip(const Stats *s, wchar_t *out, int cap)
{
    if (!s->valid) { swprintf(out, cap, L"%ls - reading usage\x2026", APP_NAME); return; }
    static const wchar_t *names[STAT_COUNT] = { L"CPU", L"Memory", L"GPU", L"Disk" };
    int len = 0;
    out[0] = 0;
    for (int i = 0; i < STAT_COUNT; i++) {
        if (s->pct[i] < 0.f) continue;
        len += swprintf(out + len, (size_t)(cap - len), L"%ls%ls %.0f%%", len ? L"\n" : L"", names[i], s->pct[i]);
        if (len >= cap - 1) break;
    }
}

static void notify(DWORD op, const Stats *s)
{
    NOTIFYICONDATAW nd;
    memset(&nd, 0, sizeof nd);
    nd.cbSize = sizeof nd;
    nd.hWnd = t.owner;
    nd.uID = TRAY_ID;
    nd.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP | NIF_SHOWTIP;
    nd.uCallbackMessage = WM_TRAY;
    nd.hIcon = t.icon;
    tooltip(s, nd.szTip, (int)(sizeof nd.szTip / sizeof nd.szTip[0]));
    if (Shell_NotifyIconW(op, &nd) && op == NIM_ADD) {
        nd.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nd);
        t.added = true;
    }
}

static int signature(const Stats *s)
{
    int k[STAT_COUNT], n = kinds(k), sig = n;
    for (int i = 0; i < STAT_COUNT; i++) sig = sig * 37 + (s->valid ? (int)lroundf(s->pct[i]) : -1);
    return sig;
}

void tray_update(void)
{
    if (!t.added) return;
    Stats s;
    stats_get(&s);
    int sig = signature(&s);
    if (sig == t.sig) return;
    t.sig = sig;
    HICON old = t.icon;
    t.icon = make_icon(&s);
    notify(NIM_MODIFY, &s);
    if (old) DestroyIcon(old);
}

void tray_apply(HWND owner)
{
    t.owner = owner;
    if (!t.msg_created) t.msg_created = RegisterWindowMessageW(L"TaskbarCreated");
    if (!app.cfg.st_tray) { tray_remove(); return; }
    Stats s;
    stats_get(&s);
    t.sig = signature(&s);
    HICON old = t.icon;
    t.icon = make_icon(&s);
    notify(t.added ? NIM_MODIFY : NIM_ADD, &s);
    if (old) DestroyIcon(old);
}

void tray_remove(void)
{
    if (t.added) {
        NOTIFYICONDATAW nd;
        memset(&nd, 0, sizeof nd);
        nd.cbSize = sizeof nd;
        nd.hWnd = t.owner;
        nd.uID = TRAY_ID;
        Shell_NotifyIconW(NIM_DELETE, &nd);
        t.added = false;
    }
    if (t.icon) { DestroyIcon(t.icon); t.icon = NULL; }
}

static void show_activity(POINT pt)
{
    if (t.in_panel) return;
    t.in_panel = true;
    PanelHost h;
    memset(&h, 0, sizeof h);
    h.anchor.left = pt.x - 1;
    h.anchor.right = pt.x + 1;
    h.anchor.top = pt.y - 1;
    h.anchor.bottom = pt.y + 1;
    h.bar_current = -1;
    panel_show(PANEL_STATS, &h);
    t.in_panel = false;
}

static void show_menu(POINT pt)
{
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, CMD_ACTIVITY, L"Activity");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, CMD_SETTINGS, APP_NAME L" Settings\x2026");
    AppendMenuW(m, MF_STRING, CMD_QUIT, L"Quit " APP_NAME);
    SetForegroundWindow(t.owner);
    RECT a = { pt.x, pt.y, pt.x + 1, pt.y + 1 };
    int cmd = menu_track_at(m, a, POP_ABOVE);
    DestroyMenu(m);
    if (cmd == CMD_ACTIVITY) show_activity(pt);
    else if (cmd == CMD_SETTINGS) app_open_settings();
    else if (cmd == CMD_QUIT) app_quit();
}

bool tray_message(UINT msg, WPARAM wp, LPARAM lp)
{
    if (t.msg_created && msg == t.msg_created) {        /* Explorer restarted */
        t.added = false;
        if (app.cfg.st_tray) tray_apply(t.owner);
        return true;
    }
    if (msg != WM_TRAY) return false;
    (void)lp;
    POINT pt = { (short)LOWORD(wp), (short)HIWORD(wp) };  /* version 4: anchor in wParam */
    switch (LOWORD(lp)) {
    case NIN_SELECT:
    case NIN_KEYSELECT:
        show_activity(pt);
        break;
    case WM_CONTEXTMENU:
        show_menu(pt);
        break;
    }
    return true;
}
