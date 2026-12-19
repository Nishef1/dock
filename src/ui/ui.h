/*
 * ui.h - LiteDock's own controls for menus and panels.
 *
 * Panels are drawn as immediate-mode UI on the software canvas: each frame the
 * panel calls the widget functions below, which draw themselves and report
 * clicks from the input of that frame. It keeps every popup to a single draw
 * function, with no widget objects to create or keep in sync.
 */
#ifndef LITEDOCK_UI_H
#define LITEDOCK_UI_H

#include "render/canvas.h"
#include "render/glass.h"

/* icons: each is a one-character key into the built-in Phosphor set
   (res/icons.list); the first block keeps the Segoe Fluent code points it
   replaced */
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
#define GL_CALENDAR    L"\xE787"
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
#define GL_ARROW_DOWN  L"\xF10A"
#define GL_WIFI_OFF    L"\xF10B"
#define GL_NET_OFF     L"\xF10C"
#define GL_WIFI_FILL   L"\xF10D"
#define GL_BT_FILL     L"\xF10E"
#define GL_MOON_FILL   L"\xF10F"
#define GL_SLIDERS     L"\xF110"
#define GL_THERMO      L"\xF111"
#define GL_TEXT        L"\xF112"
#define GL_FOLDER_OPEN L"\xF113"
#define GL_IMAGE       L"\xF114"
#define GL_MUSIC       L"\xF115"
#define GL_VIDEO       L"\xF116"
#define GL_DOC         L"\xF117"
#define GL_CODE        L"\xF118"
#define GL_ARCHIVE     L"\xF119"
#define GL_OPEN_OUT    L"\xF11A"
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
#define GL_DOWNLOAD    L"\xF12A"
#define GL_TRASH       L"\xF12B"
/* weather, filled */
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

typedef struct UiTheme {
    bool dark;
    Rgba text, text2, text3;     /* primary, secondary, disabled */
    Rgba accent, on_accent;
    Rgba hover, pressed, sep;
    Rgba tile, tile_on, field, track;
} UiTheme;

void ui_theme(UiTheme *t, bool dark);

/* font faces, resolved once from the user's choice */
const wchar_t *ui_font(void);
const wchar_t *ui_icon_font(void);   /* NULL if no icon font is installed */
void ui_fonts_changed(void);
bool ui_font_exists(const wchar_t *face);

/* cached text masks */
const Mask *ui_text(const wchar_t *s, int px, int weight, bool icon);
float ui_text_w(const wchar_t *s, int px, int weight);
enum { UI_LEFT = 0, UI_CENTER = 1, UI_RIGHT = 2 };
/* draws text vertically centred on cy; returns its width. maxw > 0 clips */
float ui_draw_text(Canvas *c, const wchar_t *s, float x, float cy, int px, int weight,
                   Rgba col, int align, float maxw);
void ui_draw_glyph(Canvas *c, const wchar_t *g, float cx, float cy, int px, Rgba col);

/* the glass (or plain) body of a popup, with its shadow */
void ui_panel(Canvas *c, const Glass *g, int ox, int oy, float x, float y, float w, float h,
              float r, float s, bool dark, int style);

/* ---------- immediate-mode input ---------- */

typedef struct Ui {
    Canvas  *c;
    float    s;            /* DPI scale */
    UiTheme  th;
    float    mx, my;       /* pointer, canvas pixels; < -1e5 when outside */
    bool     down;         /* left button held */
    bool     pressed;      /* went down this frame */
    bool     released;     /* went up this frame */
    float    wheel;        /* notches this frame */
    int      hot, active;  /* widget ids */
    int      focus;        /* text field with the keyboard */
    wchar_t  chars[64];    /* typed this frame */
    int      nchars;
    int      key;          /* virtual key pressed this frame, or 0 */
    bool     key_control;
    bool     again;        /* a widget wants another frame */
    bool     consumed;     /* a widget took this frame's click */
} Ui;

static inline bool ui_inside(const Ui *u, float x, float y, float w, float h)
{
    return u->mx >= x && u->mx < x + w && u->my >= y && u->my < y + h;
}

/* a row in a list or menu; returns true when clicked */
bool ui_row(Ui *u, int id, float x, float y, float w, float h, const wchar_t *glyph,
            const wchar_t *text, const wchar_t *right, bool checked, bool enabled, bool selected);
/* round icon button; on = filled with the accent colour */
bool ui_round_button(Ui *u, int id, float cx, float cy, float r, const wchar_t *glyph, bool on, bool enabled);
/* Control Center tile with a round toggle, a title and a status line;
   returns 1 when the round button is clicked, 2 for the rest of the tile */
int  ui_toggle_tile(Ui *u, int id, float x, float y, float w, float h, const wchar_t *glyph,
                    const wchar_t *title, const wchar_t *status, bool on, bool enabled);
/* slider with an icon at the left; value 0..1; returns true while it changes */
bool ui_slider_input(Ui *u, int id, float x, float y, float w, float h, float *value);
void ui_slider_draw(Ui *u, float x, float y, float w, float h, const wchar_t *glyph, float value);
bool ui_slider(Ui *u, int id, float x, float y, float w, float h, const wchar_t *glyph, float *value);
/* single-line text field; returns true when Enter is pressed */
bool ui_text_field(Ui *u, int id, float x, float y, float w, float h, wchar_t *buf, int cap,
                   const wchar_t *placeholder, const wchar_t *glyph, bool password);
/* small text button (no background until hovered) */
bool ui_link(Ui *u, int id, float x, float cy, const wchar_t *text, int px, int align);
void ui_separator(Ui *u, float x, float y, float w);
void ui_section(Ui *u, float x, float y, const wchar_t *title);

#endif
