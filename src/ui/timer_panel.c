#include "timer_panel.h"
#include "ui/ui.h"
#include "menubar/menubar.h"
#include <math.h>
#include <stdio.h>

enum { LAP_MAX = 6 };

static struct {
    int       mode;
    int       set_minutes;
    bool      timer_running;
    ULONGLONG timer_end;
    LONGLONG  timer_left_ms;
    bool      sw_running;
    ULONGLONG sw_start;
    ULONGLONG sw_accum;
    ULONGLONG laps[LAP_MAX];
    int       nlaps;
} M = { .set_minutes = 5 };

static void fmt_ms(ULONGLONG ms, bool tenths, wchar_t out[16])
{
    ULONGLONG total = ms / 1000ull;
    ULONGLONG h = total / 3600ull;
    ULONGLONG m = (total / 60ull) % 60ull;
    ULONGLONG s = total % 60ull;
    if (h > 0) swprintf(out, 16, L"%llu:%02llu:%02llu", (unsigned long long)h, (unsigned long long)m, (unsigned long long)s);
    else if (tenths) swprintf(out, 16, L"%02llu:%02llu.%llu", (unsigned long long)m, (unsigned long long)s, (unsigned long long)((ms / 100ull) % 10ull));
    else swprintf(out, 16, L"%02llu:%02llu", (unsigned long long)m, (unsigned long long)s);
}

static ULONGLONG sw_elapsed(void)
{
    if (!M.sw_running) return M.sw_accum;
    ULONGLONG now = GetTickCount64();
    return M.sw_accum + (now >= M.sw_start ? now - M.sw_start : 0);
}

static ULONGLONG timer_left(void)
{
    if (!M.timer_running) return M.timer_left_ms > 0 ? (ULONGLONG)M.timer_left_ms : (ULONGLONG)M.set_minutes * 60000ull;
    ULONGLONG now = GetTickCount64();
    return M.timer_end > now ? M.timer_end - now : 0;
}

void timer_panel_start_minutes(int minutes)
{
    if (minutes < 1) minutes = 1;
    if (minutes > 600) minutes = 600;
    M.mode = 0;
    M.set_minutes = minutes;
    M.timer_left_ms = (LONGLONG)minutes * 60000ll;
    M.timer_end = GetTickCount64() + (ULONGLONG)minutes * 60000ull;
    M.timer_running = true;
    menubar_repaint();
}

void timer_panel_tick(void)
{
    if (M.timer_running && GetTickCount64() >= M.timer_end) {
        M.timer_running = false;
        M.timer_left_ms = 0;
        MessageBeep(MB_ICONASTERISK);
        menubar_repaint();
    } else if (M.timer_running || M.sw_running) {
        menubar_repaint();
    }
}

bool timer_panel_badge(wchar_t out[16])
{
    if (M.timer_running) {
        ULONGLONG left = timer_left();
        fmt_ms(left + 999ull, false, out);
        return true;
    }
    if (M.sw_running) {
        fmt_ms(sw_elapsed(), false, out);
        return true;
    }
    return false;
}

static void draw_btn(Ui *u, int id, float x, float y, float w, float h, const wchar_t *label, bool primary, bool *clicked)
{
    float s = u->s;
    bool over = ui_inside(u, x, y, w, h);
    Rgba bg = primary ? u->th.accent : over ? u->th.hover : u->th.tile;
    Rgba rim = primary ? u->th.accent : u->th.sep;
    Rgba fg = primary ? u->th.on_accent : u->th.text;
    canvas_rrect(u->c, x, y, w, h, UI_RADIUS_CONTROL * s, bg, rim, primary ? 0.f : 0.8f * s);
    ui_draw_text(u->c, label, x + w * 0.5f, y + h * 0.5f, (int)lroundf(12.f * s), FW_SEMIBOLD, fg, UI_CENTER, w - 8.f * s);
    if (over && u->released && !u->consumed) {
        u->consumed = true;
        *clicked = true;
    }
    (void)id;
}

void timer_panel_draw(Popup *p, Ui *u)
{
    float s = u->s, W = 280.f, pad = 14.f * s, x = p->ox + pad, w = W * s - 2.f * pad;
    float y = p->oy + 12.f * s;
    p->w = W;
    p->tick_ms = (M.timer_running || M.sw_running) ? 100 : 0;

    float tw = (w - 6.f * s) * 0.5f;
    static const wchar_t *const tabs[2] = { L"Timer", L"Stopwatch" };
    for (int i = 0; i < 2; i++) {
        float tx = x + (float)i * (tw + 6.f * s);
        bool on = M.mode == i;
        Rgba bg = on ? u->th.select : u->th.tile;
        Rgba fg = on ? u->th.on_select : u->th.text2;
        canvas_rrect(u->c, tx, y, tw, 26.f * s, 13.f * s, bg, on ? bg : u->th.sep, on ? 0.f : 0.7f * s);
        ui_draw_text(u->c, tabs[i], tx + tw * 0.5f, y + 13.f * s, (int)lroundf(11.5f * s),
                     on ? FW_SEMIBOLD : FW_MEDIUM, fg, UI_CENTER, tw - 8.f * s);
        if (ui_inside(u, tx, y, tw, 26.f * s) && u->released && !u->consumed) {
            u->consumed = true;
            M.mode = i;
            u->again = true;
            return;
        }
    }
    y += 38.f * s;

    if (M.mode == 0) {
        ULONGLONG left = timer_left();
        wchar_t readout[16];
        fmt_ms(M.timer_running ? left + 999ull : left, false, readout);
        ui_draw_text(u->c, readout, p->ox + W * 0.5f * s, y + 26.f * s, (int)lroundf(38.f * s),
                     FW_SEMIBOLD, u->th.text, UI_CENTER, w);
        y += 58.f * s;

        if (!M.timer_running) {
            static const struct { const wchar_t *label; int min; } presets[] = {
                { L"1m", 1 }, { L"5m", 5 }, { L"10m", 10 }, { L"15m", 15 }, { L"25m", 25 }, { L"1h", 60 }
            };
            float cw = (w - 5.f * 4.f * s) / 6.f;
            for (int i = 0; i < (int)ARRAYSIZE(presets); i++) {
                float cx = x + (float)i * (cw + 4.f * s);
                bool sel = M.set_minutes == presets[i].min && M.timer_left_ms == (LONGLONG)presets[i].min * 60000ll;
                Rgba bg = sel ? u->th.tile_on : u->th.tile;
                canvas_rrect(u->c, cx, y, cw, 24.f * s, 8.f * s, bg, sel ? u->th.accent : u->th.sep, 0.8f * s);
                ui_draw_text(u->c, presets[i].label, cx + cw * 0.5f, y + 12.f * s, (int)lroundf(10.5f * s),
                             sel ? FW_SEMIBOLD : FW_NORMAL, u->th.text, UI_CENTER, cw);
                if (ui_inside(u, cx, y, cw, 24.f * s) && u->released && !u->consumed) {
                    u->consumed = true;
                    M.set_minutes = presets[i].min;
                    M.timer_left_ms = (LONGLONG)presets[i].min * 60000ll;
                    u->again = true;
                    return;
                }
            }
            y += 32.f * s;
            float step_w = 40.f * s;
            bool hit_minus = false, hit_plus = false;
            draw_btn(u, 601, x, y, step_w, 26.f * s, L"-1m", false, &hit_minus);
            draw_btn(u, 602, x + w - step_w, y, step_w, 26.f * s, L"+1m", false, &hit_plus);
            wchar_t cur_m[32];
            swprintf(cur_m, ARRAYSIZE(cur_m), L"%d min", M.set_minutes);
            ui_draw_text(u->c, cur_m, p->ox + W * 0.5f * s, y + 13.f * s, (int)lroundf(12.f * s), FW_MEDIUM, u->th.text2, UI_CENTER, w - 90.f * s);
            if (hit_minus && M.set_minutes > 1) { M.set_minutes--; M.timer_left_ms = (LONGLONG)M.set_minutes * 60000ll; u->again = true; return; }
            if (hit_plus && M.set_minutes < 180) { M.set_minutes++; M.timer_left_ms = (LONGLONG)M.set_minutes * 60000ll; u->again = true; return; }
            y += 34.f * s;
        }
        float bw = (w - 8.f * s) * 0.5f;
        bool hit_main = false, hit_rst = false;
        draw_btn(u, 610, x, y, bw, 32.f * s, M.timer_running ? L"Pause" : L"Start", true, &hit_main);
        draw_btn(u, 611, x + bw + 8.f * s, y, bw, 32.f * s, L"Reset", false, &hit_rst);
        if (hit_main) {
            if (M.timer_running) {
                M.timer_left_ms = (LONGLONG)timer_left();
                M.timer_running = false;
            } else {
                ULONGLONG dur = M.timer_left_ms > 0 ? (ULONGLONG)M.timer_left_ms : (ULONGLONG)M.set_minutes * 60000ull;
                M.timer_end = GetTickCount64() + dur;
                M.timer_running = true;
            }
            menubar_repaint();
            u->again = true;
            return;
        }
        if (hit_rst) {
            M.timer_running = false;
            M.timer_left_ms = (LONGLONG)M.set_minutes * 60000ll;
            menubar_repaint();
            u->again = true;
            return;
        }
        y += 44.f * s;
    } else {
        ULONGLONG elapsed = sw_elapsed();
        wchar_t readout[16];
        fmt_ms(elapsed, true, readout);
        ui_draw_text(u->c, readout, p->ox + W * 0.5f * s, y + 26.f * s, (int)lroundf(34.f * s),
                     FW_SEMIBOLD, u->th.text, UI_CENTER, w);
        y += 58.f * s;
        float bw = (w - 8.f * s) * 0.5f;
        bool hit_main = false, hit_aux = false;
        draw_btn(u, 620, x, y, bw, 32.f * s, M.sw_running ? L"Pause" : L"Start", true, &hit_main);
        draw_btn(u, 621, x + bw + 8.f * s, y, bw, 32.f * s, M.sw_running ? L"Lap" : L"Reset", false, &hit_aux);
        if (hit_main) {
            if (M.sw_running) {
                M.sw_accum = sw_elapsed();
                M.sw_running = false;
            } else {
                M.sw_start = GetTickCount64();
                M.sw_running = true;
            }
            menubar_repaint();
            u->again = true;
            return;
        }
        if (hit_aux) {
            if (M.sw_running) {
                if (M.nlaps < LAP_MAX) memmove(&M.laps[1], &M.laps[0], (size_t)M.nlaps * sizeof M.laps[0]);
                else memmove(&M.laps[1], &M.laps[0], (size_t)(LAP_MAX - 1) * sizeof M.laps[0]);
                M.laps[0] = elapsed;
                if (M.nlaps < LAP_MAX) M.nlaps++;
            } else {
                M.sw_accum = 0;
                M.nlaps = 0;
            }
            menubar_repaint();
            u->again = true;
            return;
        }
        y += 40.f * s;
        for (int i = 0; i < M.nlaps; i++) {
            wchar_t lbl[16], lt[16];
            swprintf(lbl, ARRAYSIZE(lbl), L"Lap %d", M.nlaps - i);
            fmt_ms(M.laps[i], true, lt);
            ui_draw_text(u->c, lbl, x + 6.f * s, y + 10.f * s, (int)lroundf(11.f * s), FW_NORMAL, u->th.text2, UI_LEFT, 80.f * s);
            ui_draw_text(u->c, lt, x + w - 6.f * s, y + 10.f * s, (int)lroundf(11.5f * s), FW_MEDIUM, u->th.text, UI_RIGHT, 100.f * s);
            y += 20.f * s;
        }
        y += 8.f * s;
    }
    p->h = (y - p->oy) / s;
}
