#include "timer_panel.h"
#include "ui/ui.h"
#include "ui/notice.h"
#include "menubar/menubar.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { LAP_MAX = 6, MODE_TIMER = 0, MODE_CYCLE = 1, MODE_SW = 2 };
enum { PHASE_WORK = 0, PHASE_SHORT = 1, PHASE_LONG = 2 };

static struct {
    int       mode;
    int       set_minutes;
    bool      timer_running;
    ULONGLONG timer_end;
    LONGLONG  timer_left_ms;
    int       work_min, short_min, long_min, rounds;
    int       phase, round;
    bool      cycle_running;
    ULONGLONG cycle_end;
    LONGLONG  cycle_left_ms;
    bool      sw_running;
    ULONGLONG sw_start;
    ULONGLONG sw_accum;
    ULONGLONG laps[LAP_MAX];
    int       nlaps;
} M = { .mode = MODE_CYCLE, .set_minutes = 5, .work_min = 25, .short_min = 2, .long_min = 15, .rounds = 4, .round = 1 };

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

static int phase_minutes(int phase)
{
    if (phase == PHASE_SHORT) return M.short_min;
    if (phase == PHASE_LONG) return M.long_min;
    return M.work_min;
}

static ULONGLONG cycle_left(void)
{
    if (!M.cycle_running) return M.cycle_left_ms > 0 ? (ULONGLONG)M.cycle_left_ms : (ULONGLONG)phase_minutes(M.phase) * 60000ull;
    ULONGLONG now = GetTickCount64();
    return M.cycle_end > now ? M.cycle_end - now : 0;
}

static void cycle_enter(int phase, int round, bool run)
{
    M.phase = phase;
    M.round = round < 1 ? 1 : round > M.rounds ? M.rounds : round;
    ULONGLONG dur = (ULONGLONG)phase_minutes(phase) * 60000ull;
    M.cycle_left_ms = (LONGLONG)dur;
    M.cycle_end = GetTickCount64() + dur;
    M.cycle_running = run;
}

static void cycle_advance(bool run)
{
    if (M.phase == PHASE_WORK) {
        if (M.round >= M.rounds) cycle_enter(PHASE_LONG, M.round, run);
        else cycle_enter(PHASE_SHORT, M.round, run);
    } else if (M.phase == PHASE_SHORT) {
        cycle_enter(PHASE_WORK, M.round + 1, run);
    } else {
        cycle_enter(PHASE_WORK, 1, run);
    }
}

void timer_panel_start_minutes(int minutes)
{
    if (minutes < 1) minutes = 1;
    if (minutes > 600) minutes = 600;
    M.mode = MODE_TIMER;
    M.set_minutes = minutes;
    M.timer_left_ms = (LONGLONG)minutes * 60000ll;
    M.timer_end = GetTickCount64() + (ULONGLONG)minutes * 60000ull;
    M.timer_running = true;
    menubar_timer_changed();
}

void timer_panel_tick(void)
{
    ULONGLONG now = GetTickCount64();
    bool changed = false;
    if (M.timer_running && now >= M.timer_end) {
        M.timer_running = false;
        M.timer_left_ms = 0;
        notice_chime();
        changed = true;
    }
    if (M.cycle_running && now >= M.cycle_end) {
        cycle_advance(true);
        notice_chime();
        changed = true;
    }
    if (changed || M.timer_running || M.cycle_running || M.sw_running)
        menubar_timer_changed();
}

unsigned timer_panel_due_ms(void)
{
    ULONGLONG due = 0;
    if (M.timer_running) due = timer_left() + 1ull;
    if (M.cycle_running && (!due || cycle_left() < due)) due = cycle_left() + 1ull;
    return (unsigned)due;
}

bool timer_panel_badge(wchar_t out[16])
{
    if (M.cycle_running) {
        wchar_t t[16];
        fmt_ms(cycle_left() + 999ull, false, t);
        const wchar_t *tag = M.phase == PHASE_WORK ? L"Work" : M.phase == PHASE_SHORT ? L"Break" : L"Rest";
        swprintf(out, 16, L"%ls %ls", tag, t);
        return true;
    }
    if (M.timer_running) {
        fmt_ms(timer_left() + 999ull, false, out);
        return true;
    }
    if (M.sw_running) {
        fmt_ms(sw_elapsed(), false, out);
        return true;
    }
    return false;
}

static bool draw_btn(Ui *u, int id, float x, float y, float w, float h, const wchar_t *label, bool primary)
{
    float s = u->s;
    bool over = ui_inside(u, x, y, w, h);
    UiMotion m = ui_control_motion(u, id, over, over && u->active == id && u->down);
    Rgba bg = primary ? u->th.accent : u->th.tile;
    float shade = 1.f - 0.14f * m.press;
    if (primary) shade *= 1.f - 0.08f * m.hover;
    else bg.a = fminf(1.f, bg.a + 0.10f * m.hover);
    bg.r *= shade; bg.g *= shade; bg.b *= shade;
    Rgba rim = primary ? u->th.accent : u->th.sep;
    Rgba fg = primary ? u->th.on_accent : u->th.text;
    canvas_rrect(u->c, x, y, w, h, UI_RADIUS_CONTROL * s, bg, rim, primary ? 0.f : 0.8f * s);
    ui_draw_text(u->c, label, x + w * 0.5f, y + h * 0.5f, (int)lroundf(12.f * s), FW_SEMIBOLD, fg, UI_CENTER, w - 8.f * s);
    return ui_hit(u, id, x, y, w, h);
}

static void draw_stepper(Ui *u, int id, float x, float y, float w, const wchar_t *label, int *val, int min_v, int max_v, const wchar_t *unit)
{
    float s = u->s, h = 26.f * s, cy = y + h * 0.5f, bw = 26.f * s;
    ui_draw_text(u->c, label, x + 2.f * s, cy, (int)lroundf(11.5f * s), FW_MEDIUM, u->th.text2, UI_LEFT, w * 0.48f);
    float rx = x + w - bw;
    if (draw_btn(u, id + 1, rx, y, bw, h, L"+", false) && *val < max_v) {
        (*val)++;
        cycle_enter(M.phase, M.round, false);
        u->again = true;
    }
    wchar_t vbuf[24];
    swprintf(vbuf, ARRAYSIZE(vbuf), L"%d%ls", *val, unit);
    ui_draw_text(u->c, vbuf, rx - 28.f * s, cy, (int)lroundf(11.5f * s), FW_SEMIBOLD, u->th.text, UI_CENTER, 48.f * s);
    if (draw_btn(u, id, rx - 56.f * s - bw, y, bw, h, L"-", false) && *val > min_v) {
        (*val)--;
        cycle_enter(M.phase, M.round, false);
        u->again = true;
    }
}

void timer_panel_draw(Popup *p, Ui *u)
{
    float s = u->s, W = 292.f, pad = 14.f * s, x = p->ox + pad, w = W * s - 2.f * pad;
    float y = p->oy + 12.f * s;
    p->w = W;
    p->tick_ms = (M.timer_running || M.cycle_running || M.sw_running) ? 100 : 0;

    float tw = (w - 8.f * s) / 3.f;
    static const wchar_t *const tabs[3] = { L"Timer", L"Cycle", L"Stopwatch" };
    for (int i = 0; i < 3; i++) {
        float tx = x + (float)i * (tw + 4.f * s);
        bool on = M.mode == i;
        Rgba bg = on ? u->th.select : u->th.tile;
        Rgba fg = on ? u->th.on_select : u->th.text2;
        canvas_rrect(u->c, tx, y, tw, 26.f * s, 13.f * s, bg, on ? bg : u->th.sep, on ? 0.f : 0.7f * s);
        ui_draw_text(u->c, tabs[i], tx + tw * 0.5f, y + 13.f * s, (int)lroundf(11.f * s),
                     on ? FW_SEMIBOLD : FW_MEDIUM, fg, UI_CENTER, tw - 6.f * s);
        if (ui_hit(u, 590 + i, tx, y, tw, 26.f * s)) {
            M.mode = i;
            u->again = true;
            return;
        }
    }
    y += 38.f * s;

    if (M.mode == MODE_TIMER) {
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
                if (ui_hit(u, 630 + i, cx, y, cw, 24.f * s)) {
                    M.set_minutes = presets[i].min;
                    M.timer_left_ms = (LONGLONG)presets[i].min * 60000ll;
                    u->again = true;
                    return;
                }
            }
            y += 32.f * s;
            float step_w = 40.f * s;
            bool hit_minus = draw_btn(u, 601, x, y, step_w, 26.f * s, L"-1m", false);
            bool hit_plus = draw_btn(u, 602, x + w - step_w, y, step_w, 26.f * s, L"+1m", false);
            wchar_t cur_m[32];
            swprintf(cur_m, ARRAYSIZE(cur_m), L"%d min", M.set_minutes);
            ui_draw_text(u->c, cur_m, p->ox + W * 0.5f * s, y + 13.f * s, (int)lroundf(12.f * s), FW_MEDIUM, u->th.text2, UI_CENTER, w - 90.f * s);
            if (hit_minus && M.set_minutes > 1) { M.set_minutes--; M.timer_left_ms = (LONGLONG)M.set_minutes * 60000ll; u->again = true; return; }
            if (hit_plus && M.set_minutes < 180) { M.set_minutes++; M.timer_left_ms = (LONGLONG)M.set_minutes * 60000ll; u->again = true; return; }
            y += 34.f * s;
        }
        float bw = (w - 8.f * s) * 0.5f;
        bool hit_main = draw_btn(u, 610, x, y, bw, 32.f * s, M.timer_running ? L"Pause" : L"Start", true);
        bool hit_rst = draw_btn(u, 611, x + bw + 8.f * s, y, bw, 32.f * s, L"Reset", false);
        if (hit_main) {
            if (M.timer_running) {
                M.timer_left_ms = (LONGLONG)timer_left();
                M.timer_running = false;
            } else {
                ULONGLONG dur = M.timer_left_ms > 0 ? (ULONGLONG)M.timer_left_ms : (ULONGLONG)M.set_minutes * 60000ull;
                M.timer_end = GetTickCount64() + dur;
                M.timer_running = true;
            }
            menubar_timer_changed();
            u->again = true;
            return;
        }
        if (hit_rst) {
            M.timer_running = false;
            M.timer_left_ms = (LONGLONG)M.set_minutes * 60000ll;
            menubar_timer_changed();
            u->again = true;
            return;
        }
        y += 44.f * s;
    } else if (M.mode == MODE_CYCLE) {
        ULONGLONG left = cycle_left();
        const wchar_t *pname = M.phase == PHASE_WORK ? L"Work" : M.phase == PHASE_SHORT ? L"Short Break" : L"Long Break";
        Rgba pcol = M.phase == PHASE_WORK ? u->th.accent
                  : M.phase == PHASE_SHORT ? (Rgba){0.19f, 0.82f, 0.35f, 1.f}
                  : (Rgba){0.37f, 0.36f, 0.90f, 1.f};
        wchar_t status[48];
        swprintf(status, ARRAYSIZE(status), L"%ls  \x00B7  Round %d of %d", pname, M.round, M.rounds);
        ui_draw_text(u->c, status, p->ox + W * 0.5f * s, y + 8.f * s, (int)lroundf(11.5f * s), FW_SEMIBOLD, pcol, UI_CENTER, w);
        y += 22.f * s;
        wchar_t readout[16];
        fmt_ms(M.cycle_running ? left + 999ull : left, false, readout);
        ui_draw_text(u->c, readout, p->ox + W * 0.5f * s, y + 24.f * s, (int)lroundf(38.f * s),
                     FW_SEMIBOLD, u->th.text, UI_CENTER, w);
        y += 50.f * s;

        float dot_r = 4.f * s, gap = 10.f * s;
        float total_w = (float)M.rounds * (dot_r * 2.f) + (float)(M.rounds - 1) * gap;
        float dx = p->ox + (W * s - total_w) * 0.5f;
        for (int i = 0; i < M.rounds; i++) {
            bool done = i + 1 < M.round || (i + 1 == M.round && M.phase == PHASE_LONG);
            bool cur = i + 1 == M.round;
            Rgba c = done || cur ? pcol : u->th.track;
            if (cur && !done && M.phase == PHASE_WORK) c.a = 0.75f;
            canvas_rrect(u->c, dx, y, dot_r * 2.f, dot_r * 2.f, dot_r, c, c, 0.f);
            dx += dot_r * 2.f + gap;
        }
        y += 18.f * s;

        if (!M.cycle_running) {
            draw_stepper(u, 640, x, y, w, L"Work", &M.work_min, 1, 120, L"m"); y += 30.f * s;
            draw_stepper(u, 642, x, y, w, L"Break", &M.short_min, 1, 30, L"m"); y += 30.f * s;
            draw_stepper(u, 644, x, y, w, L"Long break", &M.long_min, 1, 60, L"m"); y += 30.f * s;
            draw_stepper(u, 646, x, y, w, L"Rounds", &M.rounds, 1, 12, L""); y += 34.f * s;
        }
        float bw = (w - 12.f * s) / 3.f;
        bool hit_main = draw_btn(u, 650, x, y, bw, 32.f * s, M.cycle_running ? L"Pause" : L"Start", true);
        bool hit_skip = draw_btn(u, 651, x + bw + 6.f * s, y, bw, 32.f * s, L"Skip", false);
        bool hit_rst = draw_btn(u, 652, x + (bw + 6.f * s) * 2.f, y, bw, 32.f * s, L"Reset", false);
        if (hit_main) {
            if (M.cycle_running) {
                M.cycle_left_ms = (LONGLONG)cycle_left();
                M.cycle_running = false;
            } else {
                ULONGLONG dur = M.cycle_left_ms > 0 ? (ULONGLONG)M.cycle_left_ms : (ULONGLONG)phase_minutes(M.phase) * 60000ull;
                M.cycle_end = GetTickCount64() + dur;
                M.cycle_running = true;
            }
            menubar_timer_changed();
            u->again = true;
            return;
        }
        if (hit_skip) {
            cycle_advance(M.cycle_running);
            menubar_timer_changed();
            u->again = true;
            return;
        }
        if (hit_rst) {
            cycle_enter(PHASE_WORK, 1, false);
            menubar_timer_changed();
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
        bool hit_main = draw_btn(u, 620, x, y, bw, 32.f * s, M.sw_running ? L"Pause" : L"Start", true);
        bool hit_aux = draw_btn(u, 621, x + bw + 8.f * s, y, bw, 32.f * s, M.sw_running ? L"Lap" : L"Reset", false);
        if (hit_main) {
            if (M.sw_running) {
                M.sw_accum = sw_elapsed();
                M.sw_running = false;
            } else {
                M.sw_start = GetTickCount64();
                M.sw_running = true;
            }
            menubar_timer_changed();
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
            menubar_timer_changed();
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
