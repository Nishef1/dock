#ifndef DOCK_UI_H
#define DOCK_UI_H

#include "render/canvas.h"
#include "render/glass.h"
#include "hover_region.h"

#define GL_WIFI        L"\xE701"
#define GL_BLUETOOTH   L"\xE702"
#define GL_BRIGHTNESS  L"\xE706"
#define GL_MOON        L"\xE708"
#define GL_AIRPLANE    L"\xE709"
#define GL_ADD         L"\xE710"
#define GL_CLOSE       L"\xE711"
#define GL_SETTINGS    L"\xE713"
#define GL_SEARCH      L"\xE721"
#define GL_REFRESH     L"\xE72C"
#define GL_LOCK        L"\xE72E"
#define GL_SHIELD      L"\xE83D"
#define GL_PIN         L"\xF14C"
#define GL_HIDE        L"\xF14D"
#define GL_EXIT        L"\xF14E"
#define GL_OVERLAP     L"\xF14F"
#define GL_ADD_WINDOW  L"\xF150"
#define GL_CLOSE_CIRCLE L"\xF151"
#define GL_REMOVE_CIRCLE L"\xF152"
#define GL_FORCE_QUIT  L"\xF153"
#define GL_OPEN_APP    L"\xF154"
#define GL_DOCK_POSITION L"\xF156"
#define GL_BELL        L"\xF157"
#define GL_APPLE       L"\xF162"
#define GL_ENVELOPE    L"\xF148"
#define GL_MUSIC_NOTE  L"\xF149"
#define GL_POWER_PLUG  L"\xF14A"
#define GL_CHECK       L"\xE73E"
#define GL_MUTE        L"\xE74F"
#define GL_KEYBOARD    L"\xE765"
#define GL_VOLUME      L"\xE767"
#define GL_PLAY        L"\xE768"
#define GL_PAUSE       L"\xE769"
#define GL_LEFT        L"\xE76B"
#define GL_RIGHT       L"\xE76C"
#define GL_DOWN        L"\xE70D"
#define GL_UP          L"\xE70E"
#define GL_POWER       L"\xE7E8"
#define GL_MONITOR     L"\xE7F4"
#define GL_HEADPHONE   L"\xE7F6"
#define GL_LOCATION    L"\xE81D"
#define GL_PREV        L"\xE892"
#define GL_NEXT        L"\xE893"
#define GL_APPS        L"\xE8A9"
#define GL_SUN         L"\xE706"
#define GL_ETHERNET    L"\xF101"
#define GL_CPU         L"\xF102"
#define GL_MEMORY      L"\xF103"
#define GL_DISK        L"\xF104"
#define GL_GPU         L"\xF105"
#define GL_FILE        L"\xF106"
#define GL_FOLDER      L"\xF107"
#define GL_APPWINDOW   L"\xF108"
#define GL_ARROW_UP    L"\xF109"
#define GL_WIFI_OFF    L"\xF10B"
#define GL_NET_OFF     L"\xF10C"
#define GL_MOON_FILL   L"\xF10F"
#define GL_SLIDERS     L"\xF110"
#define GL_FOLDER_OPEN L"\xF113"
#define GL_IMAGE       L"\xF114"
#define GL_MUSIC       L"\xF115"
#define GL_VIDEO       L"\xF116"
#define GL_DOC         L"\xF117"
#define GL_CODE        L"\xF118"
#define GL_ARCHIVE     L"\xF119"
#define GL_CHART       L"\xF11B"
#define GL_INFO        L"\xF11C"
#define GL_COMMAND     L"\xF11D"
#define GL_CLOCK       L"\xF11E"
#define GL_DESKTOP     L"\xF11F"
#define GL_BRUSH       L"\xF120"
#define GL_DROP        L"\xF121"
#define GL_ZOOM        L"\xF122"
#define GL_SPARKLE     L"\xF123"
#define GL_POINTER     L"\xF124"
#define GL_ROWS        L"\xF125"
#define GL_CORNERS     L"\xF126"
#define GL_ROCKET      L"\xF127"
#define GL_GRID        L"\xF128"
#define GL_USER        L"\xF129"
#define GL_TRASH       L"\xF12B"
#define GL_W_SUN       L"\xF130"
#define GL_W_MOON      L"\xF131"
#define GL_W_SUNCLOUD  L"\xF132"
#define GL_W_MOONCLOUD L"\xF133"
#define GL_W_CLOUD     L"\xF134"
#define GL_W_RAIN      L"\xF135"
#define GL_W_SNOW      L"\xF136"
#define GL_W_STORM     L"\xF137"
#define GL_W_FOG       L"\xF138"
#define GL_UPDOWN      L"\xF139"
#define GL_MINUS       L"\xF13A"
#define GL_UNDO        L"\xF13B"
#define GL_CAPSLOCK    L"\xF163"
#define GL_TRAY        L"\xF164"

typedef struct UiTheme {
    bool dark;
    Rgba text, text2, text3;
    Rgba accent, on_accent, select, on_select;
    Rgba hover, pressed, sep;
    Rgba tile, tile_on, field, track;
} UiTheme;

void ui_theme(UiTheme *t, bool dark);

const wchar_t *ui_font(void);
const wchar_t *ui_icon_font(void);
void ui_fonts_changed(void);
void ui_trim_idle(void);

const Mask *ui_text(const wchar_t *s, int px, int weight, bool icon);
float ui_text_w(const wchar_t *s, int px, int weight);
enum { UI_LEFT = 0, UI_CENTER = 1, UI_RIGHT = 2 };
float ui_draw_text(Canvas *c, const wchar_t *s, float x, float cy, int px, int weight,
                   Rgba col, int align, float maxw);
void ui_draw_glyph(Canvas *c, const wchar_t *g, float cx, float cy, int px, Rgba col);
void ui_draw_glyph_centered(Canvas *c, const wchar_t *g, float cx, float cy, int px, Rgba col);
void ui_draw_glyph_swung(Canvas *c, const wchar_t *g, float cx, float cy, int px, float angle, Rgba col);

void ui_panel(Canvas *c, const Glass *g, int ox, int oy, float x, float y, float w, float h,
              float r, float s);
void ui_panel_styled(Canvas *c, const Glass *g, int ox, int oy, float x, float y, float w, float h,
                     float r, float s, int style);


typedef struct UiMotion {
    int id;
    LONGLONG time;
    float hover, press;
} UiMotion;

typedef struct Ui {
    Canvas  *c;
    float    s;
    UiTheme  th;
    float    mx, my;
    bool     down;
    bool     pressed;
    bool     released, context_click;
    float    wheel;
    int      hot, active;
    int      focus;
    wchar_t  chars[64];
    int      nchars;
    int      key;
    bool     key_control;
    bool     again, moving, poll;
    unsigned caret;
    HoverRegion steady;
    bool     consumed, animate_controls;
    UiMotion motion[64];
} Ui;

void ui_card(Ui *u, float x, float y, float w, float h);

static inline bool ui_inside(Ui *u, float x, float y, float w, float h)
{
    return hover_test(&u->steady, u->mx, u->my, x, y, x + w, y + h);
}

#define UI_GAP_TIGHT 4.f
#define UI_GAP 8.f
#define UI_ROW 28.f
#define UI_INSET_ROW 8.f
#define UI_INSET_CARD 12.f
#define UI_INSET_TEXT 16.f
#define UI_PAD_CARD 12.f
#define UI_RADIUS_CONTROL 8.f
#define UI_RADIUS_CARD 12.f
#define UI_RADIUS_MENU (UI_RADIUS_CONTROL + UI_GAP_TIGHT)
#define UI_RADIUS_TRAY (UI_RADIUS_CONTROL + UI_GAP)
#define UI_RADIUS_PANEL (UI_RADIUS_CARD + UI_INSET_CARD)
#define UI_CARET_MS 530u

float ui_elapsed(LARGE_INTEGER *last);

static inline unsigned ui_caret_phase(void)
{
    return 1u + (unsigned)(GetTickCount64() / UI_CARET_MS % 2u);
}

bool ui_row(Ui *u, int id, float x, float y, float w, float h, const wchar_t *glyph,
            const wchar_t *text, const wchar_t *right, bool checked, bool enabled, bool selected);
bool ui_text_row(Ui *u, int id, float x, float y, float w, float h, const wchar_t *text);
bool ui_flag_row(Ui *u, int id, float x, float y, float w, float h, const wchar_t *country,
                 const wchar_t *text, const wchar_t *right, bool checked);
UiMotion ui_control_motion(Ui *u, int id, bool hover, bool press);
float ui_state_motion(Ui *u, int id, bool on);
bool ui_plain_button(Ui *u, int id, float cx, float cy, float r, const wchar_t *glyph, bool enabled);
bool ui_round_button(Ui *u, int id, float cx, float cy, float r, const wchar_t *glyph, bool on, bool enabled);
int  ui_toggle_tile(Ui *u, int id, float x, float y, float w, float h, const wchar_t *glyph,
                    const wchar_t *title, const wchar_t *status, bool on, bool enabled, bool detail);
bool ui_slider_input(Ui *u, int id, float x, float y, float w, float h, float *value);
void ui_slider_draw(Ui *u, float x, float y, float w, float h, const wchar_t *glyph, float value);
bool ui_vslider_input(Ui *u, int id, float x, float y, float w, float h, float *value);
bool ui_slider(Ui *u, int id, float x, float y, float w, float h, const wchar_t *glyph, float *value);
bool ui_text_field(Ui *u, int id, float x, float y, float w, float h, wchar_t *buf, int cap,
                   const wchar_t *placeholder, const wchar_t *glyph, bool password);
bool ui_hit(Ui *u, int id, float x, float y, float w, float h);
bool ui_link(Ui *u, int id, float x, float cy, const wchar_t *text, int px, int align);
void ui_separator(Ui *u, float x, float y, float w);
void ui_section(Ui *u, float x, float y, const wchar_t *title);

#endif
