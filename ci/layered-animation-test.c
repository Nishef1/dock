#include "render/canvas.h"
#include <limits.h>
#include <stdio.h>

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
    canvas_free(&c);
    if (hwnd) DestroyWindow(hwnd);
    return ok ? 0 : 1;
}
