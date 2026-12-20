#include "render/canvas.h"
#include "render/font.h"
#include <wchar.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

static bool text_edges(void)
{
    const wchar_t *samples[] = {L"Dock Settings", L"28 \x0622\x0630\x0631", L"English / \x0641\x0627\x0631\x0633\x06CC"};
    int px_setting = 16, weight_setting = FW_MEDIUM;
    if (!font_configure(false, true, 125.f) ||
        font_render_style(&px_setting, &weight_setting) != 1 ||
        px_setting != 20 || weight_setting != FW_BOLD) return false;
    if (!font_configure(true, false, 100.f) || font_configure(true, false, 100.f)) return false;
    px_setting = 16;
    weight_setting = FW_MEDIUM;
    if (font_render_style(&px_setting, &weight_setting) != 2 ||
        px_setting != 16 || weight_setting != FW_MEDIUM) return false;
    const wchar_t *automatic = font_face(L"auto");
    const wchar_t *expected = !wcscmp(automatic, FONT_PREFERRED) ? FONT_PREFERRED :
                              font_available(FONT_DEFAULT) ? FONT_DEFAULT :
                              font_available(L"Segoe UI Variable") ? L"Segoe UI Variable" : L"Segoe UI";
    int weight = FW_SEMIBOLD;
    if (wcscmp(font_face_for_weight(L"Segoe UI", &weight), L"Segoe UI") || weight != FW_SEMIBOLD) return false;
    weight = FW_BOLD;
    if (wcscmp(font_face_for_weight(FONT_PREFERRED, &weight), FONT_PREFERRED) || weight != FW_BOLD) return false;
    weight = FW_SEMIBOLD;
    const wchar_t *semibold = font_face_for_weight(FONT_PREFERRED, &weight);
    if (wcscmp(semibold, L"Inter SemiBold") ? wcscmp(semibold, FONT_PREFERRED) || weight != FW_SEMIBOLD
                                           : weight != FW_NORMAL) return false;
    weight = FW_MEDIUM;
    const wchar_t *medium = font_face_for_weight(FONT_PREFERRED, &weight);
    if (wcscmp(medium, L"Inter Medium") ? wcscmp(medium, FONT_PREFERRED) || weight != FW_MEDIUM
                                       : weight != FW_NORMAL) return false;
    if (wcscmp(font_face(L"auto"), expected) || wcscmp(font_face(L"Segoe UI"), L"Segoe UI") ||
        wcscmp(font_face_for_text(FONT_DEFAULT, samples[0]), FONT_DEFAULT) ||
        wcscmp(font_face_for_text(FONT_DEFAULT, samples[2]), FONT_DEFAULT) ||
        wcscmp(font_face_for_text(L"auto", samples[2]), FONT_BUILTIN)) return false;
    for (int px = 13; px <= 26; px += 13) for (int i = 0; i < (int)ARRAYSIZE(samples); i++) {
        Mask m = {0};
        bool ok = text_mask(samples[i], L"auto", px, FW_MEDIUM, &m);
        int ink = 0, edges = 0;
        for (int j = 0; ok && j < m.w * m.h; j++) {
            ink += m.a[j] != 0;
            edges += m.a[j] > 0 && m.a[j] < 255;
        }
        mask_free(&m);
        if (!ok || ink < 10 || edges < 4) return false;
        Mask clipped = {0};
        ok = text_mask_fit(samples[i], L"auto", px, FW_MEDIUM, 24, &clipped);
        ink = 0;
        for (int j = 0; ok && j < clipped.w * clipped.h; j++) ink += clipped.a[j] != 0;
        if (clipped.w > 26) ok = false;
        mask_free(&clipped);
        if (!ok || !ink) return false;
    }
    return true;
}

typedef struct ScaleCheck {
    HANDLE start;
    Image source;
    uint32_t expected[32 * 32];
    float size, x;
} ScaleCheck;

static DWORD WINAPI scale_check_thread(void *data)
{
    const ScaleCheck *check = data;
    if (WaitForSingleObject(check->start, 5000) != WAIT_OBJECT_0) return 1;
    uint32_t out[32 * 32];
    for (int i = 0; i < 80; i++) {
        memset(out, 0, sizeof out);
        blit_scaled(out, 32, 32, &check->source, check->x, 0.25f, check->size, 1.f, 1.f);
        if (memcmp(out, check->expected, sizeof out)) return 1;
    }
    return 0;
}

static bool concurrent_scale(void)
{
    uint32_t colors[64 * 64];
    for (unsigned i = 0; i < ARRAYSIZE(colors); i++)
        colors[i] = 0xff000000u | ((i * 98317u) & 0xffffffu);
    HANDLE start = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!start) return false;
    ScaleCheck checks[3] = {0};
    HANDLE workers[ARRAYSIZE(checks)] = {0};
    bool ok = true;
    for (unsigned i = 0; i < ARRAYSIZE(checks); i++) {
        ScaleCheck *c = &checks[i];
        c->start = start;
        int native = 64 - 8 * (int)i;
        c->source = (Image){native, native, colors};
        c->size = 28.f - 3.5f * (float)i;
        c->x = 0.25f + 0.375f * (float)i;
        blit_scaled(c->expected, 32, 32, &c->source, c->x, 0.25f, c->size, 1.f, 1.f);
        if (!c->expected[16 * 32 + 16]) ok = false;
        workers[i] = CreateThread(NULL, 0, scale_check_thread, c, 0, NULL);
        if (!workers[i]) ok = false;
    }
    SetEvent(start);
    for (unsigned i = 0; i < ARRAYSIZE(workers); i++) if (workers[i]) {
        DWORD status = 1;
        WaitForSingleObject(workers[i], INFINITE);
        if (!GetExitCodeThread(workers[i], &status) || status) ok = false;
        CloseHandle(workers[i]);
    }
    CloseHandle(start);
    return ok;
}

static bool blur_pixels(void)
{
    static const struct { int w, h, radius; uint32_t hash; } cases[] = {
        {2, 2, 10, 0xd59edba9u}, {7, 5, 3, 0x5abb92adu},
        {5, 7, 12, 0xdaa84437u}, {32, 18, 1, 0x0ec39a1fu},
    };
    for (size_t j = 0; j < ARRAYSIZE(cases); j++) {
        uint32_t pixels[32 * 18];
        uint32_t state = 1, hash = 2166136261u;
        int n = cases[j].w * cases[j].h;
        for (int i = 0; i < n; i++) pixels[i] = (state = state * 1664525u + 1013904223u);
        Image im = {cases[j].w, cases[j].h, pixels};
        image_blur(&im, cases[j].radius);
        for (int i = 0; i < n; i++) hash = (hash ^ pixels[i]) * 16777619u;
        if (hash != cases[j].hash) return false;
    }
    return true;
}

static bool large_image_lifetime(void)
{
    Image image = {0};
    if (!image_alloc(&image, 256, 160)) return false;
    uint32_t *pixels = image.px;
    MEMORY_BASIC_INFORMATION info;
    bool committed = VirtualQuery(pixels, &info, sizeof info) == sizeof info &&
                     info.AllocationBase == (void *)pixels && info.State == MEM_COMMIT;
    bool zero = pixels[0] == 0 && pixels[(size_t)image.w * image.h - 1u] == 0;
    pixels[0] = 0xff112233u;
    image_free(&image);
    bool released = VirtualQuery(pixels, &info, sizeof info) == sizeof info && info.State == MEM_FREE;
    return committed && zero && released && !image.px && !image.w && !image.h;
}

int main(void)
{
    HWND hwnd = CreateWindowExW(WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                                L"STATIC", L"", WS_POPUP, 40, 40, 24, 24,
                                NULL, NULL, GetModuleHandleW(NULL), NULL);
    Canvas c = {0};
    bool ok = hwnd && canvas_resize(&c, 24, 24);
    if (ok) {
        canvas_clear(&c);
        canvas_fill_rect(&c, 1.f, 1.f, 22.f, 22.f, (Rgba){1.f, 1.f, 1.f, 1.f});
        canvas_present_alpha(&c, hwnd, 40, 40, 255);
        RECT at;
        ok = layered_pose(&c, hwnd, 56, 60, 128) &&
             layered_pose(&c, hwnd, INT_MIN, INT_MIN, 64) &&
             GetWindowRect(hwnd, &at) && at.left == 56 && at.top == 60 &&
             at.right - at.left == 24 && at.bottom - at.top == 24;
    }
    if (!ok) fprintf(stderr, "Layered opacity/position update failed: %lu\n", GetLastError());
    bool fonts = text_edges();
    if (!fonts) fputs("Bundled font or grayscale edges unavailable\n", stderr);
    canvas_free(&c);
    if (hwnd) DestroyWindow(hwnd);
    bool scale = concurrent_scale();
    if (!scale) fputs("Concurrent icon scaling changed pixel output\n", stderr);
    bool blur = blur_pixels();
    if (!blur) fputs("Box blur changed pixel output\n", stderr);
    bool lifetime = large_image_lifetime();
    if (!lifetime) fputs("Large image allocation did not release its pages\n", stderr);
    return ok && fonts && scale && blur && lifetime ? 0 : 1;
}
