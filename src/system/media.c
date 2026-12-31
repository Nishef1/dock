#include "core/common.h"
#include "media.h"
#include "winrt.h"
#include <wincodec.h>
#include "ui/popup.h"
#include <windows.h>
#include <string.h>

typedef HRESULT (WINAPI *Seek)(RtObject *, INT64, RtObject **);

static const IID manager_statics = {0x2050c4ee,0x11a0,0x57de,{0xae,0xd7,0xc9,0x7c,0x70,0x33,0x82,0x45}};
static const IID unknown = {0,0,0,{0xc0,0,0,0,0,0,0,0x46}};

enum {
    ABI_SOURCE = 6, ABI_PROPERTIES = 7, ABI_TIMELINE = 8, ABI_PLAYBACK = 9,
    ABI_PLAY = 10, ABI_PAUSE = 11, ABI_NEXT = 16, ABI_PREVIOUS = 17,
    ABI_TOGGLE = 20, ABI_SEEK = 24, ABI_ARTIST = 9, ABI_THUMBNAIL = 15
};

static struct {
    SRWLOCK lock;
    HANDLE wake;
    bool panel, started;
    HWND bar;
    unsigned generation;
    uint64_t serial, action_token;
    int action;
    int64_t target;
    MediaState state;
} m = { .lock = SRWLOCK_INIT };
static WinRt rt;

int64_t media_now(void)
{
    FILETIME ft;
    GetSystemTimePreciseAsFileTime(&ft);
    return (int64_t)(((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime);
}

static bool same(RtObject *a, RtObject *b)
{
    if (!a || !b) return false;
    if (a == b) return true;
    RtObject *x = NULL, *y = NULL;
    ((RtQuery)a->v[0])(a, &unknown, (void **)&x);
    ((RtQuery)b->v[0])(b, &unknown, (void **)&y);
    bool match = x && x == y;
    rt_drop(x);
    rt_drop(y);
    return match;
}

static bool read_artwork(RtObject *reference, uint32_t *pixels)
{
    typedef HRESULT (WINAPI *ToStream)(IUnknown *, REFIID, void **);
    static ToStream to_stream;
    static bool tried;
    if (!tried) {
        tried = true;
        HMODULE lib = LoadLibraryExW(L"shcore.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (lib) to_stream = (ToStream)(void *)GetProcAddress(lib, "CreateStreamOverRandomAccessStream");
    }
    if (!to_stream || !reference) return false;
    RtObject *operation = NULL, *random = NULL;
    IStream *stream = NULL;
    IWICImagingFactory *factory = NULL;
    IWICBitmapDecoder *decoder = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICBitmapClipper *clipper = NULL;
    IWICBitmapScaler *scaler = NULL;
    IWICFormatConverter *converter = NULL;
    STATSTG stat = {0};
    UINT w = 0, h = 0;
    bool ok = SUCCEEDED(rt_out(reference, RT_FIRST, &operation)) &&
              rt_await_for(operation, &random, 12) && random &&
              SUCCEEDED(to_stream((IUnknown *)random, &IID_IStream, (void **)&stream)) && stream &&
              SUCCEEDED(IStream_Stat(stream, &stat, STATFLAG_NONAME)) &&
              stat.cbSize.QuadPart > 0 && stat.cbSize.QuadPart <= 4u * 1024u * 1024u &&
              SUCCEEDED(CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER,
                                         &IID_IWICImagingFactory, (void **)&factory)) &&
              SUCCEEDED(IWICImagingFactory_CreateDecoderFromStream(factory, stream, NULL,
                                                                  WICDecodeMetadataCacheOnDemand, &decoder)) &&
              SUCCEEDED(IWICBitmapDecoder_GetFrame(decoder, 0, &frame)) &&
              SUCCEEDED(IWICBitmapFrameDecode_GetSize(frame, &w, &h)) &&
              w > 0 && h > 0 && w <= 4096 && h <= 4096 && (uint64_t)w * h <= 4u * 1024u * 1024u;
    if (ok) {
        UINT side = w < h ? w : h;
        WICRect crop = { (INT)((w - side) / 2), (INT)((h - side) / 2), (INT)side, (INT)side };
        ok = SUCCEEDED(IWICImagingFactory_CreateBitmapClipper(factory, &clipper)) &&
             SUCCEEDED(IWICBitmapClipper_Initialize(clipper, (IWICBitmapSource *)frame, &crop)) &&
             SUCCEEDED(IWICImagingFactory_CreateBitmapScaler(factory, &scaler)) &&
             SUCCEEDED(IWICBitmapScaler_Initialize(scaler, (IWICBitmapSource *)clipper,
                                                   MEDIA_ART_SIDE, MEDIA_ART_SIDE, WICBitmapInterpolationModeFant)) &&
             SUCCEEDED(IWICImagingFactory_CreateFormatConverter(factory, &converter)) &&
             SUCCEEDED(IWICFormatConverter_Initialize(converter, (IWICBitmapSource *)scaler,
                       &GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, NULL, 0.0, WICBitmapPaletteTypeCustom)) &&
             SUCCEEDED(IWICFormatConverter_CopyPixels(converter, NULL, MEDIA_ART_SIDE * 4u,
                       MEDIA_ART_SIDE * MEDIA_ART_SIDE * 4u, (BYTE *)pixels));
    }
    if (converter) IWICFormatConverter_Release(converter);
    if (scaler) IWICBitmapScaler_Release(scaler);
    if (clipper) IWICBitmapClipper_Release(clipper);
    if (frame) IWICBitmapFrameDecode_Release(frame);
    if (decoder) IWICBitmapDecoder_Release(decoder);
    if (factory) IWICImagingFactory_Release(factory);
    if (stream) IStream_Release(stream);
    rt_drop(random);
    rt_drop(operation);
    return ok;
}

static bool flag(RtObject *p, int slot)
{
    BYTE enabled = 0;
    return SUCCEEDED(rt_out(p, slot, &enabled)) && enabled;
}

static void media_snapshot(RtObject *session, MediaState *s, RtObject **thumbnail)
{
    s->title[0] = s->artist[0] = s->source[0] = 0;
    s->controls = 0;
    s->status = 0;
    s->playing = s->have_time = false;
    s->rate = 1.0;
    s->position = s->start = s->end = s->left = s->right = s->updated = 0;
    rt_string(&rt, session, ABI_SOURCE, s->source, ARRAYSIZE(s->source));
    RtObject *playback = NULL, *controls = NULL, *time = NULL, *op = NULL, *props = NULL, *rate = NULL;
    if (SUCCEEDED(rt_out(session, ABI_PLAYBACK, &playback)) && playback) {
        rt_out(playback, 7, &s->status);
        s->playing = s->status == MEDIA_STATUS_PLAYING;
        s->rate = 1.0;
        if (SUCCEEDED(rt_out(playback, 10, &rate)) && rate) rt_out(rate, 6, &s->rate);
        rt_out(playback, 6, &controls);
        static const int slots[] = {0, 6, 7, 16, 13, 12, 20};
        for (int i = MEDIA_PLAY; i <= MEDIA_SEEK; i++)
            if (flag(controls, slots[i])) s->controls |= MEDIA_BIT(i);
    }
    if (SUCCEEDED(rt_out(session, ABI_TIMELINE, &time)) && time) {
        s->have_time = SUCCEEDED(rt_out(time, 6, &s->start)) && SUCCEEDED(rt_out(time, 7, &s->end)) &&
                       SUCCEEDED(rt_out(time, 10, &s->position)) && s->start >= 0 && s->position >= s->start;
        rt_out(time, 8, &s->left);
        rt_out(time, 9, &s->right);
        rt_out(time, 11, &s->updated);
        s->have_time = s->have_time && (s->updated > 0 || s->end > s->start || s->position > s->start);
        if (!s->have_time || media_seek(s->start, s->end, s->left, s->right, 0) < 0)
            s->controls &= ~MEDIA_BIT(MEDIA_SEEK);
    } else s->controls &= ~MEDIA_BIT(MEDIA_SEEK);
    if (SUCCEEDED(rt_out(session, ABI_PROPERTIES, &op)) && rt_await(op, &props) && props) {
        rt_string(&rt, props, 6, s->title, ARRAYSIZE(s->title));
        rt_string(&rt, props, ABI_ARTIST, s->artist, ARRAYSIZE(s->artist));
        if (!s->artist[0]) rt_string(&rt, props, 7, s->artist, ARRAYSIZE(s->artist));
        if (thumbnail) rt_out(props, ABI_THUMBNAIL, thumbnail);
    }
    rt_drop(props); rt_drop(op); rt_drop(time); rt_drop(controls); rt_drop(rate); rt_drop(playback);
}

typedef struct MediaHistory {
    RtObject *identity;
    MediaCandidate state;
} MediaHistory;

static void release_history(MediaHistory *history, unsigned count)
{
    for (unsigned i = 0; i < count; i++) rt_drop(history[i].identity);
}

static void observe_sessions(RtObject **sessions, unsigned count, MediaHistory *history, unsigned previous,
                             uint64_t *sequence, MediaCandidate *candidates)
{
    MediaHistory next[24] = {0};
    for (unsigned i = 0; i < count; i++) {
        RtObject *playback = NULL;
        int state = 0;
        if (SUCCEEDED(rt_out(sessions[i], ABI_PLAYBACK, &playback)) && playback) rt_out(playback, 7, &state);
        rt_drop(playback);
        MediaCandidate observed = {0};
        RtObject *identity = NULL;
        if (SUCCEEDED(((RtQuery)sessions[i]->v[0])(sessions[i], &unknown, (void **)&identity)) && identity) {
            for (unsigned j = 0; j < previous; j++) {
                if (history[j].identity != identity) continue;
                observed = history[j].state;
                break;
            }
        }
        bool playing = state == MEDIA_STATUS_PLAYING;
        if (previous && playing && !observed.playing) observed.started = ++*sequence;
        observed.playing = playing;
        candidates[i] = observed;
        next[i] = (MediaHistory){identity, observed};
    }
    release_history(history, previous);
    memcpy(history, next, count * sizeof *history);
}

static bool execute(RtObject *session, const MediaState *s, int action, int64_t target)
{
    static const int slots[] = {0, ABI_PLAY, ABI_PAUSE, ABI_TOGGLE, ABI_PREVIOUS, ABI_NEXT};
    if (action < MEDIA_PLAY || action > MEDIA_SEEK || !(s->controls & MEDIA_BIT(action))) return false;
    RtObject *op = NULL;
    HRESULT hr;
    if (action == MEDIA_SEEK) {
        if (target < s->left || target > s->right || target < s->start || target > s->end) return false;
        hr = ((Seek)session->v[ABI_SEEK])(session, target, &op);
    } else hr = rt_out(session, slots[action], &op);
    BYTE ok = 0;
    bool success = SUCCEEDED(hr) && rt_await(op, &ok) && ok;
    rt_drop(op);
    return success;
}

static RtObject *connect_manager(void)
{
    RtObject *op = NULL, *manager = NULL;
    RtObject *factory = rt_factory(&rt, L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager",
                                   &manager_statics);
    if (SUCCEEDED(rt_out(factory, RT_FIRST, &op))) rt_await(op, &manager);
    rt_drop(op);
    rt_drop(factory);
    return manager;
}

static bool visible_change(const MediaState *a, const MediaState *b)
{
    return a->token != b->token || a->track != b->track || a->bar_visible != b->bar_visible ||
           a->ready != b->ready || a->connected != b->connected ||
           a->playing != b->playing || a->controls != b->controls || a->have_time != b->have_time ||
           a->have_art != b->have_art ||
           a->count != b->count || a->index != b->index || a->rejected != b->rejected ||
           a->start != b->start || a->end != b->end ||
           wcscmp(a->title, b->title) || wcscmp(a->artist, b->artist) || wcscmp(a->source, b->source);
}

static DWORD WINAPI worker(void *arg)
{
    (void)arg;
    bool available = rt_start(&rt);
    RtObject *manager = NULL, *held = NULL;
    unsigned generation = 0;
    uint64_t token = 0, retry = 0, sequence = 0, pinned_at = 0;
    MediaHistory history[24];
    unsigned history_count = 0;
    bool pinned = false, rejected = false, art_ready = false;
    uint64_t artwork_token = 0, art_retry = 0, track = 0, last_playing = 0;
    bool last_visible = false;
    wchar_t art_title[200] = L"", art_artist[120] = L"";
    uint32_t artwork[MEDIA_ART_SIDE * MEDIA_ART_SIDE];
    for (;;) {
        AcquireSRWLockExclusive(&m.lock);
        bool panel = m.panel;
        bool visible = panel || m.bar;
        unsigned gen = m.generation;
        int action = m.action;
        uint64_t at = m.action_token;
        int64_t target = m.target;
        m.action = 0;
        ReleaseSRWLockExclusive(&m.lock);
        if (!visible || gen != generation) {
            rt_drop(held); held = NULL;
            release_history(history, history_count);
            history_count = 0;
            pinned = rejected = false;
            token = retry = 0;
            generation = gen;
        }
        if (!visible) {
            rt_drop(manager); manager = NULL;
            WaitForSingleObject(m.wake, INFINITE);
            continue;
        }
        MediaState next = {0};
        next.ready = true;
        uint64_t now = GetTickCount64();
        if (available && !manager && now >= retry) {
            manager = connect_manager();
            retry = now + 2000;
        }
        next.connected = manager != NULL;
        RtObject *current = NULL, *list = NULL, *items[24] = {0};
        unsigned n = 0, selected = 0;
        int held_idx = -1, current_idx = -1;
        if (manager) {
            rt_out(manager, 6, &current);
            if (SUCCEEDED(rt_out(manager, 7, &list)) && list) {
                UINT32 size = 0;
                rt_out(list, 7, &size);
                for (UINT32 i = 0; i < size && n < ARRAYSIZE(items); i++) {
                    RtObject *p = NULL;
                    if (FAILED(((RtAt)list->v[6])(list, i, &p)) || !p) continue;
                    if (same(p, current)) current_idx = (int)n;
                    if (same(p, held)) held_idx = (int)n;
                    items[n++] = p;
                }
            }
            if (!n && current) {
                if (same(current, held)) held_idx = 0;
                current_idx = 0;
                items[n++] = current;
                current = NULL;
            }
        }
        if (n) {
            MediaCandidate candidates[ARRAYSIZE(history)];
            observe_sessions(items, n, history, history_count, &sequence, candidates);
            history_count = n;
            int manual = pinned ? held_idx : -1;
            selected = (unsigned)media_choose(candidates, (int)n, held_idx, current_idx, &manual, pinned_at);
            pinned = manual >= 0;
            if (action == MEDIA_SOURCE && at == token && held_idx >= 0 && n > 1) {
                selected = ((unsigned)held_idx + 1) % n;
                pinned = true;
                pinned_at = sequence;
            }
            bool unchanged = same(held, items[selected]);
            if (!unchanged) {
                rt_drop(held); held = items[selected]; items[selected] = NULL;
                token = ++m.serial;
                rejected = false;
            }
            next.count = n; next.index = selected; next.token = token;
            RtObject *thumbnail = NULL;
            bool want_thumb = art_ready || now >= art_retry;
            media_snapshot(held, &next, want_thumb ? &thumbnail : NULL);
            if (action && action != MEDIA_SOURCE && at == token && unchanged) {
                AcquireSRWLockShared(&m.lock);
                bool valid = (m.panel || m.bar) && generation == m.generation;
                ReleaseSRWLockShared(&m.lock);
                if (valid) {
                    rejected = !execute(held, &next, action, target);
                    if (!rejected) {
                        rt_drop(thumbnail);
                        thumbnail = NULL;
                        media_snapshot(held, &next, want_thumb ? &thumbnail : NULL);
                    }
                }
            }
            next.rejected = rejected;
            bool new_item = artwork_token != token || wcscmp(art_title, next.title) || wcscmp(art_artist, next.artist);
            if (new_item) {
                artwork_token = token;
                wcscpy(art_title, next.title);
                wcscpy(art_artist, next.artist);
                art_ready = false;
                art_retry = 0;
                last_playing = 0;
            }
            int64_t age = next.updated > 0 ? media_now() - next.updated : 0;
            bool ended = next.have_time && next.end > next.start &&
                         media_elapsed(next.position, next.start, next.end, age, next.rate, next.playing) >= next.end - next.start;
            if (next.playing && !ended) last_playing = now;
            next.bar_visible = media_bar_visible(next.status, ended, last_playing, now);
            if (new_item || (next.bar_visible && !last_visible)) track = ++m.serial;
            next.track = track;
            last_visible = next.bar_visible;
            if (!art_ready && thumbnail && now >= art_retry) {
                art_ready = read_artwork(thumbnail, artwork);
                art_retry = now + 2500;
            }
            rt_drop(thumbnail);
            next.have_art = art_ready;
            if (art_ready) memcpy(next.artwork, artwork, sizeof artwork);
        } else {
            rt_drop(held); held = NULL;
            release_history(history, history_count);
            history_count = 0;
            pinned = rejected = false;
            token = 0;
            last_playing = 0;
            last_visible = false;
        }
        for (unsigned i = 0; i < n; i++) rt_drop(items[i]);
        rt_drop(list); rt_drop(current);
        AcquireSRWLockExclusive(&m.lock);
        bool redraw_panel = false;
        HWND redraw_bar = NULL;
        if ((m.panel || m.bar) && generation == m.generation) {
            bool redraw = visible_change(&m.state, &next) || action != 0;
            redraw_panel = m.panel && (redraw || next.rate != m.state.rate ||
                                       next.left != m.state.left || next.right != m.state.right ||
                                       (!next.playing && next.position != m.state.position));
            m.state = next;
            if (redraw) redraw_bar = m.bar;
        }
        ReleaseSRWLockExclusive(&m.lock);
        if (redraw_panel) popup_invalidate();
        if (redraw_bar) PostMessageW(redraw_bar, WM_MEDIA_CHANGED, 0, 0);
        WaitForSingleObject(m.wake, panel ? 500 : next.playing ? 1500 : next.token ? 3000 : 4000);
    }
    return 0;
}

static void watch_locked(bool was_active)
{
    bool active = m.panel || m.bar;
    if (active != was_active) {
        m.generation++;
        m.state = (MediaState){0};
        m.action = 0;
    }
    if (active && !m.started) {
        if (!m.wake) m.wake = CreateEventW(NULL, FALSE, FALSE, NULL);
        HANDLE thread = m.wake ? CreateThread(NULL, 0, worker, NULL, 0, NULL) : NULL;
        if (thread) { CloseHandle(thread); m.started = true; }
        else m.state.ready = true;
    }
    if (m.wake) SetEvent(m.wake);
}

void media_watch(bool visible)
{
    AcquireSRWLockExclusive(&m.lock);
    if (visible != m.panel) {
        bool active = m.panel || m.bar;
        m.panel = visible;
        watch_locked(active);
    }
    ReleaseSRWLockExclusive(&m.lock);
}

void media_watch_menubar(HWND bar)
{
    AcquireSRWLockExclusive(&m.lock);
    if (bar != m.bar) {
        bool active = m.panel || m.bar;
        m.bar = bar;
        watch_locked(active);
        if (bar) PostMessageW(bar, WM_MEDIA_CHANGED, 0, 0);
    }
    ReleaseSRWLockExclusive(&m.lock);
}

void media_state(MediaState *state)
{
    AcquireSRWLockShared(&m.lock);
    *state = m.state;
    ReleaseSRWLockShared(&m.lock);
}

void media_timeline_state(MediaState *state)
{
    AcquireSRWLockShared(&m.lock);
    memcpy(state, &m.state, offsetof(MediaState, artwork));
    ReleaseSRWLockShared(&m.lock);
}

bool media_action(uint64_t token, int action, int64_t target)
{
    AcquireSRWLockExclusive(&m.lock);
    bool ok = (m.panel || m.bar) && m.started && token && token == m.state.token && !m.action;
    if (ok) {
        m.action_token = token;
        m.action = action;
        m.target = target;
        SetEvent(m.wake);
    }
    ReleaseSRWLockExclusive(&m.lock);
    return ok;
}
