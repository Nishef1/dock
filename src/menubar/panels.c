#include "core/calendar.h"
#include "panels.h"
#include "ui/notice.h"
#include "ui/flags.h"
#include "ui/timer_panel.h"
#include "ui/disk_usage.h"
#include "ui/tools.h"
#include "app/app.h"
#include "system/system.h"
#include "system/media.h"
#include "system/sound_motion.h"
#include "core/platform.h"
#include "core/motion.h"
#include "settings/settings.h"
#include "launchpad/launchpad.h"
#include <shellapi.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

static Rgba col4(float r, float g, float b, float a) { Rgba c = { r, g, b, a }; return c; }

#define GL_CAMERA    L"\xE722"
#define GL_SHIELD    L"\xE83D"
#define GL_BACK      L"\xE72B"
#define GL_LEAF      L"\xEC0A"
#define GL_SPEED     L"\xEC4A"
#define GL_BALANCE   L"\xE9F5"
#define GL_DEVICE    L"\xE772"
#define GL_ACCESSIBILITY L"\xF158"
#define GL_CAPTIONS      L"\xF159"
#define GL_NEARBY        L"\xF15A"
#define GL_MIC           L"\xF15B"
#define GL_MIC_OFF       L"\xF15C"
#define GL_AWAKE         L"\xF15D"
#define GL_APPEARANCE    L"\xF15E"
#define GL_CAST          L"\xF15F"
#define GL_CLIPBOARD     L"\xF160"
#define GL_QUIET         L"\xF161"


static struct {
    int        view, root, cpu_thread_page, sound_parent, power_parent, bt_page;
    Popup     *p;
    ULONGLONG  read_at;
    uint64_t   seek_token, media_drawn_token;
    float      seek_preview;
    float      vol;
    float      sound_visual, brightness_visual;
    LARGE_INTEGER sound_at, brightness_at, aside_since, beat_at;
    float      beat_level, beat_phase;
    bool       mute, have_audio, have_system_volume, mic_mute, have_mic;
    float      system_volume;
    AudioDevice outs[12];
    int        nouts;
    AudioSession apps[AUDIO_SESSION_MAX];
    int        napps;
    ULONGLONG  apps_at;
    float      bright;
    bool       have_bright, dark;
    DisplayLevel displays[DISPLAY_LEVELS];
    int        ndisplays;
    float      warm;
    bool first_read_pending, stats_on;
    WifiNet    nets[32];
    int        nnets;
    int        pass_for;
    wchar_t    pass[72];
    wchar_t    cur_ssid[64];
    bool       wifi_on_now, wifi_ok;
    NetState   net;
    Stats      st;
    BtDevice   bts[BT_DEVICE_LIMIT];
    int        nbt;
    Battery    bat;
    PowerPlan  plans[6];
    int        nplans;
    KbLayout   kb[16];
    int        nkb;
    HKL        kb_cur;
    int        keyboard_action;
    HWND       target;
    int        cal_y, cal_m, cal_d, cal_page, cal_grid;
    wchar_t    query[96];
    wchar_t    lat[24], lon[24];
    bool       searched, show_coords, open_disk_usage;
} S;

static const Config *cfg(void) { return &app.cfg; }

enum { APP_SLIDER = 540 };
#define MEDIA_CAPSULE_W 46.f
#define MEDIA_ASIDE (MEDIA_CAPSULE_W + UI_GAP)
#define PANEL_TOP 56.f
#define PANEL_SECTION 24.f
#define PANEL_FOOTER (UI_GAP_TIGHT + UI_ROW + UI_GAP)

static void read_sessions(void)
{
    S.napps = audio_sessions(S.apps, AUDIO_SESSION_MAX);
    S.apps_at = GetTickCount64();
}

static void read_system(void)
{
    int view = S.view;
    if (view == PANEL_CONTROL || view == PANEL_SOUND) S.have_audio = audio_get(&S.vol, &S.mute);
    if (view == PANEL_CONTROL) {
        battery_read(&S.bat);
        S.have_bright = display_brightness(&S.bright);
        S.ndisplays = display_levels(S.displays);
        S.dark = dark_mode();
        S.have_mic = audio_mic_get(&S.mic_mute);
    }
    if (view == PANEL_BATTERY) {
        battery_read(&S.bat);
        S.nplans = power_plans(S.plans, 6);
    }
    if (view == PANEL_CONTROL || view == PANEL_WIFI) {
        S.cur_ssid[0] = 0;
        S.wifi_on_now = wifi_current(S.cur_ssid, 64, NULL);
        S.wifi_ok = S.wifi_on_now || wifi_available();
        net_read(&S.net);
    }
    if (view == PANEL_CONTROL || view == PANEL_SOUND) S.nouts = audio_outputs(S.outs, 12);
    if (view == PANEL_SOUND) {
        S.have_system_volume = audio_system_sounds(&S.system_volume, false);
        read_sessions();
    }
    if (view == PANEL_WIFI) S.nnets = wifi_list(S.nets, 32);
    if (view == PANEL_BLUETOOTH || view == PANEL_CONTROL) S.nbt = bt_devices(S.bts, 16);
    if (view == PANEL_KEYBOARD) {
        S.nkb = keyboard_layouts(S.kb, 16);
        S.kb_cur = keyboard_current(S.target);
    }
    if (view == PANEL_STATS) { stats_get(&S.st); net_read(&S.net); }
    S.read_at = GetTickCount64();
}

void panel_volume_changed(float level, bool mute)
{
    if (!S.p || (S.vol == level && S.mute == mute)) return;
    if (S.p->ui.active == 52 || S.p->ui.active == 65 || S.p->ui.active == 500) return;
    S.vol = level;
    S.mute = mute;
    popup_invalidate();
}

static void CALLBACK panel_first_read(HWND h, UINT msg, UINT_PTR id, DWORD time)
{
    (void)msg;
    (void)time;
    KillTimer(h, id);
    if (!S.p || S.p->hwnd != h || S.p->done) return;
    S.first_read_pending = false;
    if (S.view == PANEL_WIFI) wifi_scan();
    if (S.view == PANEL_BLUETOOTH || S.view == PANEL_CONTROL) radio_refresh();
    read_system();
    popup_invalidate();
}

static void go(int view)
{
    bool hold = view >= PANEL_STATS;
    if (hold != S.stats_on) {
        stats_hold(hold);
        S.stats_on = hold;
        if (hold) net_read(&S.net);
    }
    stats_cpu_details(view == PANEL_CPU);
    stats_gpu_details(view == PANEL_GPU);
    stats_disk_details(view == PANEL_DISK);
    if (S.p && S.view != view) {
        bool back = view == PANEL_CONTROL || view == PANEL_STATS ||
                    (view >= PANEL_MEMORY && view <= PANEL_DISK && S.view >= PANEL_CPU_PREFS);
        int drift = system_reduces_motion() ? 0 : (int)lroundf((back ? 16.f : -16.f) * S.p->s);
        popup_crossfade_from_current(S.p, drift);
    }
    S.view = view;
    S.seek_token = 0;
    media_watch(view == PANEL_CONTROL || view == PANEL_MEDIA);
    if (view == PANEL_MEDIA) S.have_audio = audio_get(&S.vol, &S.mute);
    S.pass_for = -1;
    if (view == PANEL_BLUETOOTH) S.bt_page = 0;
    S.first_read_pending = false;
    S.read_at = view == PANEL_CALENDAR || view == PANEL_WEATHER || view == PANEL_MEDIA || view == PANEL_AI_USAGE ||
                view >= PANEL_STATS ? GetTickCount64() : 0;
    if (S.p) { S.p->dirty = true; S.p->ui.again = true; }
}


static void draw_level_percent(Ui *u, float right, float cy, float level)
{
    wchar_t text[8];
    int n = (int)lroundf(fminf(1.f, fmaxf(0.f, level))*100.f);
    swprintf(text, ARRAYSIZE(text), L"%d%%", n);
    ui_draw_text(u->c, text, right, cy, (int)lroundf(11.f*u->s),
                 FW_SEMIBOLD, u->th.text2, UI_RIGHT, 0.f);
}


static Rgba lerp_rgba(Rgba a, Rgba b, float t)
{
    return (Rgba){
        a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t
    };
}

static bool pswitch(Ui *u, int id, float x, float cy, bool on, bool enabled)
{
    float s = u->s, w = 34.f * s, h = 20.f * s, y = cy - h * 0.5f;
    bool inside = enabled && ui_inside(u, x, y, w, h);
    float lit = ui_state_motion(u, id, on);
    Rgba tr = lerp_rgba(u->th.track, u->th.accent, lit);
    if (!enabled) tr.a *= 0.5f;
    canvas_rrect(u->c, x, y, w, h, h * 0.5f, tr, tr, 0.f);
    float k = h - 4.f * s, kx = x + 2.f * s + (w - 4.f * s - k) * lit;
    canvas_rrect_shadow(u->c, kx, y + 2.f * s, k, k, k * 0.5f, 3.f * s, 1.f * s, 0.25f);
    canvas_rrect(u->c, kx, y + 2.f * s, k, k, k * 0.5f, col4(1, 1, 1, 1), col4(1, 1, 1, 1), 0.f);
    if (inside && u->pressed && !u->consumed) { u->active = id; u->consumed = true; }
    if (u->active == id && u->released) {
        u->active = 0;
        return inside;
    }
    return false;
}

static bool header(Ui *u, Popup *p, const wchar_t *title, int sw, bool on, bool *flip)
{
    float s = u->s, x = p->ox + UI_INSET_TEXT * s, cy = p->oy + 24.f * s;
    bool back = false;
    if (S.root == PANEL_CONTROL || S.view == PANEL_THERMALS || (S.view >= PANEL_MEMORY && S.view <= PANEL_DISK) ||
        (S.view != S.root && S.view >= PANEL_CPU)) {
        if (ui_round_button(u, 9001, x + 12.f * s, cy, 12.f * s, GL_BACK, false, true)) back = true;
        x += (24.f + UI_GAP) * s;
    }
    ui_draw_text(u->c, title, x, cy, (int)lroundf(15.f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, 0.f);
    if (sw && flip) *flip = pswitch(u, sw, p->ox + (p->w - UI_INSET_TEXT - 34.f) * s, cy, on, true);
    ui_separator(u, p->ox + UI_INSET_TEXT * s, p->oy + 48.f * s, (p->w - 2.f * UI_INSET_TEXT) * s);
    return back;
}

static bool draw_format_button(Ui *u, Popup *p, int id)
{
    float s = u->s, cy = p->oy + 24.f * s, right = p->ox + (p->w - UI_INSET_TEXT) * s;
    int px = (int)lroundf(12.f * s);
    const wchar_t *label = L"Format";
    float tw = ui_text_w(label, px, FW_MEDIUM);
    float bw = tw + 26.f * s, bh = 24.f * s, bx = right - bw, by = cy - bh * 0.5f;
    bool over = ui_inside(u, bx, by, bw, bh);
    UiMotion m = ui_control_motion(u, id, over, over && u->active == id && u->down);
    Rgba bg = over ? u->th.hover : u->th.tile;
    if (over) bg.a = fminf(1.f, bg.a * (0.7f + 0.3f * m.hover));
    float shade = 1.f - 0.14f * m.press;
    bg.r *= shade; bg.g *= shade; bg.b *= shade;
    canvas_rrect(u->c, bx, by, bw, bh, bh * 0.5f, bg, u->th.sep, fmaxf(1.f, 0.7f * s));
    ui_draw_text(u->c, label, bx + 10.f * s, cy, px, FW_MEDIUM, over ? u->th.text : u->th.text2, UI_LEFT, 0.f);
    ui_draw_glyph(u->c, GL_RIGHT, right - (9.f - 1.5f * m.hover) * s, cy, (int)lroundf(10.f * s), over ? u->th.text : u->th.text3);
    return ui_hit(u, id, bx, by, bw, bh);
}

static bool footer_link(Ui *u, Popup *p, int id, float y, const wchar_t *text)
{
    float s = u->s;
    ui_separator(u, p->ox + UI_INSET_TEXT * s, p->oy + y * s, (p->w - 2.f * UI_INSET_TEXT) * s);
    return ui_text_row(u, id, p->ox + UI_INSET_ROW * s, p->oy + (y + UI_GAP_TIGHT) * s,
                       (p->w - 2.f * UI_INSET_ROW) * s, UI_ROW * s, text);
}

static void section(Ui *u, Popup *p, float *y, const wchar_t *title)
{
    ui_section(u, p->ox + UI_INSET_TEXT * u->s, p->oy + (*y + 14.f) * u->s, title);
    *y += PANEL_SECTION;
}

static void signal_bars(Canvas *c, float x, float cy, float s, int signal, Rgba col)
{
    for (int i = 0; i < 4; i++) {
        float h = (4.f + 3.f * (float)i) * s, bx = x + (float)i * 4.f * s;
        Rgba k = col;
        if (signal < 15 + i * 22) k.a *= 0.28f;
        canvas_rrect(c, bx, cy + 7.f * s - h, 2.6f * s, h, 1.f * s, k, k, 0.f);
    }
}

Rgba panel_load_color(float pct, Rgba accent)
{
    if (!app.cfg.st_colors || pct < 0.f) return accent;
    if (pct >= 85.f) return col4(1.f, 0.27f, 0.23f, 1.f);
    if (pct >= 60.f) return col4(1.f, 0.62f, 0.04f, 1.f);
    return col4(0.20f, 0.78f, 0.35f, 1.f);
}

void stats_sparkline(Canvas *c, float x, float y, float w, float h, const float *v, int n, float max, Rgba col, float s)
{
    Rgba bg = col;
    bg.a = 0.07f;
    canvas_rrect(c, x, y, w, h, 4.f * s, bg, bg, 0.f);
    if (max <= 0.f) return;
    float bw = w / (float)STAT_HISTORY, base_h = fmaxf(1.f, 1.5f * s);
    for (int i = STAT_HISTORY - n; i < STAT_HISTORY; i++) {
        float k = v[i] / max;
        if (k > 1.f) k = 1.f;
        if (k < 0.f) k = 0.f;
        float bh = k > 0.f ? fmaxf(base_h, k * (h - 2.f * s)) : base_h, bx = x + (float)i * bw;
        if (k > 0.f) {
            Rgba f = col;
            f.a = 0.30f;
            canvas_fill_rect(c, bx, y + h - 1.f * s - bh, bw + 0.5f, bh, f);
        }
        Rgba line = col;
        line.a = k > 0.f ? 0.95f : 0.28f;
        canvas_fill_rect(c, bx, y + h - 1.f * s - bh, bw + 0.5f, base_h, line);
    }
}


static void disc(Canvas *c, float cx, float cy, float r, Rgba col)
{
    canvas_rrect(c, cx - r, cy - r, 2.f * r, 2.f * r, r, col, col, 0.f);
}


void panel_weather_icon(Canvas *c, float cx, float cy, float z, int code, bool day, Rgba col)
{
    const wchar_t *g;
    bool sunny = false;
    if (code <= 1) { g = day ? GL_W_SUN : GL_W_MOON; sunny = day; }
    else if (code == 2) g = day ? GL_W_SUNCLOUD : GL_W_MOONCLOUD;
    else if (code == 45 || code == 48) g = GL_W_FOG;
    else if ((code >= 71 && code <= 77) || code == 85 || code == 86) g = GL_W_SNOW;
    else if (code >= 95) g = GL_W_STORM;
    else if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) g = GL_W_RAIN;
    else g = GL_W_CLOUD;
    Rgba tint = sunny ? col4(1.f, 0.78f, 0.16f, col.a) : col;
    ui_draw_glyph(c, g, cx, cy, (int)lroundf(z * 0.9f), tint);
}


static void time_label(int64_t ticks, wchar_t text[24])
{
    long long sec = (long long)(ticks / MEDIA_SECOND);
    if (sec >= 3600) swprintf(text, 24, L"%lld:%02lld:%02lld", sec / 3600, sec / 60 % 60, sec % 60);
    else swprintf(text, 24, L"%lld:%02lld", sec / 60, sec % 60);
}

static const wchar_t *media_source_name(const wchar_t *name)
{
    if (wcsstr(name, L"Chrome") || wcsstr(name, L"chrome")) return L"Chrome";
    if (wcsstr(name, L"MSEdge") || wcsstr(name, L"msedge")) return L"Edge";
    if (wcsstr(name, L"Firefox") || wcsstr(name, L"firefox")) return L"Firefox";
    if (wcsstr(name, L"Spotify") || wcsstr(name, L"spotify")) return L"Spotify";
    return *name ? name : L"Media player";
}

static float animate_level(Popup *p, Ui *u, float level, bool direct, float *visual, LARGE_INTEGER *stamp);

static void media_buttons(Ui *u, const MediaState *a, float center, float y)
{
    float s = u->s;
    int play = a->playing ? MEDIA_PAUSE : MEDIA_PLAY;
    if (!(a->controls & MEDIA_BIT(play))) play = MEDIA_TOGGLE;
    bool ready = a->token != 0;
    bool enabled = ready && (a->controls & MEDIA_BIT(play)) != 0;
    if (ui_plain_button(u, 60, center - 48.f*s, y, 15.f*s, GL_PREV, ready && (a->controls & MEDIA_BIT(MEDIA_PREVIOUS))))
        media_action(a->token, MEDIA_PREVIOUS, 0);
    if (ui_plain_button(u, 61, center, y, 19.f*s, a->playing ? GL_PAUSE : GL_PLAY, enabled))
        media_action(a->token, play, 0);
    if (ui_plain_button(u, 62, center + 48.f*s, y, 15.f*s, GL_NEXT, ready && (a->controls & MEDIA_BIT(MEDIA_NEXT))))
        media_action(a->token, MEDIA_NEXT, 0);
}

static void media_beat_step(Ui *u, bool playing)
{
    float peak = 0.f;
    if (playing && !audio_peak(&peak)) peak = 0.f;
    LARGE_INTEGER now, frequency;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&frequency);
    float dt = S.beat_at.QuadPart
                   ? fminf(0.05f, (float)((double)(now.QuadPart - S.beat_at.QuadPart) / (double)frequency.QuadPart))
                   : 0.f;
    S.beat_at = now;
    float target = playing ? 1.8f + 5.f*sqrtf(peak) : 0.f;
    S.beat_level += (target - S.beat_level) * fminf(1.f, dt*7.f);
    if (playing || S.beat_level > 0.05f) {
        S.beat_phase = fmodf(S.beat_phase + dt*(2.6f + 3.f*peak), 62.831853f);
        u->again = true;
    } else S.beat_level = 0.f;
}

static void draw_media_bars(Ui *u, float right, float cy)
{
    static const float rate[5] = { 2.3f, 3.1f, 2.7f, 3.5f, 2.1f };
    float s = u->s, width = 2.5f*s, step = 4.5f*s;
    for (int i = 0; i < 5; i++) {
        float beat = 0.35f + 0.65f*fabsf(sinf(S.beat_phase*rate[i] + 1.7f*(float)i));
        float h = 3.f*s + S.beat_level*2.3f*s*beat;
        float x = right - width - step*(float)(4 - i);
        canvas_rrect(u->c, x, cy - h*0.5f, width, h, width*0.5f, u->th.text2, u->th.text2, 0.f);
    }
}

static void draw_media_timeline(Popup *p, Ui *u, const MediaState *a, float left, float top,
                                float w, float extra, bool expanded, bool interactive)
{
    const int slider = 64;
    float s = u->s, hit = 14.f*s;
    float x = left+12.f*s, y = top+49.f*s+extra, width = w-24.f*s;
    float x0 = x+hit*.5f, x1 = x+width-hit*.5f, cy = y+hit*.5f;
    float label_y = top+74.f*s+extra;
    int time_px = (int)lroundf(11.f*s);
    int64_t duration = a->have_time && a->end > a->start ? a->end-a->start : 0;
    int64_t now = media_now(), age = a->updated > 0 && a->updated <= now ? now-a->updated : 0;
    int64_t elapsed = a->have_time ? media_elapsed(a->position, a->start, a->end, age, a->rate, a->playing) : 0;
    float value = duration > 0 ? clampf((float)((double)elapsed/duration), 0.f, 1.f) : 0.f;
    bool seekable = (a->controls & MEDIA_BIT(MEDIA_SEEK)) && duration > 0;
    if (interactive) {
        if (S.seek_token && S.seek_token != a->token) {
            if (u->active == slider) u->active = 0;
            S.seek_token = 0;
        }
        if (!seekable) {
            if (u->active == slider) u->active = 0;
            S.seek_token = 0;
        } else {
            if (S.seek_token) value = S.seek_preview;
            bool changed = ui_slider_input(u, slider, x, y, width, hit, &value);
            if (u->active == slider) { S.seek_token = a->token; S.seek_preview = value; }
            if (changed || S.seek_token) {
                int64_t target = media_seek(a->start, a->end, a->left, a->right, (double)value);
                if (target >= 0) {
                    elapsed = target-a->start;
                    value = (float)((double)elapsed/duration);
                    if (changed && u->active != slider) media_action(a->token, MEDIA_SEEK, target);
                }
            }
            if (u->active != slider) S.seek_token = 0;
        }
    }
    bool active = seekable && (u->active == slider || ui_inside(u, x, y, width, hit));
    float lift = ui_control_motion(u, slider, active, u->active == slider && u->down).hover;
    float track_h = (5.f + 4.f*lift)*s;
    Rgba track = u->th.text;
    track.a = u->th.dark ? .20f : .14f;
    Rgba fill = u->th.text;
    fill.a = !seekable ? .45f : .62f + .33f*lift;
    float length = fmaxf(0.f, x1-x0), at = x0+length*value;
    float start = x0 - track_h*.5f, span = length + track_h;
    canvas_rrect(u->c, start, cy-track_h*.5f, span, track_h, track_h*.5f, track, track, 0);
    if (at > x0)
        canvas_rrect(u->c, start, cy-track_h*.5f, fmaxf(track_h, at-start), track_h, track_h*.5f, fill, fill, 0);
    wchar_t cur[24] = L"—", left_time[28] = L"—";
    if (a->have_time) time_label(elapsed, cur);
    if (duration) {
        wchar_t rest[24];
        time_label(duration > elapsed ? duration - elapsed : 0, rest);
        swprintf(left_time, ARRAYSIZE(left_time), L"-%ls", rest);
    }
    ui_draw_text(u->c, cur, x, label_y, time_px, FW_NORMAL, u->th.text2, UI_LEFT, width*.5f);
    ui_draw_text(u->c, left_time, x+width, label_y, time_px, FW_NORMAL, u->th.text2, UI_RIGHT, width*.5f);
    if (expanded) {
        int interval = u->active == slider ? 0 :
                       media_timeline_interval(a->playing, a->have_time, duration, elapsed, a->rate, length);
        if (p->tick_ms != interval) { p->tick_ms = interval; p->tick_deadline = 0; }
        p->tick_rect = (RECT){(LONG)floorf(x-2.f*s), (LONG)floorf(y-2.f*s),
                              (LONG)ceilf(x+width+2.f*s), (LONG)ceilf(label_y+8.f*s)};
    }
}

static bool draw_media_tick(Popup *p, Ui *u)
{
    MediaState a;
    media_timeline_state(&a);
    if (!a.token || a.token != S.media_drawn_token) return false;
    float s = u->s;
    draw_media_timeline(p, u, &a, p->ox+12.f*s, p->oy+UI_GAP*s, (p->w-p->aside-24.f)*s, 38.f*s, true, false);
    return true;
}

static float draw_media(Popup *p, Ui *u, float y, float width)
{
    MediaState a;
    media_state(&a);
    bool expanded = S.view == PANEL_MEDIA;
    if (expanded) {
        S.media_drawn_token = a.token;
        wchar_t title[224], current[224];
        swprintf(title, ARRAYSIZE(title), L"Now Playing%ls%ls", a.title[0] ? L" · " : L"", a.title);
        GetWindowTextW(p->hwnd, current, ARRAYSIZE(current));
        if (wcscmp(title, current)) SetWindowTextW(p->hwnd, title);
    }
    float s = u->s, left = p->ox + 12.f*s, top = p->oy + y*s, w = (width - 24.f)*s;
    if (!expanded) ui_card(u, left, top, w, (a.token ? 120.f : 86.f)*s);
    float extra = expanded ? 38.f*s : 0.f, art_side = (expanded ? 72.f : 34.f)*s;
    float icon_x = left + 12.f*s, icon_y = top + 12.f*s;
    float title_x = left + 58.f*s + extra;
    if (a.have_art) {
        Image art = { MEDIA_ART_SIDE, MEDIA_ART_SIDE, a.artwork };
        canvas_image(u->c, &art, icon_x, icon_y, art_side, 1.f, 1.f);
    } else {
        float center = art_side*0.5f;
        canvas_rrect(u->c, icon_x, icon_y, art_side, art_side, UI_RADIUS_CONTROL*s, u->th.tile_on, u->th.sep, 0.7f*s);
        ui_draw_glyph(u->c, GL_MUSIC_NOTE, icon_x + center, icon_y + center,
                      (int)lroundf((expanded ? 29.f : 18.f)*s), u->th.text2);
    }
    float buttons_x = left + w*0.5f, buttons_y = top + (expanded ? 99.f : 94.f)*s + extra;
    float title_y = top + 21.f*s + extra*.38f, label_y = top + 39.f*s + extra*.49f;
    float text_width = w - 70.f*s - extra;
    int time_px = (int)lroundf(11.f*s), normal = (int)lroundf((expanded ? 17.f : 13.f)*s);
    if (!a.token) {
        if (expanded) { p->tick_ms = 0; p->tick_deadline = 0; SetRectEmpty(&p->tick_rect); }
        const wchar_t *msg = !a.ready ? L"Finding media…" : a.connected ? L"No media shared with Windows" : L"Media controls unavailable";
        ui_draw_text(u->c, L"Now Playing", title_x, title_y, normal, FW_SEMIBOLD, u->th.text, UI_LEFT, text_width);
        ui_draw_text(u->c, msg, title_x, label_y, time_px, FW_NORMAL, u->th.text2, UI_LEFT, text_width);
        media_buttons(u, &a, buttons_x, expanded ? buttons_y : top + 65.f*s);
        return y + 86.f + UI_GAP;
    }
    const wchar_t *source = media_source_name(a.source);
    wchar_t label[220];
    if (a.rejected) wcscpy(label, L"The player did not accept the command");
    else if (a.artist[0]) swprintf(label, ARRAYSIZE(label), L"%ls  ·  %ls", source, a.artist);
    else swprintf(label, ARRAYSIZE(label), L"%ls", source);
    ui_draw_text(u->c, a.title[0] ? a.title : L"Untitled media", title_x, title_y, normal, FW_SEMIBOLD,
                 u->th.text, UI_LEFT, text_width - (a.count > 1 ? 29.f*s : 0.f) - (expanded ? 26.f*s : 0.f));
    ui_draw_text(u->c, label, title_x, label_y, time_px, FW_NORMAL, u->th.text2, UI_LEFT, text_width);
    if (a.count > 1 && ui_round_button(u, 63, left + w - 22.f*s, top + 17.f*s, 12.f*s, GL_UPDOWN, false, true))
        media_action(a.token, MEDIA_SOURCE, 0);

    if (expanded) {
        media_beat_step(u, a.playing && popup_anim_seconds() > 0.f);
        draw_media_bars(u, left + w - (a.count > 1 ? 40.f : 12.f)*s, title_y);
    }
    draw_media_timeline(p, u, &a, left, top, w, extra, expanded, true);

    media_buttons(u, &a, buttons_x, buttons_y);
    return y + 120.f + UI_GAP;
}

static bool panel_heading(Ui *u, int id, float x, float cy, float w, const wchar_t *title, const wchar_t *detail)
{
    float s = u->s;
    int px = (int)lroundf(12.5f * s), detail_px = (int)lroundf(11.f * s);
    bool inside = ui_inside(u, x, cy - 12.f * s, w, 24.f * s);
    bool hit = ui_hit(u, id, x, cy - 12.f * s, w, 24.f * s);
    float after = x + ui_text_w(title, px, FW_SEMIBOLD) + 8.f * s;
    float room = x + w - after - 16.f * s;
    ui_draw_text(u->c, title, x, cy, px, FW_SEMIBOLD, u->th.text, UI_LEFT, 0.f);
    ui_draw_text(u->c, detail, after, cy, detail_px, FW_NORMAL, u->th.text2, UI_LEFT, room);
    ui_draw_glyph(u->c, GL_RIGHT, after + fminf(room, ui_text_w(detail, detail_px, FW_NORMAL)) + 8.f * s, cy,
                  (int)lroundf(9.f * s), inside ? u->th.text : u->th.text3);
    return hit;
}

static bool draw_quick_sound(Popup *p, Ui *u, float y, float W)
{
    float s = u->s, ox = p->ox, oy = p->oy;
#define PX(v) (ox + (v) * s)
#define PY(v) (oy + (v) * s)
    ui_card(u, PX(12), PY(y), (W - 24.f) * s, (S.have_audio ? 66.f : 36.f) * s);
    const wchar_t *output = S.have_audio ? L"" : L"No sound output";
    for (int i = 0; i < S.nouts; i++)
        if (S.outs[i].is_default) output = S.outs[i].name;
    if (panel_heading(u, 50, PX(UI_INSET_CARD + UI_PAD_CARD), PY(y + 18), (W - 80.f) * s, L"Sound", output)) {
        S.sound_parent = S.view;
        go(PANEL_SOUND);
        return true;
    }
    if (S.have_audio) {
        if (ui_round_button(u, 51, PX(W - UI_INSET_CARD - UI_PAD_CARD - 11.f), PY(y + 18), 11.f * s, S.mute ? GL_MUTE : GL_VOLUME, S.mute, true)) {
            S.mute = !S.mute;
            audio_set_mute(S.mute);
        }
        float v = S.mute ? 0.f : S.vol;
        float sx = PX(52.f), sw = (W - 116.f)*s, sh = 22.f*s;
        if (ui_slider_input(u, 52, sx, PY(y + 32), sw, sh, &v)) {
            S.vol = v;
            S.mute = false;
            audio_set_volume(v);
        }
        float shown = animate_level(p, u, v, u->active == 52, &S.sound_visual, &S.sound_at);
        ui_slider_draw(u, sx, PY(y + 32), sw, sh, NULL, shown);
        panel_volume_icon(u->c, PX(34.f), PY(y + 43.f), s, shown, u->th.text);
        draw_level_percent(u, PX(W - 24.f), PY(y + 43.f), v);
    }
#undef PX
#undef PY
    return false;
}

typedef struct WindowsControl {
    const wchar_t *label, *glyph, *uri;
    WORD modifier, key;
    int panel;
} WindowsControl;

static const WindowsControl windows_controls[] = {
    {L"Accessibility", GL_ACCESSIBILITY, L"ms-settings:easeofaccess-display", 0, 0, -1},
    {L"Power", GL_POWER_PLUG, NULL, 0, 0, PANEL_BATTERY},
    {L"Live captions", GL_CAPTIONS, NULL, VK_CONTROL, 'L', -1},
    {L"Night light", GL_BRIGHTNESS, L"ms-settings:nightlight", 0, 0, -1},
    {L"Nearby sharing", GL_NEARBY, L"ms-settings:nearbysharing", 0, 0, -1},
    {L"Wired display", GL_MONITOR, NULL, 0, 'P', -1},
    {L"Cast", GL_CAST, NULL, 0, 'K', -1},
    {L"Clipboard", GL_CLIPBOARD, NULL, 0, 'V', -1},
    {L"Do not disturb", GL_QUIET, L"ms-settings:notifications", 0, 0, -1},
    {L"Windows Settings", GL_SETTINGS, L"ms-settings:", 0, 0, -1}
};

static void choose_windows_control(Popup *p, int index)
{
    int panel = windows_controls[index].panel;
    if (panel == PANEL_BATTERY) {
        S.power_parent = S.view;
        trace("control center: power opened from Windows controls");
        go(panel);
    } else {
        p->result = index + 1;
        p->done = true;
    }
}

static void draw_windows_controls(Popup *p, Ui *u)
{
    float s = u->s, ox = p->ox, oy = p->oy;
    const float width = 320.f, gap = UI_GAP, inset = UI_INSET_CARD, tile_h = 64.f;
    p->w = width;
    p->h = 308.f;
    if (header(u, p, L"Windows Controls", 0, false, NULL)) {
        go(PANEL_CONTROL);
        return;
    }
    float tw = (width - inset*2.f - gap*2.f) / 3.f;
    for (int i = 0; i < (int)ARRAYSIZE(windows_controls) - 1; i++) {
        const WindowsControl *q = &windows_controls[i];
        float x = ox + (inset + (i % 3)*(tw+gap))*s;
        float y = oy + (PANEL_TOP + (i / 3)*(tile_h+gap))*s;
        float w = tw*s, h = tile_h*s, cx = x + w*.5f;
        bool inside = ui_inside(u, x, y, w, h);
        int id = 4600+i;
        if (inside) u->hot = id;
        if (inside && u->pressed && !u->consumed) { u->active = id; u->consumed = true; }
        bool pressed = inside && u->active == id && u->down;
        if (u->active == id && u->released) {
            u->active = 0;
            if (inside) {
                choose_windows_control(p, i);
                return;
            }
        }
        UiMotion m = ui_control_motion(u, id, inside, pressed);
        Rgba bg = u->th.tile;
        bg.a = fminf(1.f, bg.a + .18f*m.hover + .14f*m.press);
        canvas_rrect(u->c, x, y, w, h, UI_RADIUS_CARD*s, bg, u->th.sep, .65f*s);
        ui_draw_glyph(u->c, q->glyph, cx, y+22.f*s, (int)lroundf((19.f-m.press)*s), u->th.accent);
        ui_draw_text(u->c, q->label, cx, y+47.f*s, (int)lroundf(11.f*s), FW_SEMIBOLD,
                     u->th.text, UI_CENTER, w-8.f*s);
        if (q->panel == PANEL_BATTERY)
            trace("control center: windows power %d %d", p->x+(int)lroundf(cx), p->y+(int)lroundf(y+h*.5f));
    }
    const int settings = (int)ARRAYSIZE(windows_controls) - 1;
    if (ui_row(u, 4610, ox+UI_INSET_ROW*s, oy+272.f*s, (width-2.f*UI_INSET_ROW)*s, UI_ROW*s,
               windows_controls[settings].glyph, windows_controls[settings].label, NULL, false, true, false))
        choose_windows_control(p, settings);
}

enum { TILE_ETHERNET, TILE_WIFI, TILE_BLUETOOTH, TILE_DARK, TILE_WARM, TILE_AWAKE, TILE_MIC, TILE_AIRPLANE, TILE_FOCUS, TILE_COUNT };

static bool awake, airplane, restore_wifi, restore_bt;

static void set_airplane(bool on, int wifi, int bt)
{
    airplane = on;
    if (on) {
        restore_wifi = wifi == 1;
        restore_bt = bt == 1;
    }
    if (restore_wifi) radio_set(RADIO_WIFI, !on);
    if (restore_bt) radio_set(RADIO_BLUETOOTH, !on);
}

static void toggle_control(int kind, bool on, int wifi, int bt)
{
    switch (kind) {
    case TILE_WIFI:      radio_set(RADIO_WIFI, on); break;
    case TILE_BLUETOOTH: radio_set(RADIO_BLUETOOTH, on); break;
    case TILE_DARK:      dark_mode_set(on); S.dark = on; break;
    case TILE_WARM:      night_shift_set(on ? S.warm : 0.f); break;
    case TILE_AWAKE:
        awake = on;
        SetThreadExecutionState(on ? ES_CONTINUOUS | ES_SYSTEM_REQUIRED | ES_DISPLAY_REQUIRED : ES_CONTINUOUS);
        break;
    case TILE_MIC:       S.mic_mute = !on; audio_mic_set_mute(!on); break;
    case TILE_FOCUS:     notice_focus_set(on ? -1 : 0); break;
    case TILE_AIRPLANE:  set_airplane(on, wifi, bt); break;
    }
}

static int control_conn_row(Ui *u, int id, float x, float y, float w, float h,
                            const wchar_t *glyph, const wchar_t *title, const wchar_t *status,
                            Rgba tint, bool on, bool enabled, bool detail)
{
    float s = u->s, ir = 14.f * s, icx = x + 10.f * s + ir, icy = y + h * 0.5f;
    float badge_right = icx + ir + 4.f * s;
    bool over = enabled && ui_inside(u, x, y, w, h);
    bool over_badge = over && ui_inside(u, x, y, badge_right - x, h);
    bool over_detail = over && detail && !over_badge;
    UiMotion mb = ui_control_motion(u, id, over_badge, over_badge && u->active == id && u->down);
    UiMotion md = ui_control_motion(u, id + 5000, over_detail, over_detail && u->active == id + 5000 && u->down);
    float lit = ui_state_motion(u, id + 6000, on);
    if (detail && (md.hover > 0.01f || md.press > 0.01f)) {
        Rgba hov = u->th.hover;
        hov.a *= fminf(1.f, 0.85f * md.hover + 0.45f * md.press);
        canvas_rrect(u->c, badge_right, y + 3.f * s, x + w - badge_right - 3.f * s, h - 6.f * s, 9.f * s, hov, hov, 0.f);
    }
    Rgba badge = lerp_rgba(u->th.tile_on, tint, lit);
    badge.a = fminf(1.f, badge.a + (1.f - lit) * 0.14f * mb.hover);
    Rgba rim = lerp_rgba(u->th.sep, tint, fmaxf(lit, mb.hover * 0.55f));
    float shade = 1.f - 0.14f * mb.press;
    badge.r *= shade; badge.g *= shade; badge.b *= shade;
    if (!enabled) badge.a *= 0.45f;
    canvas_rrect(u->c, icx - ir, icy - ir, 2.f * ir, 2.f * ir, ir, badge, rim, lit < 0.99f ? fmaxf(1.f, 0.7f * s) : 0.f);
    Rgba ink = enabled ? lerp_rgba(u->th.text, col4(1.f, 1.f, 1.f, 1.f), lit) : u->th.text3;
    ui_draw_glyph(u->c, glyph, icx, icy, (int)lroundf(13.5f * s), ink);
    float tx = icx + ir + 9.f * s, tw = x + w - tx - (detail ? 22.f * s : 8.f * s);
    ui_draw_text(u->c, title, tx, icy - 6.5f * s, (int)lroundf(12.5f * s), FW_SEMIBOLD,
                 enabled ? u->th.text : u->th.text3, UI_LEFT, tw);
    ui_draw_text(u->c, status, tx, icy + 7.5f * s, (int)lroundf(10.5f * s), FW_NORMAL,
                 enabled ? u->th.text2 : u->th.text3, UI_LEFT, tw);
    if (detail)
        ui_draw_glyph(u->c, GL_RIGHT, x + w - 12.f * s, icy, (int)lroundf(10.5f * s),
                      over_detail ? u->th.text : u->th.text2);
    if (enabled && ui_hit(u, id, x, y, badge_right - x, h)) return 1;
    if (detail && enabled && ui_hit(u, id + 5000, badge_right, y, x + w - badge_right, h)) return 2;
    return 0;
}

static bool control_mini_tile(Ui *u, int id, float x, float y, float w, float h,
                              const wchar_t *glyph, const wchar_t *label, Rgba tint, bool on, bool enabled)
{
    float s = u->s, cx = x + w * 0.5f;
    bool over = enabled && ui_inside(u, x, y, w, h);
    UiMotion m = ui_control_motion(u, id, over, over && u->active == id && u->down);
    float lit = ui_state_motion(u, id + 6000, on);
    Rgba active_bg = { tint.r, tint.g, tint.b, u->th.dark ? 0.22f : 0.16f };
    Rgba bg = lerp_rgba(u->th.tile, active_bg, lit);
    bg.a = fminf(1.f, bg.a + 0.08f * m.hover);
    float shade = 1.f - 0.12f * m.press;
    bg.r *= shade; bg.g *= shade; bg.b *= shade;
    if (!enabled) bg.a *= 0.45f;
    Rgba rim = lerp_rgba(u->th.sep, (Rgba){ tint.r, tint.g, tint.b, 0.45f }, fmaxf(lit, m.hover * 0.45f));
    canvas_rrect(u->c, x, y, w, h, UI_RADIUS_CARD * s, bg, rim, fmaxf(1.f, 0.75f * s));
    float br = 12.f * s, bcy = y + h * 0.36f;
    Rgba bfill = lerp_rgba(u->th.tile_on, tint, lit);
    if (!enabled) bfill.a *= 0.45f;
    canvas_rrect(u->c, cx - br, bcy - br, 2.f * br, 2.f * br, br, bfill, bfill, 0.f);
    Rgba ink = enabled ? lerp_rgba(u->th.text, col4(1.f, 1.f, 1.f, 1.f), lit) : u->th.text3;
    ui_draw_glyph(u->c, glyph, cx, bcy, (int)lroundf(13.f * s), ink);
    ui_draw_text(u->c, label, cx, y + h * 0.78f, (int)lroundf(10.5f * s),
                 on ? FW_SEMIBOLD : FW_MEDIUM, enabled ? u->th.text : u->th.text3, UI_CENTER, w - 8.f * s);
    return enabled && ui_hit(u, id, x, y, w, h);
}

static bool control_pill_button(Ui *u, int id, float x, float y, float w, float h,
                                const wchar_t *glyph, const wchar_t *label, Rgba tint, bool on, bool enabled)
{
    float s = u->s, cx = x + w * 0.5f, cy = y + h * 0.5f;
    bool over = enabled && ui_inside(u, x, y, w, h);
    UiMotion m = ui_control_motion(u, id, over, over && u->active == id && u->down);
    float lit = ui_state_motion(u, id + 6000, on);
    Rgba active_bg = { tint.r, tint.g, tint.b, u->th.dark ? 0.22f : 0.16f };
    Rgba bg = lerp_rgba(u->th.tile, active_bg, lit);
    bg.a = fminf(1.f, bg.a + 0.08f * m.hover);
    float shade = 1.f - 0.12f * m.press;
    bg.r *= shade; bg.g *= shade; bg.b *= shade;
    if (!enabled) bg.a *= 0.45f;
    Rgba rim = lerp_rgba(u->th.sep, (Rgba){ tint.r, tint.g, tint.b, 0.45f }, fmaxf(lit, m.hover * 0.45f));
    canvas_rrect(u->c, x, y, w, h, h * 0.5f, bg, rim, fmaxf(1.f, 0.75f * s));
    Rgba ink = enabled ? lerp_rgba(u->th.text2, tint, lit) : u->th.text3;
    int px = (int)lroundf(11.f * s);
    float tw = ui_text_w(label, px, on ? FW_SEMIBOLD : FW_MEDIUM);
    float span = 14.f * s + 5.f * s + tw;
    float sx = cx - span * 0.5f;
    ui_draw_glyph(u->c, glyph, sx + 7.f * s, cy, (int)lroundf(12.5f * s), ink);
    ui_draw_text(u->c, label, sx + 19.f * s, cy, px, on ? FW_SEMIBOLD : FW_MEDIUM,
                 enabled ? u->th.text : u->th.text3, UI_LEFT, w - 24.f * s);
    return enabled && ui_hit(u, id, x, y, w, h);
}

static bool draw_control_tiles(Popup *p, Ui *u, float *y, float W)
{
    const float inset = UI_INSET_CARD, gap = 10.f;
    float s = u->s, ox = p->ox, oy = p->oy;
    int wifi = radio_state(RADIO_WIFI), bt = radio_state(RADIO_BLUETOOTH), connected = 0;
    bool wifi_on = wifi == 1 || (wifi < 0 && S.wifi_on_now);
    bool wireless = S.net.kind == NET_WIFI && S.cur_ssid[0];
    if (wifi == 1 || bt == 1) airplane = false;
    for (int i = 0; i < S.nbt; i++) connected += S.bts[i].connected;
    wchar_t devices[32];
    swprintf(devices, ARRAYSIZE(devices), connected == 1 ? L"%d device" : L"%d devices", connected);
#define ON_OFF(on) ((on) ? L"On" : L"Off")
    bool has_wifi = S.wifi_ok || wifi >= 0;
    bool has_eth = S.net.has_ethernet || !has_wifi;
    float col_w = (W - inset * 2.f - gap) * 0.5f;
    float lx = ox + inset * s, rx = ox + (inset + col_w + gap) * s, top = oy + *y * s;

    int left_rows = 2 + (has_eth ? 1 : 0);
    float conn_h = left_rows == 3 ? 144.f : 124.f;
    float row_h = (conn_h - 8.f) / (float)left_rows;
    ui_card(u, lx, top, col_w * s, conn_h * s);
    float ry = top + 4.f * s;
    const Rgba tint_focus = col4(0.51f, 0.44f, 0.96f, 1.f);
    const Rgba tint_dark  = col4(0.42f, 0.50f, 0.90f, 1.f);
    const Rgba tint_night = col4(0.96f, 0.65f, 0.16f, 1.f);
    const Rgba tint_awake = col4(0.18f, 0.72f, 0.65f, 1.f);
    const Rgba tint_mic   = col4(0.20f, 0.76f, 0.45f, 1.f);
    const Rgba tint_air   = col4(0.98f, 0.56f, 0.14f, 1.f);

    if (has_wifi) {
        const wchar_t *st = !wifi_on ? L"Off" : wireless && !S.net.online ? net_status_text(&S.net) :
                            S.cur_ssid[0] ? S.cur_ssid : L"Not connected";
        int hit = control_conn_row(u, 30 + TILE_WIFI, lx, ry, col_w * s, row_h * s,
                                   wifi_on ? GL_WIFI : GL_WIFI_OFF, L"Wi-Fi", st, u->th.accent, wifi_on, wifi >= 0, true);
        if (hit == 2) { go(PANEL_WIFI); return true; }
        if (hit == 1) toggle_control(TILE_WIFI, !wifi_on, wifi, bt);
        ry += row_h * s;
    }
    if (has_wifi) {
        ui_separator(u, lx + 44.f * s, ry, (col_w - 54.f) * s);
    }
    {
        int hit = control_conn_row(u, 30 + TILE_BLUETOOTH, lx, ry, col_w * s, row_h * s,
                                   GL_BLUETOOTH, L"Bluetooth", bt == 1 && connected ? devices : ON_OFF(bt == 1),
                                   u->th.accent, bt == 1, bt >= 0, true);
        if (hit == 2) { go(PANEL_BLUETOOTH); return true; }
        if (hit == 1) toggle_control(TILE_BLUETOOTH, bt != 1, wifi, bt);
        ry += row_h * s;
    }
    if (has_eth) {
        ui_separator(u, lx + 44.f * s, ry, (col_w - 54.f) * s);
        const wchar_t *eth_title = S.net.vpn && S.net.vpn_name[0] ? S.net.vpn_name : L"Ethernet";
        const wchar_t *st = S.net.vpn ? (S.net.country_name[0] ? S.net.country_name : L"VPN") :
                            S.net.kind == NET_ETHERNET ? net_status_text(&S.net) : L"Unplugged";
        int hit = control_conn_row(u, 30 + TILE_ETHERNET, lx, ry, col_w * s, row_h * s,
                                   S.net.vpn ? GL_SHIELD :
                                   S.net.online && S.net.kind == NET_ETHERNET ? GL_ETHERNET : GL_NET_OFF,
                                   eth_title, st, S.net.vpn ? tint_mic : u->th.accent,
                                   S.net.vpn || (S.net.kind == NET_ETHERNET && S.net.online), true, true);
        if (hit) { go(PANEL_WIFI); return true; }
    }

    float focus_h = (conn_h - gap) * 0.48f, mini_h = conn_h - focus_h - gap;
    ui_card(u, rx, top, col_w * s, focus_h * s);
    {
        int left_sec = notice_focus_remaining_seconds();
        wchar_t fstat[24];
        if (left_sec > 0) swprintf(fstat, ARRAYSIZE(fstat), L"%02d:%02d left", left_sec / 60, left_sec % 60);
        else wcscpy(fstat, notice_focus_active() ? L"Active" : L"Presets");
        int hit = control_conn_row(u, 30 + TILE_FOCUS, rx, top, col_w * s, focus_h * s,
                                   notice_focus_active() ? GL_QUIET : GL_MOON, L"Focus", fstat,
                                   tint_focus, notice_focus_active(), true, true);
        if (hit == 2) { go(PANEL_FOCUS); return true; }
        if (hit == 1) toggle_control(TILE_FOCUS, !notice_focus_active(), wifi, bt);
    }

    float mini_w = (col_w - gap) * 0.5f, my = top + (focus_h + gap) * s;
    if (control_mini_tile(u, 30 + TILE_DARK, rx, my, mini_w * s, mini_h * s,
                          GL_APPEARANCE, L"Dark", tint_dark, S.dark, true))
        toggle_control(TILE_DARK, !S.dark, wifi, bt);
    if (control_mini_tile(u, 30 + TILE_WARM, rx + (mini_w + gap) * s, my, mini_w * s, mini_h * s,
                          GL_MOON, L"Night", tint_night, night_shift() > 0.f, true))
        toggle_control(TILE_WARM, !(night_shift() > 0.f), wifi, bt);

    *y += conn_h + gap;
    float pill_h = 36.f, pill_w = (W - inset * 2.f - gap * 2.f) / 3.f, py = oy + *y * s;
    if (control_pill_button(u, 30 + TILE_AWAKE, lx, py, pill_w * s, pill_h * s,
                            GL_AWAKE, L"Awake", tint_awake, awake, true))
        toggle_control(TILE_AWAKE, !awake, wifi, bt);
    if (control_pill_button(u, 30 + TILE_MIC, lx + (pill_w + gap) * s, py, pill_w * s, pill_h * s,
                            S.mic_mute ? GL_MIC_OFF : GL_MIC, S.mic_mute ? L"Muted" : L"Mic", tint_mic, !S.mic_mute, S.have_mic))
        toggle_control(TILE_MIC, S.mic_mute, wifi, bt);
    if (control_pill_button(u, 30 + TILE_AIRPLANE, lx + (pill_w + gap) * 2.f * s, py, pill_w * s, pill_h * s,
                            GL_AIRPLANE, L"Airplane", tint_air, airplane, wifi >= 0 || bt >= 0))
        toggle_control(TILE_AIRPLANE, !airplane, wifi, bt);
    *y += pill_h + gap;
#undef ON_OFF
    return false;
}

static void draw_display_controls(Popup *p, Ui *u, float *y, float W)
{
    float s = u->s, ox = p->ox, oy = p->oy;
#define PX(v) (ox + (v) * s)
#define PY(v) (oy + (v) * s)
    bool warm = night_shift() > 0.f;
    float height = 36.f + (S.have_bright ? 30.f : 0.f) + (float)S.ndisplays * 46.f + (warm ? 30.f : 0.f);
    ui_card(u, PX(12), PY(*y), (W - 24.f) * s, height * s);
    ui_draw_text(u->c, L"Appearance", PX(UI_INSET_CARD + UI_PAD_CARD), PY(*y + 18.f), (int)lroundf(12.5f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, 0.f);
    static const wchar_t *const themes[] = { L"Auto", L"Light", L"Dark" };
    float track_x = 112.f, track_w = W - 136.f, segment = track_w / 3.f;
    canvas_rrect(u->c, PX(track_x), PY(*y + 5.f), track_w * s, 26.f * s, 13.f * s, u->th.track, u->th.track, 0.f);
    for (int i = 0; i < (int)ARRAYSIZE(themes); i++) {
        float cx = PX(track_x + (i + 0.5f) * segment);
        if (app.cfg.theme == i)
            canvas_rrect(u->c, cx - (segment * .5f - 2.f) * s, PY(*y + 7.f), (segment - 4.f) * s, 22.f * s,
                         11.f * s, u->th.tile_on, u->th.sep, fmaxf(1.f, 0.7f * s));
        if (ui_link(u, 410 + i, cx, PY(*y + 18.f), themes[i], (int)lroundf(11.5f * s), UI_CENTER) && app.cfg.theme != i) {
            Config next = app.cfg;
            next.theme = i;
            app_set_config(&next);
            settings_sync();
            u->again = true;
        }
    }
    float sy = *y + 34.f, sx = PX(52.f), sw = (W - 116.f) * s, sh = 22.f * s;
    if (S.have_bright) {
        if (ui_slider_input(u, 40, sx, PY(sy), sw, sh, &S.bright)) display_set_brightness(S.bright);
        float shown = animate_level(p, u, S.bright, u->active == 40, &S.brightness_visual, &S.brightness_at);
        ui_slider_draw(u, sx, PY(sy), sw, sh, NULL, shown);
        Rgba sun = u->th.text;
        sun.a *= 0.45f + shown * 0.55f;
        ui_draw_glyph(u->c, GL_BRIGHTNESS, PX(34.f), PY(sy + 11.f), (int)lroundf((14.f + shown * 5.f) * s), sun);
        draw_level_percent(u, PX(W - 24.f), PY(sy + 11.f), S.bright);
        sy += 30.f;
    }
    for (int i = 0; i < S.ndisplays; i++) {
        DisplayLevel *display = &S.displays[i];
        ui_draw_text(u->c, display->name, PX(UI_INSET_CARD + UI_PAD_CARD), PY(sy + 8.f), (int)lroundf(11.f * s), FW_NORMAL, u->th.text2,
                     UI_LEFT, (W - 48.f) * s);
        sy += 16.f;
        ui_draw_glyph(u->c, GL_MONITOR, PX(34.f), PY(sy + 11.f), (int)lroundf(15.f * s), u->th.text);
        if (ui_slider(u, 440 + i, sx, PY(sy), sw, sh, NULL, &display->level)) display_set_level(i, display->level);
        draw_level_percent(u, PX(W - 24.f), PY(sy + 11.f), display->level);
        sy += 30.f;
    }
    if (warm) {
        ui_draw_glyph(u->c, GL_MOON, PX(34.f), PY(sy + 11.f), (int)lroundf(15.f * s), u->th.text);
        if (ui_slider(u, 41, sx, PY(sy), sw, sh, NULL, &S.warm)) {
            S.warm = fmaxf(S.warm, 0.05f);
            night_shift_set(S.warm);
        }
        draw_level_percent(u, PX(W - 24.f), PY(sy + 11.f), S.warm);
    }
    *y += height + UI_GAP;
#undef PX
#undef PY
}

static int minutes_until_tomorrow(void)
{
    SYSTEMTIME st;
    GetLocalTime(&st);
    int mins = (24 - st.wHour) * 60 - st.wMinute + 480;
    return mins > 1440 ? mins - 1440 : mins;
}

static void draw_focus_panel(Popup *p, Ui *u)
{
    const float W = 300.f;
    float s = u->s, x = p->ox + UI_INSET_TEXT * s, w = (W - 2.f * UI_INSET_TEXT) * s;
    bool on = notice_focus_active(), flip = false;
    if (header(u, p, L"Focus", 520, on, &flip)) { go(PANEL_CONTROL); return; }
    if (flip) notice_focus_set(on ? 0 : -1);
    float y = PANEL_TOP + 4.f;
    int left = notice_focus_remaining_seconds();
    if (left > 0) {
        wchar_t status[48];
        swprintf(status, ARRAYSIZE(status), L"Remaining  %02d:%02d", left / 60, left % 60);
        ui_draw_text(u->c, status, x, p->oy + (y + 10.f) * s, (int)lroundf(12.f * s), FW_SEMIBOLD,
                     u->th.accent, UI_LEFT, w);
        y += 24.f;
    }
    static const struct { const wchar_t *label; int minutes; } items[] = {
        { L"Pomodoro  (25 min)", 25 },
        { L"Short Break  (5 min)", 5 },
        { L"Long Break  (15 min)", 15 },
        { L"For 1 hour", 60 },
        { L"For 2 hours", 120 },
        { L"Until tomorrow morning", -2 },
        { L"Until turned off", -1 },
    };
    for (int i = 0; i < (int)ARRAYSIZE(items); i++) {
        if (ui_row(u, 521 + i, x, p->oy + y * s, w, UI_ROW * s, GL_MOON_FILL, items[i].label, NULL, false, true, false)) {
            notice_focus_set(items[i].minutes == -2 ? minutes_until_tomorrow() : items[i].minutes);
            p->done = true;
            return;
        }
        y += UI_ROW;
    }
    if (on) {
        ui_separator(u, x, p->oy + (y + 4.f) * s, w);
        y += 8.f;
        if (ui_row(u, 540, x, p->oy + y * s, w, UI_ROW * s, GL_CLOSE, L"Turn Off Focus", NULL, false, true, false)) {
            notice_focus_set(0);
            p->done = true;
            return;
        }
        y += UI_ROW;
    }
    p->w = W;
    p->h = y + UI_INSET_CARD;
}

static void draw_control(Popup *p, Ui *u)
{
    const float W = 340.f;
    float s = u->s, y = UI_INSET_CARD;
    if (draw_control_tiles(p, u, &y, W)) return;
    draw_display_controls(p, u, &y, W);
    if (draw_quick_sound(p, u, y, W)) return;
    y += (S.have_audio ? 66.f : 36.f) + UI_GAP;

    MediaState media;
    media_state(&media);
    if (media.token) y = draw_media(p, u, y, W);

    enum { ACT_SCREENSHOT, ACT_LOCK, ACT_POWER, ACT_WINDOWS };
    const struct { const wchar_t *glyph, *label; } actions[] = {
        { GL_CAMERA, L"Capture" }, { GL_LOCK, L"Lock" }, { GL_POWER_PLUG, S.bat.ups ? L"UPS" : L"Power" },
        { GL_APPS, L"Windows" }, { GL_SETTINGS, L"Settings" } };
    float bar_h = 62.f;
    ui_card(u, p->ox + UI_INSET_CARD * s, p->oy + y * s, (W - UI_INSET_CARD * 2.f) * s, bar_h * s);
    float column = (W - UI_INSET_CARD * 2.f - 8.f) / (float)ARRAYSIZE(actions);
    for (int i = 0; i < (int)ARRAYSIZE(actions); i++) {
        float cx = p->ox + (UI_INSET_CARD + 4.f + column * ((float)i + 0.5f)) * s, cy = p->oy + (y + 23.f) * s;
        if (i == ACT_WINDOWS)
            trace("control center: windows tab %d %d", p->x + (int)lroundf(cx), p->y + (int)lroundf(cy));
        bool hit = ui_round_button(u, 70 + i, cx, cy, 16.f * s, actions[i].glyph, false, true);
        ui_draw_text(u->c, actions[i].label, cx, p->oy + (y + 49.f) * s, (int)lroundf(10.5f * s), FW_NORMAL,
                     u->th.text2, UI_CENTER, 0.f);
        if (!hit) continue;
        if (i == ACT_POWER) { S.power_parent = PANEL_CONTROL; go(PANEL_BATTERY); return; }
        if (i == ACT_WINDOWS) { go(PANEL_WINDOWS); return; }
        p->done = true;
        if (i == ACT_SCREENSHOT) { popup_cancel_all(); tools_screenshot(false); }
        else if (i == ACT_LOCK) LockWorkStation();
        else app_open_settings();
        return;
    }
    p->w = W;
    p->h = y + bar_h + UI_INSET_CARD;
}


static void draw_wifi(Popup *p, Ui *u)
{
    float s = u->s, W = 340.f, ox = p->ox, oy = p->oy;
    p->w = W;
    int st = radio_state(RADIO_WIFI);
    bool on = st == 1 || (st < 0 && S.wifi_on_now);
    bool flip = false;
    bool wired = S.net.has_ethernet || S.net.adapter_count > 0 || S.net.vpn;
    float y = PANEL_TOP;
    if (wired) {
        if (header(u, p, L"Network", 0, false, NULL)) { go(PANEL_CONTROL); return; }
        if (S.net.public_ip[0]) {
            float ch = 44.f;
            ui_card(u, ox + UI_INSET_CARD * s, oy + y * s, (W - 2.f * UI_INSET_CARD) * s, ch * s);
            float cy = oy + (y + ch * 0.5f) * s;
            float left = ox + (UI_INSET_CARD + UI_PAD_CARD) * s, right = ox + (W - UI_INSET_CARD - UI_PAD_CARD) * s;
            if (S.net.country[0]) {
                flag_draw(u->c, S.net.country, left, cy - 8.f * s, 24.f * s, 16.f * s, u->th.text);
                left += 32.f * s;
            }
            const wchar_t *cname = S.net.country_name[0] ? S.net.country_name : (S.net.vpn ? L"VPN" : L"Internet");
            ui_draw_text(u->c, cname, left, cy - 6.5f * s, (int)lroundf(12.5f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, 128.f * s);
            ui_draw_text(u->c, S.net.vpn ? L"Protected \x00B7 VPN" : L"Public IP", left, cy + 7.5f * s,
                         (int)lroundf(10.5f * s), FW_NORMAL, u->th.text2, UI_LEFT, 128.f * s);
            ui_draw_text(u->c, S.net.public_ip, right, cy, (int)lroundf(12.f * s), FW_SEMIBOLD, u->th.text, UI_RIGHT, 120.f * s);
            y += ch + UI_GAP;
        }
        if (S.net.adapter_count > 0) {
            section(u, p, &y, L"Adapters");
            float card_h = (float)S.net.adapter_count * 42.f;
            ui_card(u, ox + UI_INSET_CARD * s, oy + y * s, (W - 2.f * UI_INSET_CARD) * s, card_h * s);
            for (int i = 0; i < S.net.adapter_count; i++) {
                const NetAdapter *ad = &S.net.adapters[i];
                float ry = oy + (y + (float)i * 42.f) * s, icy = ry + 21.f * s;
                float rx = ox + (UI_INSET_CARD + UI_PAD_CARD) * s;
                float right = ox + (W - UI_INSET_CARD - UI_PAD_CARD) * s;
                if (i) ui_separator(u, rx + 32.f * s, ry, right - rx - 32.f * s);
                disc(u->c, rx + 12.f * s, icy, 12.f * s, ad->active ? u->th.accent : u->th.tile_on);
                ui_draw_glyph(u->c, ad->vpn ? GL_SHIELD : GL_ETHERNET, rx + 12.f * s, icy, (int)lroundf(13.f * s),
                              ad->active ? u->th.on_accent : u->th.text2);
                ui_draw_text(u->c, ad->name, rx + 32.f * s, icy - 6.5f * s, (int)lroundf(12.f * s),
                             ad->active ? FW_SEMIBOLD : FW_MEDIUM, u->th.text, UI_LEFT, 134.f * s);
                const wchar_t *tag = ad->active && ad->vpn ? L"Active \x00B7 VPN" :
                                     ad->active ? L"Active" : ad->vpn ? L"VPN" : L"Connected";
                ui_draw_text(u->c, tag, rx + 32.f * s, icy + 7.5f * s, (int)lroundf(10.5f * s),
                             FW_NORMAL, u->th.text2, UI_LEFT, 134.f * s);
                ui_draw_text(u->c, ad->ip, right, icy, (int)lroundf(11.f * s), FW_SEMIBOLD,
                             ad->active ? u->th.text : u->th.text2, UI_RIGHT, 108.f * s);
            }
            y += card_h + UI_GAP;
        } else {
            section(u, p, &y, L"Ethernet");
            bool up = S.net.kind == NET_ETHERNET && S.net.link;
            float rx = ox + UI_INSET_ROW * s, ry = oy + y * s, rh = 40.f * s;
            float icx = rx + 21.f * s, icy = ry + rh * 0.5f;
            bool online = up && S.net.online;
            disc(u->c, icx, icy, 13.f * s, online ? u->th.accent : u->th.tile_on);
            ui_draw_glyph(u->c, online ? GL_ETHERNET : GL_NET_OFF, icx, icy, (int)lroundf(14.f * s), online ? u->th.on_accent : u->th.text2);
            ui_draw_text(u->c, S.net.name[0] ? S.net.name : L"Ethernet", rx + 42.f * s, icy - 8.f * s, (int)lroundf(12.5f * s),
                         FW_SEMIBOLD, u->th.text, UI_LEFT, (W - 66.f) * s);
            wchar_t line[160], sp[24];
            net_speed_text(S.net.speed, sp, 24);
            if (!up) wcscpy(line, L"Cable unplugged");
            else swprintf(line, 160, L"%ls%ls%ls%ls%ls", net_status_text(&S.net),
                          sp[0] ? L" \x00B7 " : L"", sp, S.net.ip[0] ? L" \x00B7 " : L"", S.net.ip);
            ui_draw_text(u->c, line, rx + 42.f * s, icy + 8.f * s, (int)lroundf(11.f * s), FW_NORMAL, u->th.text2, UI_LEFT, (W - 66.f) * s);
            y += 46.f;
        }
        if (S.net.device[0]) {
            ui_draw_text(u->c, S.net.device, ox + UI_INSET_TEXT * s, oy + (y + 4.f) * s, (int)lroundf(10.5f * s), FW_NORMAL,
                         u->th.text3, UI_LEFT, (W - 2.f * UI_INSET_TEXT) * s);
            y += 16.f;
        }
        ui_separator(u, ox + UI_INSET_TEXT * s, oy + (y + 4.f) * s, (W - 2.f * UI_INSET_TEXT) * s);
        y += 10.f;
        ui_draw_text(u->c, L"Wi-Fi", ox + UI_INSET_TEXT * s, oy + (y + 16.f) * s, (int)lroundf(13.f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, 0.f);
        if (S.wifi_ok && st >= 0) flip = pswitch(u, 100, ox + (W - UI_INSET_TEXT - 34.f) * s, oy + (y + 16.f) * s, on, true);
        y += 32.f;
    } else {
        if (header(u, p, L"Wi-Fi", 100, on, &flip)) { go(PANEL_CONTROL); return; }
    }
    if (flip) { radio_set(RADIO_WIFI, !on); if (!on) wifi_scan(); }
    const wchar_t *msg = wifi_status_text();
    if (msg && msg[0]) {
        ui_draw_text(u->c, msg, ox + UI_INSET_TEXT * s, oy + (y + 10.f) * s, (int)lroundf(11.5f * s), FW_NORMAL, u->th.text2, UI_LEFT, (W - 2.f * UI_INSET_TEXT) * s);
        y += 22.f;
    }
    if (!S.wifi_ok) {
        ui_draw_text(u->c, wired ? L"No Wi-Fi adapter is turned on" : L"No Wi-Fi adapter found", ox + UI_INSET_TEXT * s,
                     oy + (y + 10.f) * s, (int)lroundf(12.f * s), FW_NORMAL, u->th.text2, UI_LEFT, 0.f);
        if (wired)
            ui_draw_text(u->c, L"It may be switched off in the BIOS or in Device Manager.", ox + UI_INSET_TEXT * s, oy + (y + 28.f) * s,
                         (int)lroundf(10.5f * s), FW_NORMAL, u->th.text3, UI_LEFT, (W - 2.f * UI_INSET_TEXT) * s);
        y += wired ? 44.f : 30.f;
    } else if (on) {
        int shown = 0;
        for (int pass = 0; pass < 2; pass++) {
            bool any = false;
            for (int i = 0; i < S.nnets && shown < 12; i++) {
                WifiNet *n = &S.nets[i];
                bool known = n->known || n->connected;
                if ((pass == 0) != known) continue;
                if (!any) {
                    section(u, p, &y, pass == 0 ? L"Known Networks" : L"Other Networks");
                    any = true;
                }
                float rx = ox + UI_INSET_ROW * s, ry = oy + y * s, rw = (W - 2.f * UI_INSET_ROW) * s, rh = UI_ROW * s;
                bool hit = ui_row(u, 200 + i, rx, ry, rw, rh, L"", n->ssid, NULL, false, true, false);
                bool hi = ui_inside(u, rx, ry, rw, rh);
                Rgba ic = hi ? u->th.on_select : u->th.text;
                float icx = rx + 29.f * s, icy = ry + rh * 0.5f;
                if (n->connected) disc(u->c, icx, icy, 11.f * s, u->th.accent);
                ui_draw_glyph(u->c, GL_WIFI, icx, icy, (int)lroundf(12.f * s), n->connected ? u->th.on_accent : ic);
                if (n->secure) ui_draw_glyph(u->c, GL_LOCK, rx + rw - 40.f * s, icy, (int)lroundf(10.f * s), hi ? ic : u->th.text2);
                signal_bars(u->c, rx + rw - 26.f * s, icy, s, n->signal, hi ? ic : u->th.text2);
                y += UI_ROW;
                shown++;
                if (hit) {
                    if (n->connected) wifi_disconnect();
                    else if (!n->secure || n->known) wifi_connect(n, NULL);
                    else { S.pass_for = i; S.pass[0] = 0; u->focus = 300; }
                }
                if (S.pass_for == i) {
                    bool enter = ui_text_field(u, 300, ox + 16.f * s, oy + (y + 2.f) * s, (W - 100.f) * s, 28.f * s,
                                               S.pass, 72, L"Password", GL_LOCK, true);
                    bool join = ui_link(u, 301, ox + (W - UI_INSET_ROW) * s, oy + (y + 16.f) * s, L"Join", (int)lroundf(12.5f * s), UI_RIGHT);
                    if ((enter || join) && S.pass[0]) {
                        wifi_connect(n, S.pass);
                        SecureZeroMemory(S.pass, sizeof S.pass);
                        S.pass_for = -1;
                    }
                    y += 36.f;
                }
            }
        }
        if (shown == 0) {
            ui_draw_text(u->c, wifi_scanning() ? L"Looking for networks\x2026" : L"No networks found",
                         ox + UI_INSET_TEXT * s, oy + (y + 14.f) * s, (int)lroundf(12.f * s), FW_NORMAL, u->th.text2, UI_LEFT, 0.f);
            y += 30.f;
        } else if (wifi_scanning()) {
            u->poll = true;
        }
    }
    y += UI_GAP;
    if (footer_link(u, p, 400, y, wired ? L"Network Settings\x2026" : L"Wi-Fi Settings\x2026")) {
        open_uri(wired ? L"ms-settings:network" : L"ms-settings:network-wifi");
        p->done = true;
    }
    p->h = y + PANEL_FOOTER;
}


static float animate_level(Popup *p, Ui *u, float level, bool direct, float *visual, LARGE_INTEGER *stamp)
{
    static LARGE_INTEGER freq;
    LARGE_INTEGER now;
    if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    float dt = stamp->QuadPart && freq.QuadPart ? (float)((double)(now.QuadPart - stamp->QuadPart) / freq.QuadPart) : 0.2f;
    *stamp = now;
    *visual = sound_motion(*visual, level, dt, direct);
    if (*visual != level) { p->vsync = true; u->again = true; }
    return *visual;
}

void panel_volume_icon(Canvas *c, float x, float cy, float s, float shown, Rgba ink)
{
    int px = (int)lroundf(20.f*s);
    if (shown <= 0.005f) {
        ui_draw_glyph(c, L"\xF147", x, cy, px, ink);
        return;
    }
    Rgba faint = ink;
    faint.a *= 0.3f;
    ui_draw_glyph(c, L"\xE995", x, cy, px, faint);
    ui_draw_glyph(c, L"\xF146", x, cy, px, ink);
    static const wchar_t *const waves[3] = { L"\xE994", L"\xF14B", L"\xE995" };
    for (int wave = 0; wave < 3; wave++) {
        float a = sound_wave_alpha(shown, wave);
        if (a < 0.02f) continue;
        Rgba color = ink;
        color.a *= a;
        ui_draw_glyph(c, waves[wave], x, cy, px, color);
    }
}

static float panel_width(int view)
{
    switch (view) {
    case PANEL_KEYBOARD: return 260.f;
    case PANEL_CPU: case PANEL_MEMORY: case PANEL_GPU: case PANEL_DISK: return 330.f;
    case PANEL_SOUND: case PANEL_CONTROL: case PANEL_WIFI: return 340.f;
    case PANEL_MEDIA: case PANEL_AI_USAGE: return 356.f;
    default: return 300.f;
    }
}

static void draw_sound(Popup *p, Ui *u)
{
    float s = u->s, W = panel_width(PANEL_SOUND), ox = p->ox, oy = p->oy;
    p->w = W;
    if (header(u, p, L"Sound", 0, false, NULL)) { p->vsync = false; go(S.sound_parent); return; }
    float y = PANEL_TOP;
    if (S.have_audio) {
        float v = S.mute ? 0.f : S.vol;
        bool direct = u->active == 500;
        float sx = ox + 48.f*s, sy = oy + y*s, sw = (W - 108.f)*s, sh = 22.f*s;
        if (ui_slider_input(u, 500, sx, sy, sw, sh, &v)) {
            S.vol = v;
            S.mute = false;
            S.read_at = GetTickCount64();
            audio_set_volume(v);
        }
        float shown = animate_level(p, u, v, direct || u->active == 500, &S.sound_visual, &S.sound_at);
        ui_slider_draw(u, sx, sy, sw, sh, NULL, shown);
        float mx = ox + 27.f*s, my = oy + (y + 11.f)*s, mr = 15.f*s;
        bool over = ui_inside(u, mx - mr, my - mr, 2.f*mr, 2.f*mr);
        if (over && u->pressed && !u->consumed) { u->active = 502; u->consumed = true; }
        if (u->active == 502 && u->released) {
            u->active = 0;
            if (over) {
                S.mute = !S.mute;
                audio_set_mute(S.mute);
                S.read_at = GetTickCount64();
                p->dirty = true;
            }
        }
        if (over || S.mute) {
            Rgba bubble = S.mute ? u->th.pressed : u->th.hover;
            canvas_rrect(u->c, mx - mr, my - mr, 2.f*mr, 2.f*mr, mr, bubble, bubble, 0.f);
        }
        panel_volume_icon(u->c, mx, my, s, shown, u->th.text);
        draw_level_percent(u, ox + (W - UI_INSET_TEXT)*s, oy + (y + 11.f)*s, v);
        y += 32.f;
        ui_separator(u, ox + UI_INSET_TEXT*s, oy + y*s, (W - 2.f*UI_INSET_TEXT)*s);
    } else p->vsync = false;
    section(u, p, &y, L"System Sounds");
    if (S.have_system_volume) {
        float sys = S.system_volume;
        if (ui_slider(u, 501, ox + UI_INSET_TEXT*s, oy + y*s, (W - 80.f)*s, 18.f*s, NULL, &sys) &&
            audio_system_sounds(&sys, true)) S.system_volume = sys;
        draw_level_percent(u, ox + (W - UI_INSET_TEXT)*s, oy + (y + 9.f)*s, S.system_volume);
        y += 24.f;
    } else {
        ui_draw_text(u->c, L"System sounds are not exposed on this output", ox + UI_INSET_TEXT*s, oy + (y + 7.f)*s,
                     (int)lroundf(11.f*s), FW_NORMAL, u->th.text2, UI_LEFT, (W - 2.f*UI_INSET_TEXT)*s);
        y += 24.f;
    }
    if (S.napps) {
        ui_separator(u, ox + UI_INSET_TEXT*s, oy + y*s, (W - 2.f*UI_INSET_TEXT)*s);
        section(u, p, &y, L"Apps");
    }
    for (int i = 0; i < S.napps; i++) {
        AudioSession *session = &S.apps[i];
        float level = session->mute ? 0.f : session->level;
        ui_draw_text(u->c, session->name, ox + UI_INSET_TEXT*s, oy + (y + 9.f)*s, (int)lroundf(12.f*s), FW_MEDIUM,
                     u->th.text, UI_LEFT, 104.f*s);
        if (ui_slider(u, APP_SLIDER + i, ox + 128.f*s, oy + y*s, (W - 192.f)*s, 18.f*s, NULL, &level) &&
            audio_session_set(session->pid, level)) {
            session->level = level;
            session->mute = false;
        }
        draw_level_percent(u, ox + (W - UI_INSET_TEXT)*s, oy + (y + 9.f)*s, level);
        y += 26.f;
    }
    if (footer_link(u, p, 592, y, L"Spatial audio in Windows…")) {
        open_uri(L"ms-settings:sound");
        p->done = true;
    }
    y += UI_GAP_TIGHT + UI_ROW + UI_GAP_TIGHT;
    ui_section(u, ox + UI_INSET_TEXT * s, oy + (y + 8.f) * s, L"Output");
    y += 18.f;
    for (int i = 0; i < S.nouts; i++) {
        bool hit = ui_row(u, 510 + i, ox + UI_INSET_ROW * s, oy + y * s, (W - 2.f * UI_INSET_ROW) * s, UI_ROW * s, GL_HEADPHONE,
                          S.outs[i].name, NULL, S.outs[i].is_default, true, false);
        if (hit && !S.outs[i].is_default && audio_set_default(S.outs[i].id)) {
            for (int k = 0; k < S.nouts; k++) S.outs[k].is_default = k == i;
            audio_get(&S.vol, &S.mute);
            S.have_system_volume = audio_system_sounds(&S.system_volume, false);
            read_sessions();
        }
        y += UI_ROW;
    }
    if (!S.nouts) {
        ui_draw_text(u->c, L"No outputs", ox + UI_INSET_TEXT * s, oy + (y + 14.f) * s, (int)lroundf(12.f * s), FW_NORMAL, u->th.text2, UI_LEFT, 0.f);
        y += 28.f;
    }
    y += UI_GAP;
    if (footer_link(u, p, 590, y, L"Sound Settings\x2026")) { open_uri(L"ms-settings:sound"); p->done = true; }
    p->h = y + PANEL_FOOTER;
}


static void draw_bluetooth(Popup *p, Ui *u)
{
    float s = u->s, W = 340.f, ox = p->ox, oy = p->oy;
    p->w = W;
    int st = radio_state(RADIO_BLUETOOTH);
    bool flip = false;
    if (header(u, p, L"Bluetooth", 600, st == 1, &flip)) { go(PANEL_CONTROL); return; }
    if (flip && st >= 0) radio_set(RADIO_BLUETOOTH, st != 1);
    float y = PANEL_TOP;
    if (st < 0) {
        ui_draw_text(u->c, L"No Bluetooth radio found", ox + UI_INSET_TEXT * s, oy + (y + 14.f) * s, (int)lroundf(12.f * s), FW_NORMAL, u->th.text2, UI_LEFT, 0.f);
        y += 30.f;
    } else if (st == 1) {
        section(u, p, &y, L"My Devices");
        bt_battery_request();
        S.nbt = bt_devices(S.bts, (int)ARRAYSIZE(S.bts));
        const int page_size = 10;
        int pages = (S.nbt + page_size - 1) / page_size;
        if (u->wheel > 0.f && S.bt_page > 0) S.bt_page--;
        if (u->wheel < 0.f && S.bt_page+1 < pages) S.bt_page++;
        if (pages && S.bt_page >= pages) S.bt_page = pages-1;
        int first = S.bt_page*page_size;
        for (int i = first; i < S.nbt && i < first+page_size; i++) {
            const BtDevice *dev = &S.bts[i];
            wchar_t state[40] = L"";
            if (dev->battery >= 0)
                swprintf(state, ARRAYSIZE(state), dev->connected ? L"Battery %d%%" : L"Last reported %d%%", dev->battery);
            else if (dev->connected) wcscpy(state, L"Connected");
            if (ui_row(u, 610 + i, ox + UI_INSET_ROW*s, oy + y*s, (W - 2.f * UI_INSET_ROW)*s, 28.f*s, GL_DEVICE,
                       dev->name, state, false, true, false)) {
                open_uri(L"ms-settings:bluetooth");
                p->done = true;
            }
            y += UI_ROW;
        }
        if (pages > 1) {
            wchar_t page[28];
            swprintf(page, ARRAYSIZE(page), L"%d / %d", S.bt_page+1, pages);
            ui_draw_text(u->c, page, ox+W*.5f*s, oy+(y+13.f)*s, (int)lroundf(11.f*s),
                         FW_MEDIUM, u->th.text2, UI_CENTER, 0.f);
            if (ui_round_button(u, 663, ox+45.f*s, oy+(y+13.f)*s, 11.f*s, GL_LEFT, false, S.bt_page>0)) {
                S.bt_page--;
                u->again = true;
            }
            if (ui_round_button(u, 664, ox+(W-45.f)*s, oy+(y+13.f)*s, 11.f*s, GL_RIGHT, false, S.bt_page+1<pages)) {
                S.bt_page++;
                u->again = true;
            }
            y += 28.f;
        }
        if (!S.nbt) {
            ui_draw_text(u->c, L"No paired devices", ox + UI_INSET_TEXT * s, oy + (y + 14.f) * s, (int)lroundf(12.f * s), FW_NORMAL, u->th.text2, UI_LEFT, 0.f);
            y += 28.f;
        }
    } else {
        ui_draw_text(u->c, L"Bluetooth is off", ox + UI_INSET_TEXT * s, oy + (y + 14.f) * s, (int)lroundf(12.f * s), FW_NORMAL, u->th.text2, UI_LEFT, 0.f);
        y += 30.f;
    }
    y += UI_GAP;
    if (footer_link(u, p, 690, y, L"Bluetooth Settings\x2026")) { open_uri(L"ms-settings:bluetooth"); p->done = true; }
    p->h = y + PANEL_FOOTER;
}


static void draw_battery(Popup *p, Ui *u)
{
    float s = u->s, W = 280.f, ox = p->ox, oy = p->oy;
    p->w = W;
    if (header(u, p, S.bat.ups ? L"UPS" : L"Power", 0, false, NULL)) { go(S.power_parent); return; }
    float y = PANEL_TOP;
    wchar_t big[32], line[96];
    if (S.bat.present) {
        swprintf(big, 32, L"%d%%", S.bat.percent);
        if (S.bat.charging) wcscpy(line, L"Charging");
        else if (S.bat.plugged) wcscpy(line, S.bat.ups ? L"UPS on mains power" : L"Plugged in");
        else if (S.bat.minutes > 0) swprintf(line, 96, L"%d hr %d min left", S.bat.minutes / 60, S.bat.minutes % 60);
        else wcscpy(line, S.bat.ups ? L"Running on UPS backup" : L"On battery");
        if (S.bat.saver) wcscat(line, L" \x00B7 Battery Saver");
    } else {
        wcscpy(big, S.bat.ups ? L"UPS" : L"AC");
        wcscpy(line, S.bat.ups ? L"Windows did not report a charge level" : L"This PC runs on mains power");
    }
    ui_draw_text(u->c, big, ox + UI_INSET_TEXT * s, oy + (y + 18.f) * s, (int)lroundf(26.f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, 0.f);
    ui_draw_text(u->c, line, ox + UI_INSET_TEXT * s, oy + (y + 44.f) * s, (int)lroundf(12.f * s), FW_NORMAL, u->th.text2, UI_LEFT, (W - 2.f * UI_INSET_TEXT) * s);
    if (S.bat.present) {
        float bw = (W - 2.f * UI_INSET_TEXT) * s, bx = ox + UI_INSET_TEXT * s, by = oy + (y + 58.f) * s;
        canvas_rrect(u->c, bx, by, bw, 6.f * s, 3.f * s, u->th.track, u->th.track, 0.f);
        Rgba f = S.bat.percent <= 15 && !S.bat.charging ? col4(1.f, 0.27f, 0.23f, 1.f) : col4(0.20f, 0.78f, 0.35f, 1.f);
        canvas_rrect(u->c, bx, by, bw * (float)S.bat.percent / 100.f, 6.f * s, 3.f * s, f, f, 0.f);
        y += 12.f;
    }
    y += 62.f;
    if (S.nplans) {
        section(u, p, &y, L"Power Mode");
        for (int i = 0; i < S.nplans; i++) {
            const wchar_t *g = i == 0 && S.nplans == 3 ? GL_LEAF : i == 2 && S.nplans == 3 ? GL_SPEED : GL_BALANCE;
            if (ui_row(u, 710 + i, ox + UI_INSET_ROW * s, oy + y * s, (W - 2.f * UI_INSET_ROW) * s, UI_ROW * s, g, S.plans[i].name, NULL,
                       S.plans[i].active, true, false)) {
                power_plan_set(&S.plans[i].guid);
                S.nplans = power_plans(S.plans, 6);
            }
            y += UI_ROW;
        }
    }
    y += UI_GAP;
    if (footer_link(u, p, 790, y, L"Power Settings\x2026")) { open_uri(L"ms-settings:powersleep"); p->done = true; }
    p->h = y + PANEL_FOOTER;
}


static void draw_keyboard(Popup *p, Ui *u)
{
    float s = u->s, W = 260.f, ox = p->ox, oy = p->oy;
    p->w = W;
    float y = UI_GAP_TIGHT;
    for (int i = 0; i < S.nkb; i++) {
        if (ui_flag_row(u, 800 + i, ox + UI_GAP_TIGHT * s, oy + y * s, (W - 2.f * UI_GAP_TIGHT) * s, UI_ROW * s, S.kb[i].country,
                        S.kb[i].name, S.kb[i].code, S.kb[i].hkl == S.kb_cur)) {
            keyboard_activate(S.target, S.kb[i].hkl);
            p->done = true;
        }
        y += UI_ROW;
    }
    y += UI_GAP_TIGHT;
    ui_separator(u, ox + 12.f*s, oy + y*s, (W - 24.f)*s);
    y += UI_GAP_TIGHT;
    static const wchar_t *const labels[] = { L"Show emoji and symbols", L"Show on-screen keyboard", L"Show keyboard layout name", L"Keyboard Settings…" };
    for (int i = 0; i < 4; i++) {
        if (ui_row(u, 890 + i, ox + UI_GAP_TIGHT*s, oy + y*s, (W - 2.f*UI_GAP_TIGHT)*s, UI_ROW*s, NULL, labels[i], NULL,
                   i == 2 && app.cfg.mb_input_name, true, false)) {
            S.keyboard_action = i + 1;
            p->done = true;
        }
        y += UI_ROW;
    }
    p->h = y + UI_GAP_TIGHT;
}


enum { CAL_DETAIL_LINES = 16, CAL_DETAIL_PAGE = 6 };

typedef struct CalendarLine {
    wchar_t text[120];
    bool iranian;
} CalendarLine;

static void calendar_lines(CalendarLine lines[CAL_DETAIL_LINES], int *count, const wchar_t *text,
                           bool iranian, float width, int px)
{
    while (text && *text && *count < CAL_DETAIL_LINES) {
        while (*text == L' ') text++;
        if (!*text) break;
        CalendarLine *line = &lines[*count];
        int weight = iranian ? FW_SEMIBOLD : FW_NORMAL;
        size_t n = 0, width_ok = 0, phrase = 0;
        do {
            while (text[n] == L' ' && n + 1 < ARRAYSIZE(line->text)) n++;
            while (text[n] && text[n] != L' ' && n + 1 < ARRAYSIZE(line->text)) n++;
            wmemcpy(line->text, text, n);
            line->text[n] = 0;
            if (ui_text_w(line->text, px, weight) > width) {
                if (!text[n] && phrase && ui_text_w(text + phrase + 1, px, weight) <= width)
                    n = phrase;
                else if (width_ok) n = width_ok;
                break;
            }
            if (iranian && !wcsncmp(text + n, L" و ", 3)) phrase = n;
            width_ok = n;
        } while (text[n] && n + 1 < ARRAYSIZE(line->text));
        line->text[n] = 0;
        line->iranian = iranian;
        (*count)++;
        text += n;
    }
}

static Rgba calendar_holiday_ink(const Ui *u)
{
    return u->th.dark ? col4(1.f, .48f, .44f, 1.f) : col4(.70f, .14f, .12f, 1.f);
}

static bool calendar_tab(Ui *u, int id, float x, float cy, const wchar_t *label, bool active)
{
    float s = u->s, width = 54.f * s, height = 22.f * s;
    bool over = ui_inside(u, x, cy - height * .5f, width, height);
    Rgba accent = u->th.accent;
    if (active || over)
        canvas_rrect(u->c, x, cy - height * .5f, width, height, UI_RADIUS_CONTROL * s,
                     active ? col4(accent.r, accent.g, accent.b, .18f) : u->th.hover,
                     col4(0, 0, 0, 0), 0);
    ui_draw_text(u->c, label, x + width * .5f, cy, (int)lroundf(11.f * s),
                 active ? FW_SEMIBOLD : FW_NORMAL, active ? u->th.text : u->th.text2, UI_CENTER, width);
    return ui_hit(u, id, x, cy - height * .5f, width, height) && !active;
}

static float calendar_detail(Popup *p, Ui *u, CalDate gregorian, float w, float y, bool persian)
{
    CalDate solar = solar_from_gregorian(gregorian);
    CalOccasion iran = calendar_iranian(solar), us = calendar_us(gregorian);
    CalendarLine lines[CAL_DETAIL_LINES];
    int total = 0;
    float s = u->s, width = (w - 2.f * UI_INSET_TEXT) * s;
    int px = (int)lroundf(11.f * s), lead_px = (int)lroundf(12.5f * s);
    if (iran.title) calendar_lines(lines, &total, iran.title, true, width, lead_px);
    if (us.title) {
        wchar_t label[128];
        swprintf(label, ARRAYSIZE(label), L"%ls: %ls%ls", us.holiday ? L"US federal" : L"US", us.title, us.observed ? L" (observed)" : L"");
        calendar_lines(lines, &total, label, false, width, px);
    }
    if (!total) {
        const wchar_t *message = solar.year == 1405 || solar.year == 1406
            ? (persian ? L"مناسبتی ثبت نشده" : L"No listed occasion")
            : persian ? L"مناسبت‌های ایران فقط برای سال‌های ۱۴۰۵ و ۱۴۰۶ ثبت شده‌اند" : L"Iran calendar available for 1405 and 1406";
        calendar_lines(lines, &total, message, persian, width, persian ? lead_px : px);
    }
    ui_separator(u, p->ox + UI_INSET_TEXT * s, p->oy + y * s, (w - 2.f * UI_INSET_TEXT) * s);
    y += 14.f;
    int last = (total - 1) / CAL_DETAIL_PAGE;
    if (S.cal_page > last) S.cal_page = last;
    if (iran.holiday && !S.cal_page) {
        ui_draw_text(u->c, L"تعطیل رسمی", p->ox + (w - UI_INSET_TEXT) * s, p->oy + y * s,
                     px, FW_SEMIBOLD, calendar_holiday_ink(u), UI_RIGHT, width);
        y += 17.f;
    }
    for (int i = S.cal_page * CAL_DETAIL_PAGE; i < total && i < (S.cal_page + 1) * CAL_DETAIL_PAGE; i++) {
        const CalendarLine *line = &lines[i];
        ui_draw_text(u->c, line->text, p->ox + (line->iranian ? w - UI_INSET_TEXT : UI_INSET_TEXT) * s, p->oy + y * s,
                     line->iranian ? lead_px : px, line->iranian ? FW_SEMIBOLD : FW_NORMAL,
                     line->iranian ? u->th.text : u->th.text2, line->iranian ? UI_RIGHT : UI_LEFT, width);
        y += line->iranian ? 20.f : 15.f;
    }
    if (last) {
        if (ui_round_button(u, 952, p->ox + (w - 50.f) * s, p->oy + y * s, 9.f * s, GL_LEFT, false, S.cal_page > 0))
            S.cal_page--;
        if (ui_round_button(u, 953, p->ox + (w - 25.f) * s, p->oy + y * s, 9.f * s, GL_RIGHT, false, S.cal_page < last))
            S.cal_page++;
        y += 14.f;
    }
    return y + 6.f;
}

static void draw_calendar(Popup *p, Ui *u)
{
    float s = u->s, W = 308.f, ox = p->ox, oy = p->oy;
    p->w = W;
    SYSTEMTIME now;
    GetLocalTime(&now);
    CalDate g_today = {now.wYear, now.wMonth, now.wDay};
    CalDate solar_today = solar_from_gregorian(g_today);
    const Config *c = cfg();
    bool persian = solar_today.year && (S.cal_grid ? S.cal_grid == 2 : calendar_grid_is_persian(c->calendar_grid, c->mb_calendar));
    CalDate today = persian ? solar_today : g_today;
    bool east = persian;
    if (!S.cal_y) { S.cal_y = today.year; S.cal_m = today.month; S.cal_d = today.day; }

    wchar_t header_text[96] = L"";
    if (persian) {
        if (c->mb_solar_words) solar_words_label(today, header_text, 96);
        else solar_label(today, now.wDayOfWeek, CAL_LONG, c->mb_weekday, east, header_text, 96);
    }
    else {
        GetDateFormatEx(L"en-US", 0, &now, c->mb_weekday ? L"dddd, MMMM d, yyyy" : L"MMMM d, yyyy",
                        header_text, 96, NULL);
        if (east) solar_digits(header_text);
    }
    float title_x = ox + (persian ? W - UI_INSET_TEXT : UI_INSET_TEXT) * s;
    int title_align = persian ? UI_RIGHT : UI_LEFT;
    ui_draw_text(u->c, header_text, title_x, oy + 22.f * s, (int)lroundf(15.f * s), FW_SEMIBOLD, u->th.text, title_align, (W - 2.f * UI_INSET_TEXT) * s);
    float y = 36.f;
    if (c->calendar2 || c->mb_calendar == 2) {
        wchar_t alternate[96] = L"";
        if (persian) {
            GetDateFormatEx(L"en-US", 0, &now, L"ddd MMM d, yyyy", alternate, 96, NULL);
        } else solar_label(solar_today, now.wDayOfWeek, CAL_LONG, false, false, alternate, 96);
        ui_draw_text(u->c, alternate, title_x, oy + (y + 5.f) * s, (int)lroundf(11.5f * s), FW_NORMAL,
                     u->th.text2, title_align, (W - 2.f * UI_INSET_TEXT) * s);
        y += 20.f;
    }
    y += 16.f;
    float tabs = ox + (persian ? W - 130.f : 18.f) * s;
    canvas_rrect(u->c, tabs - 2.f*s, oy + (y - 13.f)*s, 116.f*s, 26.f*s, (UI_RADIUS_CONTROL + 2.f)*s,
                 u->th.track, u->th.track, 0.f);
    int next_grid = 0;
    if (solar_today.year && calendar_tab(u, 903, tabs + 58.f*s, oy + y * s, L"شمسی", persian)) next_grid = 2;
    if (calendar_tab(u, 904, tabs, oy + y * s, L"میلادی", !persian)) next_grid = 1;
    if (ui_round_button(u, 989, ox + (persian ? 27.f : W - 27.f) * s, oy + y * s, 11.f * s, GL_SETTINGS, false, true)) {
        p->done = true;
        settings_open_group(GROUP_WEATHER);
    }
    if (ui_round_button(u, 990, ox + (persian ? 55.f : W - 55.f) * s, oy + y * s, 11.f * s, GL_CLOCK, false, true)) {
        S.view = PANEL_TIMER;
        u->again = true;
        return;
    }
    y += 23.f;
    ui_separator(u, ox + UI_INSET_TEXT * s, oy + y * s, (W - 2.f * UI_INSET_TEXT) * s);
    y += 6.f;

    SYSTEMTIME first = now;
    first.wYear = (WORD)S.cal_y; first.wMonth = (WORD)S.cal_m; first.wDay = 1;
    wchar_t title[64] = L"";
    if (persian) swprintf(title, 64, L"%ls %d", solar_month_name(S.cal_m), S.cal_y);
    else GetDateFormatEx(L"en-US", 0, &first, L"MMMM yyyy", title, 64, NULL);
    if (east) solar_digits(title);
    ui_draw_text(u->c, title, title_x, oy + (y + 16.f) * s, (int)lroundf(13.f * s), FW_SEMIBOLD, u->th.text, title_align, (W - 108.f) * s);
    float nav = persian ? 27.f : W - 103.f;
    if (ui_round_button(u, 900, ox + (nav + (persian ? 76.f : 0.f)) * s, oy + (y + 16.f) * s, 11.f * s, persian ? GL_RIGHT : GL_LEFT, false, true)) {
        int low = persian ? 1000 : 1601;
        if (S.cal_y > low || S.cal_m > 1) {
            if (--S.cal_m < 1) { S.cal_m = 12; S.cal_y--; }
            S.cal_d = 1; S.cal_page = 0;
        }
    }
    const wchar_t *today_label = persian ? L"امروز" : L"Today";
    int today_px = (int)lroundf(12.f * s);
    float today_w = ui_text_w(today_label, today_px, FW_SEMIBOLD) + 14.f * s;
    float today_h = 16.f * s;
    float today_x = ox + (nav + 38.f) * s, today_y = oy + (y + 16.f) * s;
    bool today_over = ui_inside(u, today_x - today_w * .5f, today_y - today_h * .5f, today_w, today_h);
    canvas_rrect(u->c, today_x - today_w * .5f, today_y - today_h * .5f, today_w, today_h, today_h * .5f,
                 col4(u->th.accent.r, u->th.accent.g, u->th.accent.b, today_over ? .26f : .16f),
                 col4(0.f, 0.f, 0.f, 0.f), 0.f);
    ui_draw_text(u->c, today_label, today_x, today_y, today_px, FW_SEMIBOLD, u->th.accent, UI_CENTER, 0.f);
    if (ui_hit(u, 902, today_x - today_w * .5f, today_y - today_h * .5f, today_w, today_h) && (S.cal_y != today.year || S.cal_m != today.month || S.cal_d != today.day)) {
        S.cal_y = today.year; S.cal_m = today.month; S.cal_d = today.day; S.cal_page = 0;
    }
    if (ui_round_button(u, 901, ox + (nav + (persian ? 0.f : 76.f)) * s, oy + (y + 16.f) * s, 11.f * s, persian ? GL_LEFT : GL_RIGHT, false, true)) {
        int high = persian ? 1600 : 9998;
        if (S.cal_y < high || S.cal_m < 12) {
            if (++S.cal_m > 12) { S.cal_m = 1; S.cal_y++; }
            S.cal_d = 1; S.cal_page = 0;
        }
    }
    y += 46.f;

    wchar_t fd[4] = L"0";
    GetLocaleInfoEx(LOCALE_NAME_USER_DEFAULT, LOCALE_IFIRSTDAYOFWEEK, fd, 4);
    int start = persian ? 6 : ((fd[0] - L'0') + 1) % 7;
    if (start < 0) start = 1;
    static const wchar_t *names[7] = { L"Su", L"Mo", L"Tu", L"We", L"Th", L"Fr", L"Sa" };
    static const wchar_t *solar_names[7] = { L"\x06CC", L"\x062F", L"\x0633", L"\x0686", L"\x067E", L"\x062C", L"\x0634" };
    float cw = (W - 24.f) / 7.f;
    for (int i = 0; i < 7; i++) {
        int col = persian ? 6 - i : i;
        const wchar_t *name = (persian ? solar_names : names)[(start + i) % 7];
        ui_draw_text(u->c, name, ox + (12.f + cw * ((float)col + 0.5f)) * s, oy + y * s,
                     (int)lroundf(11.f * s), FW_SEMIBOLD, u->th.text2, UI_CENTER, 0.f);
    }
    y += 16.f;
    CalDate first_day = {S.cal_y, S.cal_m, 1};
    if (persian) solar_month_start(S.cal_y, S.cal_m, &first_day);
    int lead = (gregorian_weekday(first_day) - start + 7) % 7;
    int nd = persian ? solar_month_days(S.cal_y, S.cal_m) : gregorian_days(S.cal_y, S.cal_m);
    int rows = (lead + nd + 6) / 7;
    Rgba holiday_ink = calendar_holiday_ink(u), accent = u->th.accent;
    CalDate gregorian = first_day, selected_gregorian = first_day;
    for (int d = 1; d <= nd; d++, gregorian = gregorian_next_day(gregorian)) {
        int cell = lead + d - 1, r = cell / 7, c = cell % 7;
        int col = persian ? 6 - c : c;
        float cx = ox + (12.f + cw * ((float)col + 0.5f)) * s, cy = oy + (y + 16.f + 33.f * (float)r) * s;
        bool is_today = S.cal_y == today.year && S.cal_m == today.month && d == today.day;
        CalDate solar = persian ? (CalDate){S.cal_y, S.cal_m, d} : solar_from_gregorian(gregorian);
        CalOccasion iran = calendar_iranian(solar);
        bool hovered = ui_inside(u, cx - cw * .5f * s, cy - 16.f * s, cw * s, 33.f * s);
        if (ui_hit(u, 910 + d, cx - cw * .5f * s, cy - 16.f * s, cw * s, 33.f * s) && (d != S.cal_d)) {
            S.cal_d = d;
            S.cal_page = 0;
        }
        if (d == S.cal_d) selected_gregorian = gregorian;
        if (d == S.cal_d) disc(u->c, cx, cy, 14.f * s, accent);
        else if (hovered) disc(u->c, cx, cy, 12.f * s, u->th.hover);
        if (is_today && d != S.cal_d) canvas_ring(u->c, cx, cy, 13.5f * s, 1.15f * s, 1.f, accent, accent);
        wchar_t t[4];
        swprintf(t, 4, L"%d", d);
        if (east) solar_digits(t);
        int wd = (start + c) % 7;
        bool weekend = persian ? wd == 5 : (wd == 0 || wd == 6);
        Rgba tc = weekend ? u->th.text2 : u->th.text;
        if (iran.holiday || (persian && weekend)) tc = holiday_ink;
        if (d == S.cal_d) tc = u->th.on_accent;
        ui_draw_text(u->c, t, cx, cy - s, (int)lroundf(12.5f * s),
                     (is_today || iran.holiday) ? FW_SEMIBOLD : FW_NORMAL, tc, UI_CENTER, 0.f);
        if (iran.title) disc(u->c, cx, cy + 9.f * s, 1.5f * s,
                             d == S.cal_d ? u->th.on_accent : iran.holiday ? holiday_ink : accent);
    }
    y += 33.f * (float)rows + 8.f;
    p->h = calendar_detail(p, u, selected_gregorian, W, y, persian);
    if (next_grid) {
        CalDate current = {S.cal_y, S.cal_m, S.cal_d};
        CalDate selection = next_grid == 2 ? solar_from_gregorian(current) : gregorian_from_solar(current);
        if (!selection.year) selection = next_grid == 2 ? solar_today : g_today;
        S.cal_y = selection.year; S.cal_m = selection.month; S.cal_d = selection.day; S.cal_page = 0;
        S.cal_grid = next_grid;
        Config next = *c;
        next.calendar_grid = next_grid;
        app_set_config(&next);
        settings_sync();
        u->again = true;
    }
}


static void set_place(const wchar_t *name, float lat, float lon)
{
    Config c = app.cfg;
    wcsncpy(c.weather_place, name, 95);
    c.weather_place[95] = 0;
    c.weather_lat = lat;
    c.weather_lon = lon;
    c.weather = true;
    app_set_config(&c);
    settings_sync();
    weather_refresh(lat, lon, c.weather_units == 1);
}

static void fmt_temp(wchar_t *out, int cap, float t)
{
    swprintf(out, (size_t)cap, L"%d\x00B0", (int)lroundf(t));
}

static void draw_weather(Popup *p, Ui *u)
{
    float s = u->s, W = 320.f, ox = p->ox, oy = p->oy;
    p->w = W;
    Weather w;
    weather_get(&w);
    float y = UI_INSET_CARD;
    bool show_search = !config_has_place(cfg()) || S.searched || S.show_coords;

    if (config_has_place(cfg()) && !S.searched && !S.show_coords) {
        const wchar_t *name = cfg()->weather_place[0] ? cfg()->weather_place : L"Your location";
        ui_draw_text(u->c, name, ox + UI_INSET_TEXT * s, oy + (y + 12.f) * s, (int)lroundf(15.f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, (W - 120.f) * s);
        if (ui_link(u, 1000, ox + (W - UI_INSET_ROW) * s, oy + (y + 12.f) * s, L"Change", (int)lroundf(12.f * s), UI_RIGHT)) {
            S.searched = true; S.query[0] = 0; u->focus = 1010;
        }
        y += 30.f;
        if (w.valid) {
            wchar_t t[16];
            fmt_temp(t, 16, w.temp);
            panel_weather_icon(u->c, ox + 41.f * s, oy + (y + 26.f) * s, 50.f * s, w.code, w.is_day, u->th.text);
            ui_draw_text(u->c, t, ox + 76.f * s, oy + (y + 22.f) * s, (int)lroundf(36.f * s), FW_LIGHT, u->th.text, UI_LEFT, 0.f);
            wchar_t l1[96], l2[96], hi[16], lo[16];
            fmt_temp(hi, 16, w.ndays ? w.days[0].tmax : w.temp);
            fmt_temp(lo, 16, w.ndays ? w.days[0].tmin : w.temp);
            swprintf(l1, 96, L"%ls  H:%ls  L:%ls", weather_text(w.code), hi, lo);
            wchar_t fl[16];
            fmt_temp(fl, 16, w.feels);
            swprintf(l2, 96, L"Feels %ls \x00B7 Humidity %d%% \x00B7 Wind %d %ls", fl, w.humidity, (int)lroundf(w.wind),
                     cfg()->weather_units == 1 ? L"mph" : L"km/h");
            ui_draw_text(u->c, l1, ox + 160.f * s, oy + (y + 14.f) * s, (int)lroundf(12.f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, (W - 176.f) * s);
            ui_draw_text(u->c, l2, ox + UI_INSET_TEXT * s, oy + (y + 60.f) * s, (int)lroundf(11.f * s), FW_NORMAL, u->th.text2, UI_LEFT, (W - 2.f * UI_INSET_TEXT) * s);
            y += 76.f;
            if (w.nhours) {
                ui_card(u, ox + 12.f * s, oy + y * s, (W - 24.f) * s, 76.f * s);
                float hw = (W - 24.f) / (float)w.nhours;
                for (int i = 0; i < w.nhours; i++) {
                    float cx = ox + (12.f + hw * ((float)i + 0.5f)) * s;
                    wchar_t h[16], tt[16];
                    swprintf(h, 16, L"%02d", w.hours[i].hour);
                    fmt_temp(tt, 16, w.hours[i].temp);
                    ui_draw_text(u->c, h, cx, oy + (y + 14.f) * s, (int)lroundf(11.f * s), FW_NORMAL, u->th.text2, UI_CENTER, 0.f);
                    panel_weather_icon(u->c, cx, oy + (y + 38.f) * s, 22.f * s, w.hours[i].code, w.hours[i].day, u->th.text);
                    ui_draw_text(u->c, tt, cx, oy + (y + 62.f) * s, (int)lroundf(12.f * s), FW_SEMIBOLD, u->th.text, UI_CENTER, 0.f);
                }
                y += 76.f + UI_GAP;
            }
            if (w.ndays) {
                float lo_all = w.days[0].tmin, hi_all = w.days[0].tmax;
                for (int i = 1; i < w.ndays; i++) {
                    lo_all = fminf(lo_all, w.days[i].tmin);
                    hi_all = fmaxf(hi_all, w.days[i].tmax);
                }
                float span = fmaxf(1.f, hi_all - lo_all);
                static const wchar_t *dn[7] = { L"Sun", L"Mon", L"Tue", L"Wed", L"Thu", L"Fri", L"Sat" };
                ui_card(u, ox + 12.f * s, oy + y * s, (W - 24.f) * s, (8.f + 26.f * (float)w.ndays) * s);
                y += 4.f;
                for (int i = 0; i < w.ndays; i++) {
                    WeatherDay *d = &w.days[i];
                    float cy = oy + (y + 13.f) * s;
                    ui_draw_text(u->c, i == 0 ? L"Today" : dn[d->wday], ox + 24.f * s, cy, (int)lroundf(12.f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, 0.f);
                    panel_weather_icon(u->c, ox + 94.f * s, cy, 20.f * s, d->code, true, u->th.text);
                    wchar_t a[16], b2[16];
                    fmt_temp(a, 16, d->tmin);
                    fmt_temp(b2, 16, d->tmax);
                    ui_draw_text(u->c, a, ox + 140.f * s, cy, (int)lroundf(12.f * s), FW_NORMAL, u->th.text2, UI_RIGHT, 0.f);
                    float bx = ox + 150.f * s, bw = (W - 150.f - 62.f) * s, bh = 4.f * s;
                    canvas_rrect(u->c, bx, cy - bh * 0.5f, bw, bh, bh * 0.5f, u->th.track, u->th.track, 0.f);
                    float a0 = (d->tmin - lo_all) / span, a1 = (d->tmax - lo_all) / span;
                    Rgba band = col4(1.f, 0.62f, 0.22f, 1.f);
                    canvas_rrect(u->c, bx + bw * a0, cy - bh * 0.5f, fmaxf(bh, bw * (a1 - a0)), bh, bh * 0.5f, band, band, 0.f);
                    ui_draw_text(u->c, b2, ox + (W - 24.f) * s, cy, (int)lroundf(12.f * s), FW_SEMIBOLD, u->th.text, UI_RIGHT, 0.f);
                    y += 26.f;
                }
                y += 4.f + UI_GAP;
            }
        } else {
            ui_draw_text(u->c, w.loading || !w.error[0] ? L"Getting the forecast\x2026" : w.error,
                         ox + UI_INSET_TEXT * s, oy + (y + 12.f) * s, (int)lroundf(12.f * s), FW_NORMAL, u->th.text2, UI_LEFT, (W - 2.f * UI_INSET_TEXT) * s);
            if (!w.loading && w.error[0] &&
                ui_link(u, 1001, ox + (W - UI_INSET_ROW) * s, oy + (y + 12.f) * s, L"Try again", (int)lroundf(12.f * s), UI_RIGHT))
                weather_refresh(cfg()->weather_lat, cfg()->weather_lon, cfg()->weather_units == 1);
            if (w.loading) u->poll = true;
            y += 32.f;
        }
    }

    if (show_search) {
        ui_draw_text(u->c, L"Choose a place", ox + UI_INSET_TEXT * s, oy + (y + 12.f) * s, (int)lroundf(15.f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, 0.f);
        if (config_has_place(cfg()) && ui_link(u, 1002, ox + (W - UI_INSET_ROW) * s, oy + (y + 12.f) * s, L"Done", (int)lroundf(12.f * s), UI_RIGHT)) {
            S.searched = S.show_coords = false;
        }
        y += 30.f;
        if (ui_text_field(u, 1010, ox + UI_INSET_TEXT * s, oy + y * s, (W - 2.f * UI_INSET_TEXT) * s, 28.f * s, S.query, 96,
                          L"City or country, then Enter", GL_SEARCH, false) && S.query[0]) {
            places_search(S.query);
            S.searched = true;
        }
        y += 36.f;
        Place pl[8];
        bool loading = false;
        int n = places_get(pl, 8, &loading);
        if (loading) {
            ui_draw_text(u->c, L"Searching\x2026", ox + UI_INSET_TEXT * s, oy + (y + 10.f) * s, (int)lroundf(12.f * s), FW_NORMAL, u->th.text2, UI_LEFT, 0.f);
            u->poll = true;
            y += 24.f;
        } else if (S.searched && S.query[0]) {
            for (int i = 0; i < n; i++) {
                wchar_t full[200];
                swprintf(full, 200, L"%ls%ls%ls", pl[i].name, pl[i].detail[0] ? L", " : L"", pl[i].detail);
                if (ui_row(u, 1020 + i, ox + UI_INSET_ROW * s, oy + y * s, (W - 2.f * UI_INSET_ROW) * s, UI_ROW * s, GL_LOCATION, full, NULL, false, true, false)) {
                    wchar_t name[96];
                    swprintf(name, 96, L"%ls", pl[i].name);
                    set_place(name, pl[i].lat, pl[i].lon);
                    S.searched = S.show_coords = false;
                    S.query[0] = 0;
                }
                y += UI_ROW;
            }
        }
        if (!S.show_coords) {
            if (ui_link(u, 1040, ox + UI_INSET_ROW * s, oy + (y + 12.f) * s, L"Enter latitude and longitude", (int)lroundf(12.f * s), UI_LEFT)) {
                S.show_coords = true;
                swprintf(S.lat, 24, L"%.4f", cfg()->weather_lat);
                swprintf(S.lon, 24, L"%.4f", cfg()->weather_lon);
            }
            y += 28.f;
        } else {
            float fw = (W - 2.f * UI_INSET_TEXT - 62.f) / 2.f;
            ui_text_field(u, 1041, ox + UI_INSET_TEXT * s, oy + y * s, fw * s, 28.f * s, S.lat, 24, L"Latitude", NULL, false);
            bool e = ui_text_field(u, 1042, ox + (UI_INSET_TEXT + fw + UI_GAP) * s, oy + y * s, fw * s, 28.f * s, S.lon, 24, L"Longitude", NULL, false);
            bool set = ui_link(u, 1043, ox + (W - UI_INSET_ROW) * s, oy + (y + 14.f) * s, L"Use", (int)lroundf(12.5f * s), UI_RIGHT);
            if (e || set) {
                float la = (float)_wtof(S.lat), lo = (float)_wtof(S.lon);
                if (la >= -90.f && la <= 90.f && lo >= -180.f && lo <= 180.f && (la != 0.f || lo != 0.f)) {
                    wchar_t name[96];
                    swprintf(name, 96, L"%.3f, %.3f", la, lo);
                    set_place(name, la, lo);
                    S.searched = S.show_coords = false;
                }
            }
            y += 38.f;
        }
    }
    bool f = cfg()->weather_units == 1;
    if (ui_link(u, 1050, ox + UI_INSET_ROW * s, oy + (y + 12.f) * s, f ? L"\x00B0" L"F \x2192 \x00B0" L"C" : L"\x00B0" L"C \x2192 \x00B0" L"F",
                (int)lroundf(11.5f * s), UI_LEFT)) {
        Config c = app.cfg;
        c.weather_units = f ? 0 : 1;
        app_set_config(&c);
        settings_sync();
        if (config_has_place(cfg())) weather_refresh(c.weather_lat, c.weather_lon, c.weather_units == 1);
    }
    ui_draw_text(u->c, L"Weather data by Open-Meteo.com", ox + (W - UI_INSET_TEXT) * s, oy + (y + 12.f) * s,
                 (int)lroundf(10.5f * s), FW_NORMAL, u->th.text3, UI_RIGHT, 0.f);
    y += 28.f;
    p->h = y;
}


static void meter(Ui *u, float x, float y, float w, float fraction)
{
    float s = u->s, h = 5.f * s;
    canvas_rrect(u->c, x, y, w, h, h * 0.5f, u->th.track, u->th.track, 0.f);
    if (fraction > 0.f) {
        float fw = fmaxf(h, fminf(fraction, 1.f) * w);
        canvas_rrect(u->c, x, y, fw, h, h * 0.5f, u->th.accent, u->th.accent, 0.f);
    }
}

static bool *stat_flag(Config *c, int kind)
{
    switch (kind) {
    case STAT_CPU: return &c->st_cpu;
    case STAT_RAM: return &c->st_ram;
    case STAT_GPU: return &c->st_gpu;
    case STAT_DISK: return &c->st_disk;
    default: return &c->st_menubar;
    }
}

static void stats_metric_footer(Ui *u, Popup *p, int kind, float y)
{
    float s = u->s, left = p->ox + UI_INSET_TEXT * s, right = p->ox + (p->w - UI_INSET_TEXT) * s;
    float cy = p->oy + (y + PANEL_FOOTER * 0.5f) * s;
    int small_px = (int)lroundf(12.f * s);
    ui_separator(u, left, p->oy + y * s, right - left);
    if (ui_link(u, 1890 + kind, left, cy, L"Usage Settings\x2026", small_px, UI_LEFT)) {
        settings_open_group(GROUP_STATS);
        p->done = true;
    }
    bool on = *stat_flag(&app.cfg, kind);
    ui_draw_text(u->c, L"Menu bar", right - 42.f * s, cy, small_px, FW_NORMAL, u->th.text2, UI_RIGHT, 0.f);
    if (pswitch(u, 1895 + kind, right - 34.f * s, cy, on, true)) {
        Config c = app.cfg;
        bool *flag = stat_flag(&c, kind);
        *flag = !*flag;
        app_set_config(&c);
        settings_sync();
        u->again = true;
    }
}

static void process_icon(Ui *u, const wchar_t *path, float cx, float cy, int *budget)
{
    float size = 16.f * u->s;
    const Image *icon = path[0] ? launchpad_icon(path, size, budget, NULL) : NULL;
    if (icon) canvas_image(u->c, icon, cx - size*0.5f, cy - size*0.5f, size, 1.f, 1.f);
    else ui_draw_glyph(u->c, GL_APPWINDOW, cx, cy, (int)lroundf(size), u->th.text2);
}

static void draw_memory(Popup *p, Ui *u)
{
    float s = u->s, x = p->ox + 12.f * s, xr = p->ox + 306.f * s, oy = p->oy, w = 306.f * s;
    p->w = 330.f;
    if (header(u, p, L"Memory", 0, false, NULL)) { go(PANEL_STATS); return; }
    const Stats *t = &S.st;
    wchar_t used[24], total[24];
    swprintf(used, ARRAYSIZE(used), L"\x2013");
    swprintf(total, ARRAYSIZE(total), L"\x2013");
    if (t->valid && t->ram_total) { stats_size_text(t->ram_used, used, 24); stats_size_text(t->ram_total, total, 24); }
    int px = (int)lroundf(13.f * s);
    if (draw_format_button(u, p, 1881)) { go(PANEL_RAM_PREFS); return; }
    ui_card(u, x, oy + 56.f * s, w, 112.f * s);
    ui_draw_text(u->c, L"Physical memory", x + UI_PAD_CARD * s, oy + 73.f * s, px, FW_SEMIBOLD, u->th.text, UI_LEFT, 0);
    if (t->valid) stats_sparkline(u->c, x + UI_PAD_CARD * s, oy + 87.f * s, w - 2.f * UI_PAD_CARD * s, 30.f * s,
                            t->hist[STAT_RAM], t->nhist, 100.f, u->th.accent, s);
    meter(u, x + UI_PAD_CARD * s, oy + 125.f * s, w - 2.f * UI_PAD_CARD * s, t->valid ? t->pct[STAT_RAM] / 100.f : 0.f);
    ui_draw_text(u->c, used, x + UI_PAD_CARD * s, oy + 147.f * s, px, FW_SEMIBOLD, u->th.text, UI_LEFT, 0);
    ui_draw_text(u->c, total, xr, oy + 147.f * s, px, FW_NORMAL, u->th.text2, UI_RIGHT, 0);
    int prows = t->process_count ? (t->process_count < STAT_PROCESS_MAX ? t->process_count : STAT_PROCESS_MAX) : 1;
    float proc_h = 44.f + (float)prows * 22.f + 8.f;
    ui_card(u, x, oy + 176.f * s, w, proc_h * s);
    ui_draw_text(u->c, L"Top processes", x + UI_PAD_CARD * s, oy + 196.f * s, px, FW_SEMIBOLD, u->th.text, UI_LEFT, 0);
    ui_draw_text(u->c, L"Working set", xr, oy + 196.f * s, (int)lroundf(11.f * s), FW_MEDIUM, u->th.text2, UI_RIGHT, 0);
    int budget = STAT_PROCESS_MAX;
    for (int i = 0; i < t->process_count && i < STAT_PROCESS_MAX; i++) {
        float y = oy + (220.f + 22.f * (float)i) * s;
        stats_size_text(t->processes[i].bytes, used, 24);
        process_icon(u, t->processes[i].path, x + 20.f*s, y, &budget);
        ui_draw_text(u->c, t->processes[i].name, x + 36.f * s, y, px, FW_NORMAL, u->th.text, UI_LEFT, 172.f * s);
        ui_draw_text(u->c, used, xr, y, px, FW_SEMIBOLD, u->th.text, UI_RIGHT, 0);
    }
    if (!t->process_count)
        ui_draw_text(u->c, L"No readings yet", x + UI_PAD_CARD * s, oy + 226.f * s, px, FW_NORMAL, u->th.text2, UI_LEFT, 0);
    float last = 176.f + proc_h + UI_GAP;
    if (t->valid && t->dimm_count > 0) {
        ui_card(u, x, oy + last*s, w, (39.f + 23.f*(float)t->dimm_count)*s);
        ui_draw_text(u->c, L"Memory modules", x + UI_PAD_CARD*s, oy + (last+18.f)*s, px, FW_SEMIBOLD, u->th.text, UI_LEFT, 0);
        for (int i = 0; i < t->dimm_count && i < STAT_DIMM_MAX; i++) {
            const MemoryDevice *d = &t->dimms[i];
            float y = oy + (last+40.f+23.f*(float)i)*s;
            wchar_t label[76], info[50];
            if (d->locator[0] || d->vendor[0])
                swprintf(label, ARRAYSIZE(label), L"%hs%ls%hs", d->locator,
                         d->locator[0] && d->vendor[0] ? L"  " : L"", d->vendor);
            else swprintf(label, ARRAYSIZE(label), L"Module %d", i+1);
            if (d->bytes) stats_size_text(d->bytes, used, 24); else wcscpy(used, L"Unknown");
            if (d->speed) swprintf(info, ARRAYSIZE(info), L"%ls  %u MT/s", used, d->speed);
            else wcscpy(info, used);
            ui_draw_text(u->c, label, x+UI_PAD_CARD*s, y, px, FW_NORMAL, u->th.text, UI_LEFT, 145.f*s);
            ui_draw_text(u->c, info, xr, y, (int)lroundf(12.f*s), FW_SEMIBOLD, u->th.text, UI_RIGHT, 0);
        }
        last += 39.f + 23.f*(float)t->dimm_count + UI_GAP;
    }
    stats_metric_footer(u, p, STAT_RAM, last);
    p->h = last + PANEL_FOOTER;
}

static void draw_cpu(Popup *p, Ui *u)
{
    float s = u->s, x = p->ox + 12.f*s, y = p->oy, w = 306.f*s, end = x+w-UI_PAD_CARD*s;
    p->w = 330.f;
    if (header(u, p, L"Processor", 0, false, NULL)) { go(PANEL_STATS); return; }
    if (draw_format_button(u, p, 1880)) { go(PANEL_CPU_PREFS); return; }
    const Stats *t = &S.st;
    float total = t->valid ? t->pct[STAT_CPU] : -1.f;
    wchar_t usage[20] = L"\x2014";
    if (total >= 0.f) swprintf(usage, ARRAYSIZE(usage), L"%.0f%%", total);
    int px = (int)lroundf(12.f*s);
    ui_card(u, x, y + 56.f*s, w, 104.f*s);
    ui_draw_text(u->c, t->cpu_name[0] ? t->cpu_name : L"CPU usage", x + UI_PAD_CARD*s, y + 75.f*s, px,
                 FW_SEMIBOLD, u->th.text, UI_LEFT, w - 2.f*UI_PAD_CARD*s);
    stats_sparkline(u->c, x + UI_PAD_CARD*s, y + 90.f*s, w - 2.f*UI_PAD_CARD*s, 35.f*s, t->hist[STAT_CPU],
                    t->valid ? t->nhist : 0, 100.f, panel_load_color(total, u->th.accent), s);
    ui_draw_text(u->c, L"Total usage", x + UI_PAD_CARD*s, y + 142.f*s, px, FW_NORMAL, u->th.text2, UI_LEFT, 0);
    ui_draw_text(u->c, usage, end, y + 142.f*s, px, FW_SEMIBOLD, u->th.text, UI_RIGHT, 0);
    int prows = t->cpu_process_count ? t->cpu_process_count : 1;
    float proc_h = 40.f + (float)prows * 21.f + 8.f;
    ui_card(u, x, y + 168.f*s, w, proc_h*s);
    ui_draw_text(u->c, L"Top processes", x + UI_PAD_CARD*s, y + 186.f*s, px, FW_SEMIBOLD, u->th.text, UI_LEFT, 0);
    ui_draw_text(u->c, L"CPU usage", end, y + 186.f*s, px, FW_NORMAL, u->th.text2, UI_RIGHT, 0);
    int budget = STAT_PROCESS_MAX;
    for (int i = 0; i < t->cpu_process_count; i++) {
        const ProcessCpu *p = &t->cpu_processes[i];
        float cy = y + (207.f + 21.f*(float)i)*s;
        process_icon(u, p->path, x + 20.f*s, cy, &budget);
        ui_draw_text(u->c, p->name, x + 36.f*s, cy, px, FW_NORMAL, u->th.text, UI_LEFT, 184.f*s);
        swprintf(usage, ARRAYSIZE(usage), L"%.1f%%", p->pct);
        ui_draw_text(u->c, usage, end, cy, px, FW_SEMIBOLD, u->th.text, UI_RIGHT, 0);
    }
    if (!t->cpu_process_count)
        ui_draw_text(u->c, t->cpu_process_ready ? L"No active process readings" : L"Sampling processes…",
                     x + UI_PAD_CARD*s, y + 217.f*s, px, FW_NORMAL, u->th.text2, UI_LEFT, 0);
    float thread_top = 168.f + proc_h + UI_GAP;
    int pages = (t->cpu_thread_count + 15)/16;
    if (S.cpu_thread_page >= pages) S.cpu_thread_page = 0;
    int first = S.cpu_thread_page*16, n = t->cpu_thread_count - first;
    if (n > 16) n = 16;
    int expected = (int)GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    if (expected > 16) expected = 16;
    int rows = n ? (n + 1)/2 : expected > 0 ? (expected + 1)/2 : 1;
    float block = 39.f + (float)rows*21.f + (pages > 1 ? 28.f : 0.f);
    ui_card(u, x, y + thread_top*s, w, block*s);
    ui_draw_text(u->c, L"Logical processors", x + UI_PAD_CARD*s, y + (thread_top + 19.f)*s,
                 px, FW_SEMIBOLD, u->th.text, UI_LEFT, 0);
    if (!n) ui_draw_text(u->c, L"Waiting for Windows counters", x + UI_PAD_CARD*s, y + (thread_top + 46.f)*s,
                         px, FW_NORMAL, u->th.text2, UI_LEFT, 0);
    for (int i = 0; i < n; i++) {
        float bx = x + (UI_PAD_CARD + (i%2)*152.f)*s, cy = y + (thread_top + 42.f + (i/2)*21.f)*s;
        wchar_t label[22];
        const CpuThreadSample *thread = &t->cpu_threads[first+i];
        swprintf(label, ARRAYSIZE(label), L"%u:%u", thread->group, thread->index);
        ui_draw_text(u->c, label, bx, cy, (int)lroundf(10.f*s), FW_NORMAL, u->th.text2, UI_LEFT, 29.f*s);
        meter(u, bx + 31.f*s, cy - 2.5f*s, 57.f*s, thread->pct/100.f);
        swprintf(usage, ARRAYSIZE(usage), L"%.0f%%", thread->pct);
        ui_draw_text(u->c, usage, bx + 130.f*s, cy, px, FW_SEMIBOLD, u->th.text, UI_RIGHT, 0);
    }
    if (pages > 1) {
        float cy = y + (thread_top + block - 32.f)*s;
        if (ui_row(u, 1882, x + UI_GAP_TIGHT*s, cy, 103.f*s, UI_ROW*s, NULL, L"Previous", NULL,
                   false, S.cpu_thread_page > 0, false)) { S.cpu_thread_page--; u->again = true; }
        if (ui_row(u, 1883, end - 79.f*s, cy, 87.f*s, UI_ROW*s, NULL, L"Next", NULL,
                   false, S.cpu_thread_page + 1 < pages, false)) { S.cpu_thread_page++; u->again = true; }
    }
    float last = thread_top + block + UI_GAP;
    stats_metric_footer(u, p, STAT_CPU, last);
    p->h = last + PANEL_FOOTER;
}

static void celsius_text(int celsius, wchar_t *out, int cap)
{
    if (celsius >= 0) swprintf(out, cap, L"%d\x00B0" L"C", celsius);
    else wcscpy(out, L"\x2014");
}

static void marketing_size_text(unsigned long long bytes, wchar_t *out, int cap)
{
    double g = (double)bytes / 1e9;
    if (g >= 1000.0) swprintf(out, cap, L"%.3g TB", g / 1000.0);
    else swprintf(out, cap, L"%.0f GB", g);
}

static void draw_value_row(Ui *u, float x, float end, float y, const wchar_t *label, const wchar_t *value)
{
    int px = (int)lroundf(12.f*u->s);
    ui_draw_text(u->c, label, x, y, px, FW_NORMAL, u->th.text2, UI_LEFT, 0);
    ui_draw_text(u->c, value, end, y, px, FW_SEMIBOLD, u->th.text, UI_RIGHT, 0);
}

static void draw_gpu(Popup *p, Ui *u)
{
    float s = u->s, x = p->ox + 12.f*s, y = p->oy, w = 306.f*s, end = x+w-UI_PAD_CARD*s;
    p->w = 330.f;
    if (header(u, p, L"Graphics", 0, false, NULL)) { go(PANEL_STATS); return; }
    if (draw_format_button(u, p, 1884)) { go(PANEL_GPU_PREFS); return; }
    const Stats *t = &S.st;
    float total = t->valid ? t->pct[STAT_GPU] : -1.f;
    wchar_t text[48] = L"\x2014";
    int px = (int)lroundf(12.f*s);
    if (total >= 0.f) swprintf(text, ARRAYSIZE(text), L"%.0f%%", total);
    ui_card(u, x, y + 56.f*s, w, 104.f*s);
    ui_draw_text(u->c, t->gpu_name[0] ? t->gpu_name : L"GPU usage", x + UI_PAD_CARD*s, y + 75.f*s, px,
                 FW_SEMIBOLD, u->th.text, UI_LEFT, w - 2.f*UI_PAD_CARD*s);
    stats_sparkline(u->c, x + UI_PAD_CARD*s, y + 90.f*s, w - 2.f*UI_PAD_CARD*s, 35.f*s, t->hist[STAT_GPU],
                    t->valid ? t->nhist : 0, 100.f, panel_load_color(total, u->th.accent), s);
    draw_value_row(u, x + UI_PAD_CARD*s, end, y + 142.f*s, L"Total usage", text);

    float top = 168.f;
    bool has_vram = t->vram_total > 0;
    ui_card(u, x, y + top*s, w, (has_vram ? 80.f : 40.f)*s);
    float row = top + 20.f;
    if (has_vram) {
        wchar_t used[24], cap[24];
        stats_size_text(t->vram_used, used, 24);
        stats_size_text(t->vram_total, cap, 24);
        swprintf(text, ARRAYSIZE(text), L"%ls / %ls", used, cap);
        draw_value_row(u, x + UI_PAD_CARD*s, end, y + row*s, L"Video memory", text);
        meter(u, x + UI_PAD_CARD*s, y + (row + 12.f)*s, w - 2.f*UI_PAD_CARD*s, (float)((double)t->vram_used / (double)t->vram_total));
        row += 40.f;
    }
    celsius_text(t->gpu_celsius, text, ARRAYSIZE(text));
    draw_value_row(u, x + UI_PAD_CARD*s, end, y + row*s, L"Temperature", text);
    top += (has_vram ? 80.f : 40.f) + UI_GAP;

    ui_card(u, x, y + top*s, w, (35.f + 21.f*STAT_GPU_ENGINES)*s);
    ui_draw_text(u->c, L"Engines", x + UI_PAD_CARD*s, y + (top + 19.f)*s, px, FW_SEMIBOLD, u->th.text, UI_LEFT, 0);
    for (int i = 0; i < STAT_GPU_ENGINES; i++) {
        const GpuEngineSample *e = &t->gpu_engines[i];
        float cy = y + (top + 42.f + 21.f*(float)i)*s;
        static const wchar_t *const fallback[STAT_GPU_ENGINES] = { L"3D", L"Copy", L"Video decode", L"Video encode" };
        ui_draw_text(u->c, e->label ? e->label : fallback[i], x + UI_PAD_CARD*s, cy, px, FW_NORMAL, u->th.text2, UI_LEFT, 90.f*s);
        meter(u, x + 112.f*s, cy - 2.5f*s, 130.f*s, e->pct/100.f);
        swprintf(text, ARRAYSIZE(text), L"%.0f%%", e->pct);
        ui_draw_text(u->c, text, end, cy, px, FW_SEMIBOLD, u->th.text, UI_RIGHT, 0);
    }
    top += 35.f + 21.f*STAT_GPU_ENGINES + UI_GAP;

    int prows = t->gpu_process_count ? t->gpu_process_count : 1;
    float proc_h = 40.f + (float)prows * 21.f + 8.f;
    ui_card(u, x, y + top*s, w, proc_h*s);
    ui_draw_text(u->c, L"Top processes", x + UI_PAD_CARD*s, y + (top + 19.f)*s, px, FW_SEMIBOLD, u->th.text, UI_LEFT, 0);
    ui_draw_text(u->c, L"GPU usage", end, y + (top + 19.f)*s, px, FW_NORMAL, u->th.text2, UI_RIGHT, 0);
    int budget = STAT_PROCESS_MAX;
    for (int i = 0; i < t->gpu_process_count; i++) {
        const ProcessCpu *g = &t->gpu_processes[i];
        float cy = y + (top + 40.f + 21.f*(float)i)*s;
        process_icon(u, g->path, x + 20.f*s, cy, &budget);
        ui_draw_text(u->c, g->name, x + 36.f*s, cy, px, FW_NORMAL, u->th.text, UI_LEFT, 184.f*s);
        swprintf(text, ARRAYSIZE(text), L"%.1f%%", g->pct);
        ui_draw_text(u->c, text, end, cy, px, FW_SEMIBOLD, u->th.text, UI_RIGHT, 0);
    }
    if (!t->gpu_process_count)
        ui_draw_text(u->c, L"No active graphics processes", x + UI_PAD_CARD*s, y + (top + 50.f)*s, px, FW_NORMAL,
                     u->th.text2, UI_LEFT, 0);
    float last = top + proc_h + UI_GAP;
    stats_metric_footer(u, p, STAT_GPU, last);
    p->h = last + PANEL_FOOTER;
}

static void draw_disk(Popup *p, Ui *u)
{
    float s = u->s, x = p->ox + 12.f*s, y = p->oy, w = 306.f*s, end = x+w-UI_PAD_CARD*s;
    p->w = 330.f;
    if (header(u, p, L"Storage", 0, false, NULL)) { go(PANEL_STATS); return; }
    if (draw_format_button(u, p, 1885)) { go(PANEL_DISK_PREFS); return; }
    const Stats *t = &S.st;
    float total = t->valid ? t->pct[STAT_DISK] : -1.f;
    wchar_t text[96] = L"\x2014";
    int px = (int)lroundf(12.f*s);
    if (total >= 0.f) swprintf(text, ARRAYSIZE(text), L"%.0f%%", total);
    ui_card(u, x, y + 56.f*s, w, 104.f*s);
    ui_draw_text(u->c, L"Disk activity", x + UI_PAD_CARD*s, y + 75.f*s, px, FW_SEMIBOLD, u->th.text, UI_LEFT, 0);
    stats_sparkline(u->c, x + UI_PAD_CARD*s, y + 90.f*s, w - 2.f*UI_PAD_CARD*s, 35.f*s, t->hist[STAT_DISK],
                    t->valid ? t->nhist : 0, 100.f, panel_load_color(total, u->th.accent), s);
    draw_value_row(u, x + UI_PAD_CARD*s, end, y + 142.f*s, L"Busy time", text);

    float top = 168.f;
    for (int i = 0; i < t->disk_count; i++) {
        const DiskInfo *d = &t->disks[i];
        ui_card(u, x, y + top*s, w, 148.f*s);
        wchar_t used[24], cap[24], rate[24], rate2[24];
        ui_draw_text(u->c, d->model[0] ? d->model : L"Disk", x + UI_PAD_CARD*s, y + (top + 19.f)*s, px,
                     FW_SEMIBOLD, u->th.text, UI_LEFT, w - 2.f*UI_PAD_CARD*s);
        marketing_size_text(d->size, cap, 24);
        swprintf(text, ARRAYSIZE(text), L"Disk %d  \x00B7  %ls  \x00B7  %ls  \x00B7  %ls%ls%ls", d->number,
                 d->bus[0] ? d->bus : L"Disk", d->kind[0] ? d->kind : L"Drive", cap,
                 d->letters[0] ? L"  \x00B7  " : L"", d->letters);
        ui_draw_text(u->c, text, x + UI_PAD_CARD*s, y + (top + 37.f)*s, (int)lroundf(11.f*s), FW_NORMAL,
                     u->th.text2, UI_LEFT, w - 2.f*UI_PAD_CARD*s);
        float fraction = d->total ? (float)((double)d->used / (double)d->total) : 0.f;
        meter(u, x + UI_PAD_CARD*s, y + (top + 52.f)*s, w - 2.f*UI_PAD_CARD*s, fraction);
        if (d->total) {
            stats_size_text(d->used, used, 24);
            stats_size_text(d->total, cap, 24);
            swprintf(text, ARRAYSIZE(text), L"%ls used of %ls", used, cap);
        } else wcscpy(text, L"No mounted volumes");
        ui_draw_text(u->c, text, x + UI_PAD_CARD*s, y + (top + 72.f)*s, px, FW_NORMAL, u->th.text, UI_LEFT, w - 2.f*UI_PAD_CARD*s);
        stats_rate_text(d->read_bps, rate, 24);
        stats_rate_text(d->write_bps, rate2, 24);
        swprintf(text, ARRAYSIZE(text), L"%ls  /  %ls", rate, rate2);
        draw_value_row(u, x + UI_PAD_CARD*s, end, y + (top + 93.f)*s, L"Read / Write", text);
        swprintf(text, ARRAYSIZE(text), L"%.0f%%", d->busy);
        draw_value_row(u, x + UI_PAD_CARD*s, end, y + (top + 113.f)*s, L"Busy time", text);
        celsius_text(d->celsius, text, ARRAYSIZE(text));
        draw_value_row(u, x + UI_PAD_CARD*s, end, y + (top + 133.f)*s, L"Temperature", text);
        top += 148.f + UI_GAP;
    }
    if (!t->disk_count) {
        ui_card(u, x, y + top*s, w, 44.f*s);
        ui_draw_text(u->c, L"Reading drives\x2026", x + UI_PAD_CARD*s, y + (top + 22.f)*s, px, FW_NORMAL, u->th.text2, UI_LEFT, 0);
        top += 44.f + UI_GAP;
    }
    if (ui_row(u, 980, x, y + top * s, w, UI_ROW * s, GL_DISK, L"Analyze Disk Space\x2026", NULL, false, true, false)) {
        S.open_disk_usage = true;
        p->done = true;
        return;
    }
    top += UI_ROW + UI_GAP;
    stats_metric_footer(u, p, STAT_DISK, top);
    p->h = top + PANEL_FOOTER;
}

static void draw_thermals(Popup *p, Ui *u)
{
    float s = u->s, x = p->ox + 12.f * s, w = 306.f * s, oy = p->oy;
    p->w = 330.f;
    if (header(u, p, L"Temperatures", 0, false, NULL)) { go(PANEL_STATS); return; }
    const Stats *t = &S.st;
    int px = (int)lroundf(13.f * s);
    ui_card(u, x, oy + 56.f * s, w, 92.f * s);
    ui_draw_text(u->c, L"Processor", x + UI_PAD_CARD * s, oy + 73.f * s, px, FW_SEMIBOLD, u->th.text, UI_LEFT, 0);
    if (t->valid) stats_sparkline(u->c, x + UI_PAD_CARD * s, oy + 86.f * s, w - 2.f * UI_PAD_CARD * s, 24.f * s,
                            t->hist[STAT_CPU], t->nhist, 100.f, u->th.accent, s);
    ui_draw_text(u->c, L"CPU temperature sensor unavailable", x + UI_PAD_CARD * s, oy + 129.f * s,
                 (int)lroundf(11.f * s), FW_NORMAL, u->th.text2, UI_LEFT, w - 2.f * UI_PAD_CARD * s);
    ui_card(u, x, oy + 156.f * s, w, 54.f * s);
    wchar_t temp[32];
    if (t->valid && t->gpu_celsius >= 0) swprintf(temp, ARRAYSIZE(temp), L"%d \x00B0" L"C", t->gpu_celsius);
    else wcscpy(temp, L"Unavailable");
    ui_draw_text(u->c, L"GPU Core", x + UI_PAD_CARD * s, oy + 183.f * s, px, FW_SEMIBOLD, u->th.text, UI_LEFT, 0);
    ui_draw_text(u->c, temp, x + w - UI_PAD_CARD * s, oy + 183.f * s, px, FW_SEMIBOLD, u->th.text, UI_RIGHT, 0);
    p->h = 222.f;
}

int stats_panel_for(int kind)
{
    switch (kind) {
    case STAT_CPU: return PANEL_CPU;
    case STAT_RAM: return PANEL_MEMORY;
    case STAT_GPU: return PANEL_GPU;
    case STAT_DISK: return PANEL_DISK;
    default: return PANEL_STATS;
    }
}

static int prefs_parent(int view)
{
    switch (view) {
    case PANEL_CPU_PREFS: return PANEL_CPU;
    case PANEL_RAM_PREFS: return PANEL_MEMORY;
    case PANEL_GPU_PREFS: return PANEL_GPU;
    case PANEL_DISK_PREFS: return PANEL_DISK;
    default: return PANEL_STATS;
    }
}

static void draw_metric(Popup *p, Ui *u, int kind)
{
    float s = u->s, x = p->ox, y = p->oy;
    p->w = 330.f;
    const wchar_t *title = kind == STAT_CPU ? L"Processor" : kind == STAT_GPU ? L"Graphics" : kind == STAT_RAM ? L"Memory" : L"Storage";
    if (header(u, p, title, 0, false, NULL)) {
        go(prefs_parent(S.view));
        return;
    }
    const Stats *st = &S.st;
    float v = st->valid ? st->pct[kind] : -1.f;
    wchar_t value[24] = L"\x2014";
    if (v >= 0.f) swprintf(value, ARRAYSIZE(value), L"%.0f%%", v);
    ui_card(u, x + 12.f*s, y + PANEL_TOP*s, 306.f*s, 84.f*s);
    ui_draw_text(u->c, value, x + 24.f*s, y + 77.f*s, (int)lroundf(19.f*s),
                 FW_SEMIBOLD, u->th.text, UI_LEFT, 0);
    stats_sparkline(u->c, x + 24.f*s, y + 98.f*s, 282.f*s, 28.f*s,
                    st->hist[kind], st->valid ? st->nhist : 0, 100.f, panel_load_color(v, u->th.accent), s);
    Config c = app.cfg;
    bool changed = false;
    static const wchar_t *const modes[] = { L"Default", L"Percent", L"Amount", L"Percent and amount",
                                            L"Bar", L"Percent in meter", L"History graph" };
    ui_draw_text(u->c, L"Menu bar display", x + UI_INSET_TEXT*s, y + 153.f*s, (int)lroundf(11.f*s),
                 FW_SEMIBOLD, u->th.text2, UI_LEFT, 0);
    for (int i = 0; i < (int)ARRAYSIZE(modes); i++) {
        if (ui_row(u, 1750 + i, x + UI_INSET_ROW*s, y + (164.f + UI_ROW*(float)i)*s, 314.f*s, UI_ROW*s,
                   NULL, modes[i], c.st_display[kind] == i ? L"Selected" : NULL, false, true, false)) {
            c.st_display[kind] = i;
            changed = true;
        }
    }
    p->h = 368.f;
    if (kind == STAT_CPU || kind == STAT_RAM) {
        static const wchar_t *const markers[] = { L"Label", L"Icon", L"Both" };
        ui_separator(u, x + UI_INSET_TEXT*s, y + 364.f*s, 298.f*s);
        ui_section(u, x + UI_INSET_TEXT*s, y + 380.f*s, L"Menu bar label");
        for (int i = 0; i < (int)ARRAYSIZE(markers); i++) {
            if (ui_row(u, 1764 + i, x + (UI_INSET_ROW + 105.f*i)*s, y + 392.f*s, 102.f*s, UI_ROW*s,
                       NULL, markers[i], NULL, c.st_marker[kind] == i, true, false)) {
                c.st_marker[kind] = i;
                changed = true;
            }
        }
        p->h = 428.f;
    }
    if (kind == STAT_GPU && stats_has_nv()) {
        wchar_t temp[24] = L"Unavailable";
        if (st->valid && st->gpu_celsius >= 0)
            swprintf(temp, ARRAYSIZE(temp), L"%d°C", st->gpu_celsius);
        ui_draw_text(u->c, L"Show GPU temperature", x + UI_INSET_TEXT*s, y + 377.f*s,
                     (int)lroundf(12.f*s), FW_SEMIBOLD, u->th.text, UI_LEFT, 0);
        ui_draw_text(u->c, temp, x + UI_INSET_TEXT*s, y + 398.f*s,
                     (int)lroundf(11.f*s), FW_NORMAL, u->th.text2, UI_LEFT, 0);
        if (pswitch(u, 1760, x + 280.f*s, y + 376.f*s, c.st_gpu_temp, true)) {
            c.st_gpu_temp = !c.st_gpu_temp;
            changed = true;
        }
        p->h = 418.f;
    } else if (kind == STAT_CPU || kind == STAT_DISK || kind == STAT_GPU) {
        ui_draw_text(u->c, L"Temperature sensor not available", x + UI_INSET_TEXT*s, y + (p->h + 8.f)*s,
                     (int)lroundf(11.f*s), FW_NORMAL, u->th.text2, UI_LEFT, 0);
        p->h += 28.f;
    }
    if (changed) { app_set_config(&c); settings_sync(); u->again = true; }
    stats_metric_footer(u, p, kind, p->h);
    p->h += PANEL_FOOTER;
}

static void draw_stats(Popup *p, Ui *u)
{
    float s = u->s, W = 330.f, ox = p->ox, oy = p->oy;
    p->w = W;
    bool flip = false;
    if (header(u, p, L"Activity", 1703, app.cfg.st_menubar, &flip)) { go(PANEL_CONTROL); return; }
    if (flip) {
        Config c = app.cfg;
        c.st_menubar = !c.st_menubar;
        app_set_config(&c);
        settings_sync();
        u->again = true;
    }
    const Stats *t = &S.st;
    float y = PANEL_TOP;
    if (ui_row(u, 1701, ox + UI_INSET_ROW*s, oy + y*s, 153.f*s, UI_ROW*s, GL_MEMORY, L"Memory", L">", false, true, false)) {
        go(PANEL_MEMORY); return;
    }
    if (ui_row(u, 1702, ox + 169.f*s, oy + y*s, 153.f*s, UI_ROW*s, NULL, L"Temperatures", L">", false, true, false)) {
        go(PANEL_THERMALS); return;
    }
    y += UI_ROW + UI_GAP;
    if (!t->valid) {
        ui_draw_text(u->c, L"Reading\x2026", ox + UI_INSET_TEXT * s, oy + (y + 14.f) * s, (int)lroundf(12.f * s), FW_NORMAL, u->th.text2, UI_LEFT, 0.f);
        p->h = y + 40.f;
        return;
    }
    static const wchar_t *const names[STAT_COUNT] = { L"Processor", L"Memory", L"Graphics", L"Disk" };
    const wchar_t *glyphs[STAT_COUNT] = { GL_CPU, GL_MEMORY, GL_GPU, GL_DISK };
    for (int k = 0; k < STAT_COUNT; k++) {
        float v = t->pct[k];
        wchar_t detail[160], a[24], b2[24], pct[16];
        detail[0] = 0;
        if (k == STAT_CPU) swprintf(detail, 160, L"%ls%ls%d threads", t->cpu_name, t->cpu_name[0] ? L" \x00B7 " : L"", t->cores);
        else if (k == STAT_RAM) { stats_size_text(t->ram_used, a, 24); stats_size_text(t->ram_total, b2, 24); swprintf(detail, 160, L"%ls of %ls in use", a, b2); }
        else if (k == STAT_GPU) wcscpy(detail, t->gpu_name[0] ? t->gpu_name : L"Graphics card");
        else { stats_size_text(t->disk_free, a, 24); stats_size_text(t->disk_total, b2, 24); swprintf(detail, 160, L"%ls free of %ls", a, b2); }
        if (v >= 0.f) swprintf(pct, 16, L"%.0f%%", v); else wcscpy(pct, L"\x2013");
        Rgba lc = panel_load_color(v, u->th.accent);
        ui_card(u, ox + 12.f * s, oy + y * s, (W - 24.f) * s, 74.f * s);
        if (ui_row(u, 1770 + k, ox + 12.f*s, oy + y*s, (W - 24.f)*s, 74.f*s,
                   NULL, L"", NULL, false, true, false)) { go(stats_panel_for(k)); return; }
        ui_draw_glyph(u->c, glyphs[k], ox + 32.f * s, oy + (y + 20.f) * s, (int)lroundf(17.f * s), u->th.text2);
        ui_draw_text(u->c, names[k], ox + 48.f * s, oy + (y + 20.f) * s, (int)lroundf(12.5f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, 0.f);
        ui_draw_text(u->c, pct, ox + (W - 24.f) * s, oy + (y + 21.f) * s, (int)lroundf(16.f * s), FW_SEMIBOLD, lc, UI_RIGHT, 0.f);
        ui_draw_text(u->c, detail, ox + 24.f * s, oy + (y + 40.f) * s, (int)lroundf(10.5f * s), FW_NORMAL, u->th.text2, UI_LEFT, (W - 48.f) * s);
        stats_sparkline(u->c, ox + 24.f * s, oy + (y + 50.f) * s, (W - 48.f) * s, 16.f * s, t->hist[k], t->nhist, 100.f, lc, s);
        y += 74.f + UI_GAP;
    }
    {
        float maxv = 1024.f;
        float down[STAT_HISTORY], up[STAT_HISTORY];
        for (int i = 0; i < STAT_HISTORY; i++) {
            down[i] = (float)t->net_hist_down[i];
            up[i] = (float)t->net_hist_up[i];
            if (down[i] > maxv) maxv = down[i];
            if (up[i] > maxv) maxv = up[i];
        }
        wchar_t d[24], up_t[24], line[64];
        stats_rate_text(t->net_down, d, 24);
        stats_rate_text(t->net_up, up_t, 24);
        ui_card(u, ox + 12.f * s, oy + y * s, (W - 24.f) * s, 74.f * s);
        ui_draw_glyph(u->c, S.net.kind == NET_WIFI ? GL_WIFI : GL_ETHERNET, ox + 32.f * s, oy + (y + 20.f) * s, (int)lroundf(17.f * s), u->th.text2);
        ui_draw_text(u->c, L"Network", ox + 48.f * s, oy + (y + 20.f) * s, (int)lroundf(12.5f * s), FW_SEMIBOLD, u->th.text, UI_LEFT, 0.f);
        swprintf(line, 64, L"\x2193 %ls   \x2191 %ls", d, up_t);
        ui_draw_text(u->c, line, ox + (W - 24.f) * s, oy + (y + 21.f) * s, (int)lroundf(12.f * s), FW_SEMIBOLD, u->th.text, UI_RIGHT, 0.f);
        ui_draw_text(u->c, S.net.name[0] ? S.net.name : L"Not connected", ox + 24.f * s, oy + (y + 40.f) * s, (int)lroundf(10.5f * s),
                     FW_NORMAL, u->th.text2, UI_LEFT, (W - 48.f) * s);
        Rgba blue = u->th.accent, purple = col4(0.69f, 0.32f, 0.87f, 1.f);
        stats_sparkline(u->c, ox + 24.f * s, oy + (y + 50.f) * s, (W - 48.f) * s, 16.f * s, down, t->nhist, maxv, blue, s);
        Rgba none = { 0, 0, 0, 0 };
        (void)none;
        for (int i = STAT_HISTORY - t->nhist; i < STAT_HISTORY; i++) {
            float k = up[i] / maxv, bw = (W - 48.f) * s / (float)STAT_HISTORY;
            if (k <= 0.f) continue;
            float yy = oy + (y + 50.f + 16.f - 1.f) * s - k * 14.f * s;
            canvas_fill_rect(u->c, ox + 24.f * s + (float)i * bw, yy, bw + 0.5f, fmaxf(1.f, 1.5f * s), purple);
        }
        y += 74.f + UI_GAP;
    }
    {
        float left = ox + UI_INSET_TEXT * s, right = ox + (W - UI_INSET_TEXT) * s;
        float cy = oy + (y + PANEL_FOOTER * 0.5f) * s;
        int small_px = (int)lroundf(12.f * s);
        ui_separator(u, left, oy + y * s, right - left);
        if (ui_link(u, 1700, left, cy, L"Task Manager\x2026", small_px, UI_LEFT)) {
            open_task_manager();
            p->done = true;
        }
        if (ui_link(u, 1704, right, cy, L"Usage Settings\x2026", small_px, UI_RIGHT)) {
            settings_open_group(GROUP_STATS);
            p->done = true;
        }
    }
    p->h = y + PANEL_FOOTER;
}


static void usage_window_title(const AiUsageWindow *window, wchar_t out[32])
{
    int minutes = window->minutes;
    if (!minutes) wcscpy(out, L"Usage limit");
    else if (minutes % 1440 == 0) swprintf(out, 32, L"%d-day limit", minutes / 1440);
    else if (minutes % 60 == 0) swprintf(out, 32, L"%d-hour limit", minutes / 60);
    else swprintf(out, 32, L"%d-minute limit", minutes);
}

static void usage_reset_text(int64_t seconds, wchar_t out[48])
{
    long long minutes = (seconds + 59) / 60;
    if (minutes >= 1440) swprintf(out, 48, L"Resets in %lldd %lldh", minutes / 1440, minutes % 1440 / 60);
    else if (minutes >= 60) swprintf(out, 48, L"Resets in %lldh %lldm", minutes / 60, minutes % 60);
    else swprintf(out, 48, L"Resets in %lldm", minutes);
}

static void draw_usage_window(Ui *u, const AiUsageWindow *window, int64_t observed, int64_t now, float x, float y, float width)
{
    float s = u->s, right = x + width;
    int caption_px = (int)lroundf(10.5f*s), body = (int)lroundf(12.f*s);
    bool expired = !ai_quota_fresh(observed, window->reset_at, now);
    wchar_t title[32], percent[12], usage[24], reset[48];
    usage_window_title(window, title);
    double remaining = 100.0 - window->used;
    ai_usage_percent(expired ? -1.0 : remaining, percent, ARRAYSIZE(percent));
    swprintf(usage, ARRAYSIZE(usage), expired ? L"%ls" : L"%ls left", percent);
    if (expired) {
        wcscpy(reset, L"Waiting for a new reading");
    } else {
        if (window->reset_at) usage_reset_text(window->reset_at - now, reset);
        else wcscpy(reset, L"Reset time unavailable");
    }
    Rgba fill = panel_load_color((float)window->used, u->th.accent);
    ui_draw_text(u->c, title, x, y, body, FW_MEDIUM, u->th.text, UI_LEFT, width*0.6f);
    ui_draw_text(u->c, usage, right, y, body, FW_SEMIBOLD, expired ? u->th.text3 : u->th.text, UI_RIGHT, width*0.4f);
    canvas_rrect(u->c, x, y+10.f*s, width, 4.f*s, 2.f*s, u->th.track, u->th.track, 0.f);
    float bar = width*(float)(remaining/100.0);
    if (!expired && bar >= 1.f)
        canvas_rrect(u->c, x, y+10.f*s, bar, 4.f*s, fminf(2.f*s, bar*0.5f), fill, fill, 0.f);
    ui_draw_text(u->c, reset, x, y+23.f*s, caption_px, FW_NORMAL, u->th.text2, UI_LEFT, width);
}

void panel_ai_icon(Canvas *c, const AiUsageProvider *provider, int kind, float cx, float cy, float size, Rgba color)
{
    if (provider->have_icon) {
        Image icon = {AI_ICON_SIDE, AI_ICON_SIDE, (uint32_t *)provider->icon};
        canvas_image(c, &icon, cx-size*.5f, cy-size*.5f, size, 1.f, 1.f);
        return;
    }
    ui_draw_glyph(c, kind == 0 ? GL_CODE : GL_SPARKLE, cx, cy, (int)lroundf(size*.86f), color);
}

static float draw_usage_provider(Popup *p, Ui *u, const AiUsage *usage, int index, int64_t now, float y)
{
    const AiUsageProvider *provider = &usage->provider[index];
    const wchar_t *source = L"Last reading";
    if (ai_usage_remaining(provider, now) >= 0.0) {
        if (index == 0 && usage->codex == AI_CODEX_READY) source = L"Live account";
        if (index == 1) source = L"Status line";
        if (index > 1) source = L"Imported";
    }
    float s = u->s, x = p->ox + 12.f*s, top = p->oy + y*s, width = (p->w-24.f)*s;
    float height = provider->windows ? 43.f + 40.f*(float)provider->windows : 63.f;
    if (index == 1) height += provider->windows ? 25.f : 43.f;
    ui_card(u, x, top, width, height*s);
    int body = (int)lroundf(13.f*s), caption_px = (int)lroundf(10.5f*s);
    float left = x + UI_PAD_CARD*s, right = x + width - UI_PAD_CARD*s;
    panel_ai_icon(u->c, provider, index, left+8.f*s, top+19.f*s, 16.f*s, u->th.text2);
    ui_draw_text(u->c, provider->name, left+23.f*s, top+19.f*s, body, FW_SEMIBOLD, u->th.text, UI_LEFT, width-128.f*s);
    if (provider->windows) {
        ui_draw_text(u->c, source, right, top+19.f*s, caption_px, FW_MEDIUM, u->th.text2, UI_RIGHT, 0.f);
        for (int i = 0; i < provider->windows; i++)
            draw_usage_window(u, &provider->window[i], provider->observed_at, now, left, top+(41.f+40.f*(float)i)*s, right-left);
    } else {
        const wchar_t *message;
        if (index >= AI_PROVIDER_GROK) message = L"No verified usage reading";
        else if (index == AI_PROVIDER_CLAUDE) message = L"Claude Code hasn’t sent quota data yet";
        else if (usage->codex == AI_CODEX_MANUAL) message = L"Press refresh to connect the installed CLI";
        else if (usage->codex == AI_CODEX_MISSING) message = L"Codex CLI unavailable";
        else if (usage->busy) message = L"Reading account limits…";
        else message = L"Account limits unavailable";
        ui_draw_text(u->c, message, left, top+42.f*s, body, FW_NORMAL, u->th.text2, UI_LEFT, right-left);
        if (index == 1)
            ui_draw_text(u->c, L"Use a signed-in Claude Code session to get a reading.",
                         left, top+60.f*s, caption_px, FW_NORMAL, u->th.text2, UI_LEFT, right-left);
    }
    if (index == 1) {
        float link_y = top + (height-16.f)*s;
        if (ui_link(u, 4402, left, link_y, L"Set up status line", caption_px, UI_LEFT))
            open_uri(L"https://code.claude.com/docs/en/statusline");
        if (ui_link(u, 4403, right, link_y, L"Open Claude Usage", caption_px, UI_RIGHT))
            open_uri(L"https://claude.ai/settings/usage");
    }
    return y + height + UI_GAP;
}

static void draw_ai_usage(Popup *p, Ui *u)
{
    if (!p->painted) {
        SetWindowTextW(p->hwnd, L"AI subscriptions");
        trace("ai usage: detail opened");
    }
    ai_usage_request(false);
    AiUsage usage;
    ai_usage_snapshot(&usage);
    float s = u->s, x = p->ox, y = p->oy;
    int64_t now = ai_usage_now();
    ui_draw_glyph(u->c, GL_SPARKLE, x+24.f*s, y+24.f*s, (int)lroundf(15.f*s), u->th.accent);
    ui_draw_text(u->c, L"AI subscriptions", x+40.f*s, y+24.f*s, (int)lroundf(15.f*s),
                 FW_SEMIBOLD, u->th.text, UI_LEFT, (p->w-134.f)*s);
    if (pswitch(u, 4404, x+(p->w-UI_INSET_TEXT-68.f)*s, y+24.f*s, app.cfg.mb_ai_usage, true)) {
        Config next = app.cfg;
        next.mb_ai_usage = !next.mb_ai_usage;
        app_set_config(&next);
        settings_sync();
        u->again = true;
    }
    if (ui_round_button(u, 4400, x+(p->w-UI_INSET_TEXT-13.f)*s, y+24.f*s, 13.f*s, GL_REFRESH, false, !usage.busy))
        ai_usage_request(true);
    float bottom = 48.f;
    for (int i = 0; i < usage.count; i++)
        if (ai_usage_provider_visible(&usage.provider[i],
                                      i >= AI_BUILTIN_PROVIDERS || app.cfg.mb_ai_providers[i], now))
            bottom = draw_usage_provider(p, u, &usage, i, now, bottom);
    {
        float left = x + UI_INSET_TEXT * s, right = x + (p->w - UI_INSET_TEXT) * s;
        float cy = y + (bottom + PANEL_FOOTER * 0.5f) * s;
        int small_px = (int)lroundf(12.f * s);
        ui_separator(u, left, y + bottom * s, right - left);
        if (ui_link(u, 4401, left, cy, L"Open usage folder…", small_px, UI_LEFT)) {
            wchar_t path[PATH_CAP];
            if (ai_usage_path(NULL, path) && (CreateDirectoryW(path, NULL) || GetLastError() == ERROR_ALREADY_EXISTS))
                open_uri(path);
            p->done = true;
        }
        if (ui_link(u, 4405, right, cy, L"Settings…", small_px, UI_RIGHT)) {
            settings_open_group(GROUP_MENUBAR);
            p->done = true;
        }
    }
    p->h = bottom+PANEL_FOOTER;
}

static void draw_media_volume(Popup *p, Ui *u)
{
    if (p->aside <= 0.f || !S.have_audio) return;
    float k = 1.f;
    if (popup_anim_seconds() > 0.f) {
        LARGE_INTEGER now, frequency;
        QueryPerformanceCounter(&now);
        QueryPerformanceFrequency(&frequency);
        if (p->t < 1.f) { u->again = true; return; }
        if (!S.aside_since.QuadPart) S.aside_since = now;
        float seconds = (float)((double)(now.QuadPart - S.aside_since.QuadPart) / (double)frequency.QuadPart);
        if (seconds < MOTION_MENU_SECONDS) {
            k = motion_spring_at(seconds, MOTION_MENU_FREQUENCY, MOTION_MENU_DAMPING);
            u->again = true;
        }
    }
    float s = u->s, grow = 0.6f + 0.4f*k;
    float w = MEDIA_CAPSULE_W*s, full = p->h*s, h = full*grow;
    float x = p->ox + (p->w - MEDIA_CAPSULE_W - 16.f*(1.f - k))*s, y = p->oy + (full - h)*0.5f;
    ui_panel_styled(u->c, &p->glass, p->x, p->y, x, y, w, h, w*0.5f, s, p->surface_style);
    float cx = x + w*0.5f, my = y + h - 22.f*s, mr = 15.f*s;
    bool over = ui_inside(u, cx - mr, my - mr, 2.f*mr, 2.f*mr);
    if (over && u->pressed && !u->context_click && !u->consumed) { u->active = 66; u->consumed = true; }
    if (u->active == 66 && u->released) {
        u->active = 0;
        if (over) {
            S.mute = !S.mute;
            audio_set_mute(S.mute);
            p->dirty = true;
        }
    }
    float v = S.mute ? 0.f : S.vol;
    if (ui_vslider_input(u, 65, x, y, w, h, &v)) {
        S.vol = v;
        S.mute = false;
        audio_set_volume(v);
    }
    float shown = animate_level(p, u, v, u->active == 65, &S.sound_visual, &S.sound_at);

    if (shown > 0.005f)
        canvas_fill_below(u->c, x, y, w, h, w*0.5f, y + h*(1.f - shown), (Rgba){1.f, 1.f, 1.f, 0.94f});
    panel_volume_icon(u->c, cx, my, s*0.95f, shown, shown > 0.14f ? (Rgba){0.f, 0.f, 0.f, 0.62f} : u->th.text);
}

static void draw(Popup *p, Ui *u)
{
    S.p = p;
    u->animate_controls = true;
    p->vsync = false;
    if (!S.read_at) {
        if (S.first_read_pending || SetTimer(p->hwnd, 117, 35, panel_first_read)) {
            S.first_read_pending = true;
            ui_draw_text(u->c, L"Loading controls…", p->ox + p->w * p->s * 0.5f,
                         p->oy + p->h * p->s * 0.5f, (int)roundf(13.f * p->s), FW_MEDIUM, u->th.text, UI_CENTER, 0.f);
            return;
        }
        read_system();
    }
    if (S.view >= PANEL_STATS) stats_get(&S.st);
    else if (S.view == PANEL_SOUND && u->active != 500 && GetTickCount64() - S.read_at >= 250) {
        S.have_audio = audio_get(&S.vol, &S.mute);
        S.read_at = GetTickCount64();
        bool sliding = u->active >= APP_SLIDER && u->active < APP_SLIDER + AUDIO_SESSION_MAX;
        if (!sliding && S.read_at - S.apps_at >= 1000) read_sessions();
    } else if ((S.view == PANEL_WIFI || (S.view == PANEL_CONTROL && !u->active)) &&
               GetTickCount64() - S.read_at > 1800) read_system();
    switch (S.view) {
    case PANEL_CONTROL:   draw_control(p, u); break;
    case PANEL_FOCUS:     draw_focus_panel(p, u); break;
    case PANEL_TIMER:     timer_panel_draw(p, u); break;
    case PANEL_WINDOWS:   draw_windows_controls(p, u); break;
    case PANEL_MEDIA:
        draw_media(p, u, UI_GAP, p->w - p->aside);
        draw_media_volume(p, u);
        break;
    case PANEL_AI_USAGE:  draw_ai_usage(p, u); break;
    case PANEL_WIFI:      draw_wifi(p, u); break;
    case PANEL_SOUND:     draw_sound(p, u); break;
    case PANEL_BLUETOOTH: draw_bluetooth(p, u); break;
    case PANEL_BATTERY:   draw_battery(p, u); break;
    case PANEL_KEYBOARD:  draw_keyboard(p, u); break;
    case PANEL_CALENDAR:  draw_calendar(p, u); break;
    case PANEL_WEATHER:   draw_weather(p, u); break;
    case PANEL_STATS:     draw_stats(p, u); break;
    case PANEL_MEMORY:    draw_memory(p, u); break;
    case PANEL_THERMALS:  draw_thermals(p, u); break;
    case PANEL_CPU:       draw_cpu(p, u); break;
    case PANEL_CPU_PREFS: draw_metric(p, u, STAT_CPU); break;
    case PANEL_RAM_PREFS: draw_metric(p, u, STAT_RAM); break;
    case PANEL_GPU:       draw_gpu(p, u); break;
    case PANEL_DISK:      draw_disk(p, u); break;
    case PANEL_GPU_PREFS: draw_metric(p, u, STAT_GPU); break;
    case PANEL_DISK_PREFS: draw_metric(p, u, STAT_DISK); break;
    }
}

int panel_show(int which, const PanelHost *h)
{
    S.root = which;
    S.sound_parent = S.power_parent = PANEL_CONTROL;
    S.target = h->target;
    S.keyboard_action = 0;
    S.cal_y = S.cal_m = S.cal_d = S.cal_page = S.cpu_thread_page = 0;
    S.cal_grid = h->cal_grid;
    S.searched = S.show_coords = S.open_disk_usage = false;
    S.query[0] = 0;
    SecureZeroMemory(S.pass, sizeof S.pass);
    go(which);
    S.sound_at.QuadPart = S.brightness_at.QuadPart = 0;
    if (which == PANEL_WIFI) wifi_scan();
    if (which == PANEL_CONTROL) display_levels_refresh();
    if (which == PANEL_CONTROL || which == PANEL_BLUETOOTH) radio_refresh();
    if (!S.read_at) {
        S.warm = 0.6f;
        read_system();
    }
    if (which == PANEL_WEATHER && config_has_place(cfg())) {
        Weather w;
        weather_get(&w);
        if (!w.valid || GetTickCount64() - w.when > 10ull * 60ull * 1000ull)
            weather_refresh(cfg()->weather_lat, cfg()->weather_lon, cfg()->weather_units == 1);
    }

    Popup p;
    memset(&p, 0, sizeof p);
    p.draw = draw;
    p.anchor = h->anchor;
    p.place = POP_BELOW_RIGHT;
    if (which == PANEL_KEYBOARD) p.place = POP_BELOW;
    if (which == PANEL_MEDIA) p.place = POP_BELOW_CENTER;
    S.aside_since.QuadPart = S.beat_at.QuadPart = 0;
    S.beat_level = S.beat_phase = 0.f;
    p.aside = which == PANEL_MEDIA && S.have_audio ? MEDIA_ASIDE : 0.f;
    p.w = panel_width(which) + p.aside;
    p.h = which == PANEL_MEDIA ? 168.f : which == PANEL_KEYBOARD ? 4.f * UI_GAP_TIGHT + UI_ROW * (float)(S.nkb + 4) : which == PANEL_SOUND
        ? 212.f + (S.have_audio ? 32.f : 0.f) + UI_ROW * (float)(S.nouts ? S.nouts : 1) +
          (S.napps ? 24.f + 26.f * (float)S.napps : 0.f) : 200.f;
    p.radius = which == PANEL_KEYBOARD ? UI_RADIUS_MENU : UI_RADIUS_PANEL;
    p.tick_ms = which == PANEL_MEDIA ? 0 : which == PANEL_SOUND ? 250 : 1000;
    p.tick_draw = which == PANEL_MEDIA ? draw_media_tick : NULL;
    p.first_glass = true;
    p.menubar_surface = h->bar.hwnd != NULL;
    popup_set_bar(&p, &h->bar);
    int result = popup_run(&p);
    if (S.open_disk_usage) {
        S.open_disk_usage = false;
        disk_usage_open();
    }
    if (result > 0 && (unsigned)result <= ARRAYSIZE(windows_controls)) {
        const WindowsControl *q = &windows_controls[result-1];
        if (q->uri) {
            if (!open_uri(q->uri)) open_uri(L"ms-settings:");
        } else if (q->key) send_chord(VK_LWIN, q->modifier, q->key);
    }
    if (S.keyboard_action == 1) {
        if (S.target && IsWindow(S.target)) SetForegroundWindow(S.target);
        keyboard_emoji();
    } else if (S.keyboard_action == 2) {
        wchar_t osk[MAX_PATH];
        UINT n = GetSystemDirectoryW(osk, ARRAYSIZE(osk));
        if (n && n + 9 < ARRAYSIZE(osk)) {
            wcscpy(osk + n, L"\\osk.exe");
            open_uri(osk);
        }
    } else if (S.keyboard_action == 3) {
        Config next = app.cfg;
        next.mb_input_name = !next.mb_input_name;
        app_set_config(&next);
    } else if (S.keyboard_action == 4) open_uri(L"ms-settings:typing");
    media_watch(false);
    audio_peak(NULL);
    stats_cpu_details(false);
    if (S.stats_on) { stats_hold(false); S.stats_on = false; }
    S.p = NULL;
    SecureZeroMemory(S.pass, sizeof S.pass);
    return p.switch_to;
}
