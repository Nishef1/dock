/*
 * menubar.c - a macOS-style menu bar across the top of the primary monitor.
 *
 * Left: a system menu, the name of the app in front and its menus (classic
 * Win32 menus are read with GetMenu and opened in the app itself). Right:
 * keyboard layout, battery, network, volume, search and the clock.
 *
 * It is an app bar (ABE_TOP), so maximised windows stop below it, and it is
 * drawn the same way as the dock: one layered window, glass or blur.
 */
#include "menubar.h"
#include "app/app.h"
#include "core/platform.h"
#include "render/canvas.h"
#include "render/glass.h"
#include "shell/shell.h"
#include <windowsx.h>
#include <shellapi.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#define WM_APP_APPBAR (WM_APP + 2)
#define TIMER_TICK    1
#define MAX_EL        40

typedef enum {
    EL_SYSTEM, EL_APPNAME, EL_MENU, EL_INPUT, EL_BATTERY, EL_WIFI, EL_VOLUME, EL_SEARCH, EL_CLOCK
} ElKind;

typedef struct El {
    ElKind  kind;
    wchar_t text[96];
    int     index;          /* menu position for EL_MENU */
    wchar_t mnemonic;
    bool    right;          /* laid out from the right edge */
    float   x, w;
    Mask    mask;
} El;

enum {
    ID_ABOUT = 100, ID_SYSSETTINGS, ID_DOCKSETTINGS, ID_TASKMGR, ID_SLEEP, ID_RESTART, ID_SHUTDOWN,
    ID_LOCK, ID_SIGNOUT, ID_QUIT_LITEDOCK,
    ID_MINIMIZE, ID_ZOOM, ID_CLOSEWIN, ID_QUITAPP
};

static struct {
    HWND   hwnd, backdrop;
    Canvas cv;
    Glass  glass;
    bool   need_capture, dirty, shown;
    float  s;
    RECT   mon;
    int    win_x, win_y, win_w, win_h;
    bool   appbar;
    El     el[MAX_EL];
    int    nel;
    int    hot, open;
    bool   tracking;
    bool   bg_dark;         /* what is behind the bar is dark: use light text */
    int    bd_kind;
    HWND   fg;
    wchar_t app_name[128];
    wchar_t clock[96];
    wchar_t lang[16];
    int    battery;         /* -1 none, else percent */
    bool   charging;
    const wchar_t *icon_font;
} b;

HWND menubar_hwnd(void) { return b.shown ? b.hwnd : NULL; }
bool menubar_busy(void) { return b.shown && (b.dirty || b.need_capture); }

static const Config *cfg(void) { return &app.cfg; }

/* ---------- facts shown in the bar ---------- */

static int CALLBACK font_found(const LOGFONTW *lf, const TEXTMETRICW *tm, DWORD type, LPARAM lp)
{
    (void)lf; (void)tm; (void)type;
    *(bool *)lp = true;
    return 0;
}

static bool font_exists(const wchar_t *face)
{
    LOGFONTW lf;
    memset(&lf, 0, sizeof lf);
    lf.lfCharSet = DEFAULT_CHARSET;
    wcsncpy(lf.lfFaceName, face, LF_FACESIZE - 1);
    bool found = false;
    HDC dc = GetDC(NULL);
    EnumFontFamiliesExW(dc, &lf, font_found, (LPARAM)&found, 0);
    ReleaseDC(NULL, dc);
    return found;
}

static void process_path(HWND h, wchar_t *out, DWORD cap)
{
    out[0] = 0;
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return;
    if (!QueryFullProcessImageNameW(p, 0, out, &cap)) out[0] = 0;
    CloseHandle(p);
}

static void app_name_of(HWND h, wchar_t *out, int cap)
{
    out[0] = 0;
    if (!h) return;
    wchar_t exe[MAX_PATH];
    process_path(h, exe, MAX_PATH);
    const wchar_t *base = wcsrchr(exe, L'\\');
    base = base ? base + 1 : exe;
    if (!_wcsicmp(base, L"explorer.exe")) {
        wcsncpy(out, L"File Explorer", (size_t)cap - 1);
        return;
    }
    if (!_wcsicmp(base, L"ApplicationFrameHost.exe") || !exe[0] || !exe_description(exe, out, cap)) {
        GetWindowTextW(h, out, cap);
        wchar_t *dash = wcsrchr(out, L'-');            /* "Document - App" -> "App" */
        if (dash && dash[1] == L' ') memmove(out, dash + 2, (wcslen(dash + 2) + 1) * sizeof(wchar_t));
    }
    if (!out[0] && exe[0]) {
        wcsncpy(out, base, (size_t)cap - 1);
        wchar_t *dot = wcsrchr(out, L'.');
        if (dot) *dot = 0;
    }
}

static void read_clock(wchar_t *out, int cap)
{
    wchar_t date[48] = L"", time[48] = L"";
    if (cfg()->mb_date) GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, 0, NULL, L"ddd MMM d", date, 48, NULL);
    GetTimeFormatEx(LOCALE_NAME_USER_DEFAULT, cfg()->mb_seconds ? 0 : TIME_NOSECONDS, NULL, NULL, time, 48);
    if (date[0]) swprintf(out, (size_t)cap, L"%ls   %ls", date, time);
    else swprintf(out, (size_t)cap, L"%ls", time);
}

static void read_lang(wchar_t *out, int cap)
{
    HWND fg = b.fg ? b.fg : GetForegroundWindow();
    HKL hkl = GetKeyboardLayout(fg ? GetWindowThreadProcessId(fg, NULL) : 0);
    LCID lcid = MAKELCID(LOWORD((DWORD_PTR)hkl), SORT_DEFAULT);
    wchar_t name[16] = L"";
    if (!GetLocaleInfoW(lcid, LOCALE_SISO639LANGNAME, name, 16)) wcscpy(name, L"--");
    CharUpperW(name);
    wcsncpy(out, name, (size_t)cap - 1);
    out[cap - 1] = 0;
}

static void read_battery(int *pct, bool *charging)
{
    SYSTEM_POWER_STATUS ps;
    *pct = -1;
    *charging = false;
    if (!cfg()->mb_battery || !GetSystemPowerStatus(&ps)) return;
    if (ps.BatteryFlag == 128 || ps.BatteryFlag == 255 || ps.BatteryLifePercent > 100) return;
    *pct = ps.BatteryLifePercent;
    *charging = ps.ACLineStatus == 1;
}

/* ---------- elements ---------- */

static float font_px(void) { return roundf((float)b.win_h * 0.47f); }

static void add(ElKind kind, const wchar_t *text, bool right, int index, wchar_t mn)
{
    if (b.nel >= MAX_EL) return;
    El *e = &b.el[b.nel++];
    memset(e, 0, sizeof *e);
    e->kind = kind;
    e->right = right;
    e->index = index;
    e->mnemonic = mn;
    wcsncpy(e->text, text, 95);
}

static void free_elements(void)
{
    for (int i = 0; i < b.nel; i++) mask_free(&b.el[i].mask);
    b.nel = 0;
}

static void rebuild(void)
{
    free_elements();
    float px = font_px();
    add(EL_SYSTEM, L"", false, 0, 0);
    if (b.app_name[0]) add(EL_APPNAME, b.app_name, false, 0, 0);

    HMENU menu = (cfg()->mb_app_menus && b.fg && IsWindow(b.fg)) ? GetMenu(b.fg) : NULL;
    int n = menu && IsMenu(menu) ? GetMenuItemCount(menu) : 0;
    for (int i = 0; i < n && i < 16; i++) {
        wchar_t raw[96] = L"", clean[96];
        if (GetMenuStringW(menu, (UINT)i, raw, 96, MF_BYPOSITION) <= 0) continue;
        wchar_t mn = 0;
        int k = 0;
        for (int j = 0; raw[j] && k < 95; j++) {
            if (raw[j] == L'\t') break;
            if (raw[j] == L'&') {
                if (raw[j + 1] == L'&') { clean[k++] = L'&'; j++; continue; }
                if (raw[j + 1]) mn = raw[j + 1];
                continue;
            }
            clean[k++] = raw[j];
        }
        clean[k] = 0;
        if (!clean[0]) continue;
        add(EL_MENU, clean, false, i, mn ? mn : clean[0]);
    }

    add(EL_CLOCK, b.clock, true, 0, 0);
    if (b.icon_font) {
        add(EL_SEARCH, L"\xE721", true, 0, 0);
        add(EL_VOLUME, L"\xE767", true, 0, 0);
        add(EL_WIFI, L"\xE701", true, 0, 0);
    }
    if (b.battery >= 0) {
        wchar_t t[16];
        swprintf(t, 16, L"%d%%", b.battery);
        add(EL_BATTERY, t, true, 0, 0);
    }
    add(EL_INPUT, b.lang, true, 0, 0);

    /* text masks and widths */
    float s = b.s, gap = 10.f * s;
    for (int i = 0; i < b.nel; i++) {
        El *e = &b.el[i];
        bool glyph = e->kind == EL_SEARCH || e->kind == EL_VOLUME || e->kind == EL_WIFI;
        if (e->kind == EL_SYSTEM) {
            e->w = roundf(px * 1.25f) + 2.f * gap;
            continue;
        }
        text_mask(e->text, glyph ? b.icon_font : L"Segoe UI", (int)(glyph ? roundf(px * 1.05f) : px),
                  e->kind == EL_APPNAME ? FW_BOLD : (glyph ? FW_NORMAL : FW_MEDIUM), &e->mask);
        e->w = (float)e->mask.w + 2.f * gap;
        if (e->kind == EL_BATTERY) e->w += 30.f * s;
    }
    float x = 8.f * s;
    for (int i = 0; i < b.nel; i++)
        if (!b.el[i].right) { b.el[i].x = x; x += b.el[i].w; }
    float rx = (float)b.win_w - 8.f * s;
    for (int i = 0; i < b.nel; i++)
        if (b.el[i].right) { rx -= b.el[i].w; b.el[i].x = rx; }
    b.dirty = true;
}

static void refresh_facts(bool force)
{
    wchar_t clock[96], lang[16];
    int bat;
    bool chg;
    read_clock(clock, 96);
    read_lang(lang, 16);
    read_battery(&bat, &chg);
    if (force || wcscmp(clock, b.clock) || wcscmp(lang, b.lang) || bat != b.battery || chg != b.charging) {
        wcscpy(b.clock, clock);
        wcscpy(b.lang, lang);
        b.battery = bat;
        b.charging = chg;
        rebuild();
        app_wake();
    }
}

static void schedule_tick(void)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    UINT ms = cfg()->mb_seconds ? 1000u - st.wMilliseconds : 1000u - st.wMilliseconds;
    /* the clock needs minute precision, but the keyboard layout is polled every second */
    SetTimer(b.hwnd, TIMER_TICK, ms + 5, NULL);
}

/* ---------- drawing ---------- */

static int style(void)
{
    int s = cfg()->mb_style;
    if ((s == STYLE_GLASS || s == STYLE_FROSTED) && b.glass.src.px && !b.glass.clean) s = STYLE_BLUR;
    return s;
}

static bool dark_text_bg(void)
{
    int st = style();
    if (st == STYLE_GLASS || st == STYLE_FROSTED) return b.bg_dark;
    return app.dark;
}

static void draw_battery(Canvas *c, float x, float y, float h, Rgba col)
{
    float s = b.s, w = 22.f * s;
    float bh = roundf(h * 0.42f), by = y + (h - bh) * 0.5f;
    Rgba none = { 0, 0, 0, 0 }, dim = col;
    dim.a *= 0.45f;
    canvas_rrect(c, x, by, w, bh, 3.f * s, none, dim, fmaxf(1.f, s));
    canvas_rrect(c, x + w + 1.f * s, by + bh * 0.32f, 1.6f * s, bh * 0.36f, 0.8f * s, dim, dim, 0.f);
    float fw = (w - 4.f * s) * (float)b.battery / 100.f;
    Rgba fill = b.battery <= 15 && !b.charging ? (Rgba){ 1.f, 0.27f, 0.23f, 1.f } : col;
    if (b.charging) fill = (Rgba){ 0.20f, 0.78f, 0.35f, 1.f };
    if (fw > 0.5f) canvas_rrect(c, x + 2.f * s, by + 2.f * s, fw, bh - 4.f * s, 1.6f * s, fill, fill, 0.f);
}

static void render(void)
{
    Canvas *c = &b.cv;
    if (!c->px || !b.shown) return;
    canvas_clear(c);
    float s = b.s, W = (float)b.win_w, H = (float)b.win_h;
    int st = style();
    bool light_text = dark_text_bg();

    if ((st == STYLE_GLASS || st == STYLE_FROSTED) && b.glass.src.px) {
        GlassParams p;
        p.dark = light_text;
        p.tint = (st == STYLE_FROSTED ? 0.30f : 0.08f) + cfg()->tint / 100.f * 0.5f;
        p.refraction = cfg()->refraction / 100.f * 6.f * s;
        p.highlight = cfg()->highlight / 100.f * 0.6f;
        p.saturation = 1.5f;
        p.scale = s;
        glass_rrect(c, &b.glass, b.win_x, b.win_y, -40.f * s, -40.f * s, W + 80.f * s, H + 40.f * s, 0.f, &p);
    } else if (st == STYLE_SOLID) {
        canvas_fill_rect(c, 0, 0, W, H, app.dark ? (Rgba){ 0.11f, 0.11f, 0.12f, 0.96f } : (Rgba){ 0.97f, 0.97f, 0.97f, 0.96f });
    } else {
        float tint = 0.10f + cfg()->tint / 100.f * 0.5f;
        canvas_fill_rect(c, 0, 0, W, H, app.dark ? (Rgba){ 0.10f, 0.10f, 0.11f, tint } : (Rgba){ 1.f, 1.f, 1.f, tint });
    }
    /* hairline at the bottom edge */
    canvas_fill_rect(c, 0, H - fmaxf(1.f, s * 0.75f), W, fmaxf(1.f, s * 0.75f),
                     light_text ? (Rgba){ 1.f, 1.f, 1.f, 0.10f } : (Rgba){ 0.f, 0.f, 0.f, 0.10f });

    Rgba text = light_text ? (Rgba){ 1.f, 1.f, 1.f, 0.96f } : (Rgba){ 0.06f, 0.06f, 0.07f, 0.92f };
    Rgba hl = light_text ? (Rgba){ 1.f, 1.f, 1.f, 0.18f } : (Rgba){ 0.f, 0.f, 0.f, 0.10f };
    float pill_h = H - 6.f * s;
    for (int i = 0; i < b.nel; i++) {
        El *e = &b.el[i];
        if (i == b.open || i == b.hot) {
            Rgba col = hl;
            if (i == b.open) col.a *= 1.6f;
            canvas_rrect(c, e->x + 2.f * s, (H - pill_h) * 0.5f, e->w - 4.f * s, pill_h, 6.f * s, col, col, 0.f);
        }
        if (e->kind == EL_SYSTEM) {            /* a small orb: ring with a dot */
            float r = roundf(font_px() * 0.48f), cx = e->x + e->w * 0.5f, cy = H * 0.5f;
            Rgba none = { 0, 0, 0, 0 };
            canvas_rrect(c, cx - r, cy - r, 2.f * r, 2.f * r, r, none, text, fmaxf(1.4f, 1.7f * s));
            float r2 = r * 0.42f;
            canvas_rrect(c, cx - r2, cy - r2, 2.f * r2, 2.f * r2, r2, text, text, 0.f);
            continue;
        }
        float tx = e->x + 10.f * s;
        if (e->kind == EL_BATTERY) {
            draw_battery(c, tx, 0.f, H, text);
            tx += 30.f * s;
        }
        if (e->mask.a)
            canvas_mask(c, &e->mask, (int)lroundf(tx), (int)lroundf((H - (float)e->mask.h) * 0.5f), text);
    }
    canvas_present(c, b.hwnd, b.win_x, b.win_y);
    b.dirty = false;
}

/* ---------- placement ---------- */

static void appbar_set(bool on)
{
    APPBARDATA abd;
    memset(&abd, 0, sizeof abd);
    abd.cbSize = sizeof abd;
    abd.hWnd = b.hwnd;
    if (!on) {
        if (b.appbar) SHAppBarMessage(ABM_REMOVE, &abd);
        b.appbar = false;
        return;
    }
    if (!b.appbar) {
        abd.uCallbackMessage = WM_APP_APPBAR;
        b.appbar = SHAppBarMessage(ABM_NEW, &abd) != 0;
    }
    if (!b.appbar) return;
    abd.uEdge = ABE_TOP;
    abd.rc = b.mon;
    abd.rc.bottom = abd.rc.top + b.win_h;
    SHAppBarMessage(ABM_QUERYPOS, &abd);
    abd.rc.bottom = abd.rc.top + b.win_h;
    SHAppBarMessage(ABM_SETPOS, &abd);
}

static void place(void)
{
    primary_monitor(&b.mon, NULL);
    b.s = (float)win_dpi(b.hwnd) / 96.f;
    b.win_x = b.mon.left;
    b.win_y = b.mon.top;
    b.win_w = b.mon.right - b.mon.left;
    b.win_h = (int)roundf(cfg()->mb_height * b.s);
    canvas_resize(&b.cv, b.win_w, b.win_h);
    appbar_set(b.shown);
    int st = style();
    int kind = st == STYLE_ACRYLIC ? 2 : (st == STYLE_BLUR ? 1 : 0);
    if (kind != b.bd_kind) {
        set_window_backdrop(b.backdrop, kind, app.dark);
        b.bd_kind = kind;
    }
    if (b.shown && kind && !app.fullscreen)
        SetWindowPos(b.backdrop, NULL, b.win_x, b.win_y, b.win_w, b.win_h,
                     SWP_NOACTIVATE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_SHOWWINDOW);
    else
        ShowWindow(b.backdrop, SW_HIDE);
    rebuild();
    b.need_capture = true;
}

static void capture_background(void)
{
    b.need_capture = false;
    int st = cfg()->mb_style;
    if (!b.shown || app.fullscreen || (st != STYLE_GLASS && st != STYLE_FROSTED)) return;
    RECT rc = { b.win_x, b.win_y, b.win_x + b.win_w, b.win_y + b.win_h };
    HWND self[4];
    int n = app_windows(self, 4);
    float blur = st == STYLE_FROSTED ? fmaxf(cfg()->blur, 16.f) : fmaxf(cfg()->blur, 8.f);
    if (!glass_capture(&b.glass, rc, (int)roundf(blur * b.s), self, n)) return;
    /* average brightness decides between dark and light text, as on macOS */
    double sum = 0.0;
    size_t cnt = 0, total = (size_t)b.glass.src.w * (size_t)b.glass.src.h;
    for (size_t i = 0; i < total; i += 7, cnt++) {
        uint32_t p = b.glass.src.px[i];
        sum += 0.2126 * ((p >> 16) & 255u) + 0.7152 * ((p >> 8) & 255u) + 0.0722 * (p & 255u);
    }
    bool dark = cnt && sum / (double)cnt < 120.0;
    b.bg_dark = dark;
    b.dirty = true;
}

/* ---------- actions ---------- */

static bool confirm(const wchar_t *text)
{
    return MessageBoxW(NULL, text, APP_NAME, MB_OKCANCEL | MB_ICONQUESTION | MB_TOPMOST | MB_SETFOREGROUND) == IDOK;
}

static void power(int what)
{
    if (what == ID_SLEEP) {
        typedef BOOLEAN (WINAPI *Fn)(BOOLEAN, BOOLEAN, BOOLEAN);
        HMODULE m = LoadLibraryW(L"powrprof.dll");
        Fn fn = m ? (Fn)(void *)GetProcAddress(m, "SetSuspendState") : NULL;
        if (fn) fn(FALSE, FALSE, FALSE);
        return;
    }
    if (what == ID_LOCK) { LockWorkStation(); return; }
    const wchar_t *q = what == ID_RESTART ? L"Restart the computer now?"
                     : what == ID_SHUTDOWN ? L"Shut down the computer now?" : L"Sign out now?";
    if (!confirm(q)) return;
    if (what == ID_SIGNOUT) { ExitWindowsEx(EWX_LOGOFF, 0); return; }
    ShellExecuteW(NULL, L"open", L"shutdown.exe", what == ID_RESTART ? L"/r /t 0" : L"/s /t 0", NULL, SW_HIDE);
}

static BOOL CALLBACK close_process_windows(HWND h, LPARAM lp)
{
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid == (DWORD)lp && IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) PostMessageW(h, WM_CLOSE, 0, 0);
    return TRUE;
}

static int popup(HMENU m, const El *e)
{
    HWND prev = b.fg;
    SetForegroundWindow(b.hwnd);
    int cmd = (int)TrackPopupMenuEx(m, TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN | TPM_NONOTIFY,
                                    b.win_x + (int)e->x + (int)(2.f * b.s), b.win_y + b.win_h, b.hwnd, NULL);
    PostMessageW(b.hwnd, WM_NULL, 0, 0);
    if (prev && IsWindow(prev) && !cmd) SetForegroundWindow(prev);
    return cmd;
}

static void open_element(int i)
{
    if (i < 0 || i >= b.nel) return;
    El *e = &b.el[i];
    HWND target = b.fg && IsWindow(b.fg) ? b.fg : NULL;
    b.open = i;
    render();
    HMENU m = NULL;
    int cmd = 0;
    wchar_t buf[192];
    switch (e->kind) {
    case EL_SYSTEM:
        m = CreatePopupMenu();
        AppendMenuW(m, MF_STRING, ID_ABOUT, L"About This PC");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, ID_SYSSETTINGS, L"System Settings\x2026");
        AppendMenuW(m, MF_STRING, ID_DOCKSETTINGS, L"LiteDock Settings\x2026");
        AppendMenuW(m, MF_STRING, ID_TASKMGR, L"Task Manager");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, ID_SLEEP, L"Sleep");
        AppendMenuW(m, MF_STRING, ID_RESTART, L"Restart\x2026");
        AppendMenuW(m, MF_STRING, ID_SHUTDOWN, L"Shut Down\x2026");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, ID_LOCK, L"Lock Screen");
        AppendMenuW(m, MF_STRING, ID_SIGNOUT, L"Sign Out\x2026");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, ID_QUIT_LITEDOCK, L"Quit LiteDock");
        cmd = popup(m, e);
        break;
    case EL_APPNAME:
        m = CreatePopupMenu();
        AppendMenuW(m, MF_STRING | (target ? 0 : MF_GRAYED), ID_MINIMIZE, L"Minimize");
        AppendMenuW(m, MF_STRING | (target ? 0 : MF_GRAYED), ID_ZOOM, target && IsZoomed(target) ? L"Restore" : L"Zoom");
        AppendMenuW(m, MF_STRING | (target ? 0 : MF_GRAYED), ID_CLOSEWIN, L"Close Window");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        swprintf(buf, 192, L"Quit %ls", b.app_name);
        AppendMenuW(m, MF_STRING | (target ? 0 : MF_GRAYED), ID_QUITAPP, buf);
        cmd = popup(m, e);
        break;
    case EL_MENU:
        /* open the app's own menu, in the app */
        if (target) {
            apps_activate(target);
            PostMessageW(target, WM_SYSCOMMAND, SC_KEYMENU, (LPARAM)(WORD)(UINT_PTR)CharLowerW((LPWSTR)(UINT_PTR)e->mnemonic));
        }
        break;
    case EL_INPUT:
        if (target) {
            apps_activate(target);
            PostMessageW(target, WM_INPUTLANGCHANGEREQUEST, INPUTLANGCHANGE_FORWARD, (LPARAM)HKL_NEXT);
        }
        SetTimer(b.hwnd, TIMER_TICK, 250, NULL);
        break;
    case EL_BATTERY:
        ShellExecuteW(NULL, L"open", L"ms-settings:batterysaver", NULL, NULL, SW_SHOWNORMAL);
        break;
    case EL_WIFI:
    case EL_VOLUME:
        send_chord(VK_LWIN, 0, 'A');              /* quick settings */
        break;
    case EL_SEARCH:
        send_chord(VK_LWIN, 0, 'S');
        break;
    case EL_CLOCK:
        send_chord(VK_LWIN, 0, 'N');              /* notifications and calendar */
        break;
    }
    if (m) DestroyMenu(m);
    b.open = -1;
    b.dirty = true;
    app_wake();

    DWORD pid = 0;
    switch (cmd) {
    case ID_ABOUT:        ShellExecuteW(NULL, L"open", L"ms-settings:about", NULL, NULL, SW_SHOWNORMAL); break;
    case ID_SYSSETTINGS:  ShellExecuteW(NULL, L"open", L"ms-settings:", NULL, NULL, SW_SHOWNORMAL); break;
    case ID_DOCKSETTINGS: app_open_settings(); break;
    case ID_TASKMGR:      ShellExecuteW(NULL, L"open", L"taskmgr.exe", NULL, NULL, SW_SHOWNORMAL); break;
    case ID_SLEEP: case ID_RESTART: case ID_SHUTDOWN: case ID_LOCK: case ID_SIGNOUT: power(cmd); break;
    case ID_QUIT_LITEDOCK: app_quit(); break;
    case ID_MINIMIZE:     if (target) ShowWindowAsync(target, SW_MINIMIZE); break;
    case ID_ZOOM:         if (target) ShowWindowAsync(target, IsZoomed(target) ? SW_RESTORE : SW_MAXIMIZE); break;
    case ID_CLOSEWIN:     if (target) PostMessageW(target, WM_CLOSE, 0, 0); break;
    case ID_QUITAPP:
        if (target) {
            GetWindowThreadProcessId(target, &pid);
            if (pid) EnumWindows(close_process_windows, (LPARAM)pid);
        }
        break;
    default: break;
    }
}

static int hit(int x)
{
    for (int i = 0; i < b.nel; i++)
        if ((float)x >= b.el[i].x && (float)x < b.el[i].x + b.el[i].w) return i;
    return -1;
}

static LRESULT CALLBACK bar_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_MOUSEMOVE: {
        if (!b.tracking) {
            TRACKMOUSEEVENT tme = { sizeof tme, TME_LEAVE, h, 0 };
            TrackMouseEvent(&tme);
            b.tracking = true;
        }
        int i = hit(GET_X_LPARAM(lp));
        if (i != b.hot) { b.hot = i; b.dirty = true; app_wake(); }
        return 0;
    }
    case WM_MOUSELEAVE:
        b.tracking = false;
        b.hot = -1;
        b.dirty = true;
        app_wake();
        return 0;
    case WM_LBUTTONDOWN:
        open_element(hit(GET_X_LPARAM(lp)));
        return 0;
    case WM_RBUTTONUP:
        open_element(0);
        return 0;
    case WM_TIMER:
        if (wp == TIMER_TICK) {
            refresh_facts(false);
            schedule_tick();
        }
        return 0;
    case WM_APP_APPBAR:
        if (wp == ABN_POSCHANGED) place();
        return 0;
    case WM_DPICHANGED:
    case WM_DISPLAYCHANGE:
        place();
        app_wake();
        return 0;
    case WM_CLOSE:
        app_quit();
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static LRESULT CALLBACK backdrop_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    if (msg == WM_NCHITTEST) return HTTRANSPARENT;
    return DefWindowProcW(h, msg, wp, lp);
}

/* ---------- public ---------- */

bool menubar_frame(float dt)
{
    (void)dt;
    if (!b.shown) return false;
    if (b.need_capture) capture_background();
    if (b.dirty) render();
    return false;
}

void menubar_background_changed(void)
{
    int st = cfg()->mb_style;
    if (!b.shown || (st != STYLE_GLASS && st != STYLE_FROSTED)) return;
    b.need_capture = true;
}

void menubar_theme_changed(void)
{
    b.bd_kind = -1;
    if (b.shown) place();
}

void menubar_fullscreen_changed(void)
{
    if (!b.shown) return;
    if (app.fullscreen) {
        ShowWindow(b.hwnd, SW_HIDE);
        ShowWindow(b.backdrop, SW_HIDE);
    } else {
        ShowWindow(b.hwnd, SW_SHOWNOACTIVATE);
        place();
    }
}

void menubar_foreground_changed(HWND fg)
{
    if (!b.hwnd) return;
    if (!fg || app_owns(fg)) return;          /* keep showing the app the user was in */
    wchar_t cls[64] = L"";
    GetClassNameW(fg, cls, 64);
    if (!wcscmp(cls, L"Shell_TrayWnd") || !wcscmp(cls, L"Windows.UI.Core.CoreWindow")) return;
    b.fg = fg;
    if (fg == GetShellWindow() || !wcscmp(cls, L"Progman") || !wcscmp(cls, L"WorkerW"))
        wcscpy(b.app_name, L"Desktop");
    else
        app_name_of(fg, b.app_name, 128);
    read_lang(b.lang, 16);
    if (b.shown) {
        rebuild();
        app_wake();
    }
}

void menubar_apply(void)
{
    if (!b.hwnd) return;
    bool want = cfg()->mb_enabled;
    if (want != b.shown) {
        b.shown = want;
        if (want) {
            ShowWindow(b.hwnd, SW_SHOWNOACTIVATE);
        } else {
            ShowWindow(b.hwnd, SW_HIDE);
            ShowWindow(b.backdrop, SW_HIDE);
            appbar_set(false);
            glass_free(&b.glass);
            return;
        }
    }
    if (!b.shown) return;
    refresh_facts(true);
    place();
    schedule_tick();
}

bool menubar_create(void)
{
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.hInstance = app.inst;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.lpfnWndProc = backdrop_proc;
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    wc.lpszClassName = L"LiteDockMenuBarBackdrop";
    RegisterClassExW(&wc);
    wc.lpfnWndProc = bar_proc;
    wc.hbrBackground = NULL;
    wc.lpszClassName = L"LiteDockMenuBar";
    RegisterClassExW(&wc);

    b.hot = b.open = -1;
    b.bd_kind = -1;
    b.battery = -1;
    b.icon_font = font_exists(L"Segoe Fluent Icons") ? L"Segoe Fluent Icons"
                : font_exists(L"Segoe MDL2 Assets") ? L"Segoe MDL2 Assets" : NULL;
    RECT mon;
    primary_monitor(&mon, NULL);
    b.backdrop = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                                 L"LiteDockMenuBarBackdrop", L"", WS_POPUP, mon.left, mon.top, 1, 1,
                                 NULL, NULL, app.inst, NULL);
    b.hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
                             L"LiteDockMenuBar", L"LiteDock Menu Bar", WS_POPUP, mon.left, mon.top, 1, 1,
                             b.backdrop, NULL, app.inst, NULL);
    if (!b.hwnd || !b.backdrop) return false;
    set_window_plain(b.backdrop);
    trace("menubar: windows made, icon font %d", b.icon_font != NULL);
    menubar_foreground_changed(app.last_app);
    trace("menubar: front app read");
    menubar_apply();
    trace("menubar: shown %d, appbar %d, %dx%d", (int)b.shown, (int)b.appbar, b.win_w, b.win_h);
    return true;
}

void menubar_destroy(void)
{
    if (!b.hwnd) return;
    appbar_set(false);
    free_elements();
    glass_free(&b.glass);
    canvas_free(&b.cv);
    DestroyWindow(b.hwnd);
    DestroyWindow(b.backdrop);
    b.hwnd = b.backdrop = NULL;
}
