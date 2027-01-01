#include "genie.h"
#include <dwmapi.h>
#include <initguid.h>
#include <math.h>

#define MAX_BANDS 40
#define MIN_BANDS 16
#define DWM_TNP_ENABLE3D 0x4000000
#define SHARED_THUMBNAIL_ORDINAL 147

DEFINE_GUID(iid_desktop_device, 0x5f4633fe, 0x1e08, 0x4cb8, 0x8c, 0x75, 0xce, 0x24, 0x33, 0x3f, 0x56, 0x02);

typedef struct Com Com;
typedef struct Matrix4 { float m[4][4]; } Matrix4;
typedef HRESULT (STDMETHODCALLTYPE *ComPlain)(Com *);
typedef HRESULT (STDMETHODCALLTYPE *ComCreate)(Com *, Com **);
typedef HRESULT (STDMETHODCALLTYPE *ComSet)(Com *, Com *);
typedef HRESULT (STDMETHODCALLTYPE *ComMode)(Com *, int);
typedef HRESULT (STDMETHODCALLTYPE *ComMatrix)(Com *, const Matrix4 *);
typedef HRESULT (STDMETHODCALLTYPE *ComAdd)(Com *, Com *, BOOL, Com *);
typedef HRESULT (STDMETHODCALLTYPE *ComTarget)(Com *, HWND, BOOL, Com **);
typedef union ComMethod {
    ComPlain plain;
    ComCreate create;
    ComSet set;
    ComMode mode;
    ComMatrix matrix;
    ComAdd add;
    ComTarget target;
} ComMethod;
struct Com { const ComMethod *methods; };

enum { COM_RELEASE = 2 };
enum { DEVICE_COMMIT = 3, DEVICE_VISUAL = 6, DEVICE_MATRIX = 19, DEVICE_TARGET = 24 };
enum { TARGET_ROOT = 3, MATRIX_SET = 3 };
enum { VISUAL_EFFECT = 10, VISUAL_INTERPOLATION = 11, VISUAL_BORDER = 12, VISUAL_ADD = 16 };

typedef HRESULT (WINAPI *CreateDevice)(IUnknown *, REFIID, Com **);
typedef HRESULT (WINAPI *CreateSharedThumbnail)(HWND, HWND, DWORD, DWM_THUMBNAIL_PROPERTIES *, Com *, Com **,
                                                HTHUMBNAIL *);

typedef DWORD (WINAPI *WaitForClock)(UINT, const HANDLE *, DWORD);

typedef struct Band { Com *holder, *visual, *matrix; HTHUMBNAIL thumb; RECT part; } Band;

static struct {
    GenieScene scene;
    SRWLOCK lock;
    HANDLE thread, ready;
    volatile LONG stop, progress;
    int bands;
    bool live;
    CreateSharedThumbnail share;
    WaitForClock clock;
    Com *device, *target, *root;
    Band whole, band[MAX_BANDS];
} g = { .lock = SRWLOCK_INIT, .bands = MAX_BANDS };

static float ease(float x)
{
    x = fminf(fmaxf(x, 0.f), 1.f);
    return x * x * (3.f - 2.f * x);
}

static void release(Com **object)
{
    if (*object) (*object)->methods[COM_RELEASE].plain(*object);
    *object = NULL;
}

static void band_close(Band *band)
{
    release(&band->visual);
    release(&band->holder);
    release(&band->matrix);
    if (band->thumb) DwmUnregisterThumbnail(band->thumb);
    band->thumb = NULL;
}

static bool band_open(Band *band, RECT part, Com *root)
{
    DWM_THUMBNAIL_PROPERTIES look = {
        .dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_RECTSOURCE | DWM_TNP_OPACITY | DWM_TNP_VISIBLE |
                   DWM_TNP_SOURCECLIENTAREAONLY | DWM_TNP_ENABLE3D,
        .rcDestination = { 0, 0, part.right - part.left, part.bottom - part.top }, .rcSource = part, .opacity = 255, .fVisible = TRUE,
    };
    band->part = part;
    const ComMethod *device = g.device->methods;
    return SUCCEEDED(device[DEVICE_VISUAL].create(g.device, &band->holder)) &&
           SUCCEEDED(device[DEVICE_MATRIX].create(g.device, &band->matrix)) &&
           SUCCEEDED(g.share(g.scene.overlay, g.scene.source, 2, &look, g.device, &band->visual, &band->thumb)) &&
           SUCCEEDED(band->holder->methods[VISUAL_ADD].add(band->holder, band->visual, TRUE, NULL)) &&
           SUCCEEDED(band->holder->methods[VISUAL_EFFECT].set(band->holder, band->matrix)) &&
           SUCCEEDED(band->holder->methods[VISUAL_INTERPOLATION].mode(band->holder, 1)) &&
           SUCCEEDED(band->holder->methods[VISUAL_BORDER].mode(band->holder, 0)) &&
           SUCCEEDED(root->methods[VISUAL_ADD].add(root, band->holder, TRUE, NULL));
}

typedef struct Edge { float at, low, high; } Edge;

static void band_shape(Band *band, float s0, float s1, Edge near_edge, Edge far_edge, float breadth, GenieSide side)
{
    float k = (near_edge.high - near_edge.low) / fmaxf(1.f, far_edge.high - far_edge.low), run = s1 - s0;
    float along = (k * far_edge.at - near_edge.at) / run, across = (k * far_edge.low - near_edge.low) / run;
    float depth = (k - 1.f) / run, stretch = (near_edge.high - near_edge.low) / breadth;
    float at = near_edge.at - along * s0, low = near_edge.low - across * s0, w = 1.f - depth * s0;
    Matrix4 m = { .m[2][2] = 1.f };
    if (side == GENIE_BOTTOM) {
        m.m[0][0] = stretch;
        m.m[1][0] = across;
        m.m[1][1] = along;
        m.m[1][3] = depth;
        m.m[3][0] = low;
        m.m[3][1] = at;
        m.m[3][3] = w;
    } else {
        float sign = 1.f, origin = 0.f;
        if (side == GENIE_LEFT) {
            sign = -1.f;
            origin = (float)g.scene.size.cx;
        }
        m.m[0][0] = along;
        m.m[0][1] = sign * across;
        m.m[0][3] = sign * depth;
        m.m[1][1] = stretch;
        m.m[3][0] = sign * (at + along * origin);
        m.m[3][1] = low + across * origin;
        m.m[3][3] = w + depth * origin;
    }
    for (int i = 0; i < 4; i++) m.m[3][i] += (float)band->part.left * m.m[0][i] + (float)band->part.top * m.m[1][i];
    band->matrix->methods[MATRIX_SET].matrix(band->matrix, &m);
}

typedef struct Path { float start, end, target_start, target_end, bend, pull; Edge from, to; } Path;

static Edge path_edge(const Path *path, float v)
{
    float at = path->start + v * (path->end - path->start);
    at += path->bend * v * v * fmaxf(0.f, path->target_start - path->end);
    at += path->pull * (path->target_start - path->start);
    float limit = path->target_start + v * (path->target_end - path->target_start);
    if (at > limit) at += (limit - at) * path->bend;
    float pinch = ease((at - path->start) / fmaxf(1.f, path->target_start - path->start)) * path->bend;
    return (Edge){ at, path->from.low + (path->to.low - path->from.low) * pinch,
                   path->from.high + (path->to.high - path->from.high) * pinch };
}

static void pose(float p)
{
    AcquireSRWLockShared(&g.lock);
    RECT from = g.scene.from, to = g.scene.to;
    ReleaseSRWLockShared(&g.lock);
    GenieSide side = g.scene.side;
    bool left = side == GENIE_LEFT, upright = side != GENIE_BOTTOM;
    Path path = { .bend = ease(p / 0.45f), .pull = ease((p - 0.14f) / 0.86f) };
    path.start = (float)(left ? -from.right : upright ? from.left : from.top);
    path.end = (float)(left ? -from.left : upright ? from.right : from.bottom);
    path.target_start = (float)(left ? -to.right : upright ? to.left : to.top);
    path.target_end = (float)(left ? -to.left : upright ? to.right : to.bottom);
    path.from = (Edge){ 0.f, (float)(upright ? from.top : from.left), (float)(upright ? from.bottom : from.right) };
    path.to = (Edge){ 0.f, (float)(upright ? to.top : to.left), (float)(upright ? to.bottom : to.right) };
    float depth = (float)(upright ? g.scene.size.cx : g.scene.size.cy);
    float breadth = (float)(upright ? g.scene.size.cy : g.scene.size.cx);
    Edge near_edge = path_edge(&path, 0.f);
    for (int i = 0; i < g.bands; i++) {
        float s0 = floorf(depth * (float)i / g.bands), s1 = floorf(depth * (float)(i + 1) / g.bands);
        Edge far_edge = path_edge(&path, s1 / depth);
        band_shape(&g.band[i], s0, s1, near_edge, far_edge, breadth, side);
        near_edge = far_edge;
    }
}

static RECT band_part(int i)
{
    LONG w = g.scene.size.cx, h = g.scene.size.cy, depth = g.scene.side == GENIE_BOTTOM ? h : w;
    LONG s0 = depth * i / g.bands, s1 = depth * (i + 1) / g.bands + 4;
    if (s1 > depth) s1 = depth;
    if (g.scene.side == GENIE_BOTTOM) return (RECT){ 0, s0, w, s1 };
    return g.scene.side == GENIE_LEFT ? (RECT){ w - s1, 0, w - s0, h } : (RECT){ s0, 0, s1, h };
}

static bool scene_open(void)
{
    HMODULE dcomp = LoadLibraryExW(L"dcomp.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    HMODULE dwm = GetModuleHandleW(L"dwmapi.dll");
    if (!dcomp || !dwm) return false;
    CreateDevice create = (CreateDevice)(void *)GetProcAddress(dcomp, "DCompositionCreateDevice3");
    g.share = (CreateSharedThumbnail)(void *)GetProcAddress(dwm, MAKEINTRESOURCEA(SHARED_THUMBNAIL_ORDINAL));
    g.clock = (WaitForClock)(void *)GetProcAddress(dcomp, "DCompositionWaitForCompositorClock");
    if (!create || !g.share || FAILED(create(NULL, &iid_desktop_device, &g.device))) return false;
    const ComMethod *device = g.device->methods;
    if (FAILED(device[DEVICE_TARGET].target(g.device, g.scene.overlay, TRUE, &g.target)) ||
        FAILED(device[DEVICE_VISUAL].create(g.device, &g.root)) ||
        !band_open(&g.whole, (RECT){ 0, 0, g.scene.size.cx, g.scene.size.cy }, g.root)) return false;
    Matrix4 rest = { .m = { { 1.f }, { 0.f, 1.f }, { 0.f, 0.f, 1.f },
                            { (float)g.scene.from.left, (float)g.scene.from.top, 0.f, 1.f } } };
    g.whole.matrix->methods[MATRIX_SET].matrix(g.whole.matrix, &rest);
    return SUCCEEDED(g.target->methods[TARGET_ROOT].set(g.target, g.root)) &&
           SUCCEEDED(device[DEVICE_COMMIT].plain(g.device));
}

static void scene_close(void)
{
    for (int i = 0; i < MAX_BANDS; i++) band_close(&g.band[i]);
    band_close(&g.whole);
    release(&g.root);
    release(&g.target);
    if (g.device) g.device->methods[DEVICE_COMMIT].plain(g.device);
    release(&g.device);
}

static void wait_frame(void)
{
    if (g.clock && g.clock(0, NULL, 100) != WAIT_FAILED) return;
    if (FAILED(DwmFlush())) Sleep(8);
}

static float slow_frame(void)
{
    DWM_TIMING_INFO timing = { .cbSize = sizeof timing };
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    if (FAILED(DwmGetCompositionTimingInfo(NULL, &timing))) return 0.03f;
    return fmaxf(0.03f, 1.8f * (float)timing.qpcRefreshPeriod / (float)frequency.QuadPart);
}

static DWORD WINAPI run(void *unused)
{
    (void)unused;
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    g.live = scene_open();
    SetEvent(g.ready);
    Com *bands = NULL;
    int bands_next = g.bands;
    bool built = g.live && SUCCEEDED(g.device->methods[DEVICE_VISUAL].create(g.device, &bands));
    for (int i = 0; built && i < g.bands; i++) built = band_open(&g.band[i], band_part(i), bands);
    if (built) {
        pose(0.f);
        g.target->methods[TARGET_ROOT].set(g.target, bands);
        LARGE_INTEGER frequency, before, now;
        QueryPerformanceFrequency(&frequency);
        QueryPerformanceCounter(&before);
        float slow = slow_frame();
        int frames = 0, late = 0;
        for (float p = 0.f; p < 1.f && !g.stop;) {
            g.device->methods[DEVICE_COMMIT].plain(g.device);
            wait_frame();
            QueryPerformanceCounter(&now);
            float passed = (float)(now.QuadPart - before.QuadPart) / (float)frequency.QuadPart;
            before = now;
            frames++;
            late += passed > slow;
            p = fminf(1.f, p + fminf(passed, 0.034f) / g.scene.seconds);
            pose(p);
            InterlockedExchange(&g.progress, (LONG)(p * 65536.f));
        }
        g.device->methods[DEVICE_COMMIT].plain(g.device);
        if (late * 4 > frames) bands_next = g.bands / 2 > MIN_BANDS ? g.bands / 2 : MIN_BANDS;
    } else InterlockedExchange(&g.progress, 65536);
    while (!g.stop) Sleep(4);
    release(&bands);
    scene_close();
    g.bands = bands_next;
    return 0;
}

bool genie_start(const GenieScene *scene)
{
    genie_stop();
    if (GetSystemMetrics(SM_REMOTESESSION)) return false;
    g.scene = *scene;
    g.stop = g.progress = 0;
    g.ready = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!g.ready) return false;
    g.thread = CreateThread(NULL, 0, run, NULL, 0, NULL);
    if (g.thread) WaitForSingleObject(g.ready, INFINITE);
    if (g.thread && g.live) return true;
    genie_stop();
    return false;
}

void genie_aim(RECT to)
{
    AcquireSRWLockExclusive(&g.lock);
    g.scene.to = to;
    ReleaseSRWLockExclusive(&g.lock);
}

float genie_progress(void) { return (float)g.progress / 65536.f; }

void genie_stop(void)
{
    InterlockedExchange(&g.stop, 1);
    if (g.thread) {
        WaitForSingleObject(g.thread, INFINITE);
        CloseHandle(g.thread);
    }
    if (g.ready) CloseHandle(g.ready);
    g.thread = g.ready = NULL;
    g.live = false;
}
