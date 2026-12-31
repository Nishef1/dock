#define COBJMACROS
#include "tools.h"
#include "app/app.h"
#include "core/platform.h"
#include "ui/ui.h"
#include <shlobj.h>
#include <wincodec.h>
#include <windowsx.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { TOOL_PICKER = 0, TOOL_SHOT = 1, TOOL_SHOT_SAVE = 2 };

static struct {
    HWND     hwnd;
    int      mode;
    int      vx, vy, vw, vh;
    HDC      mem_dc, dim_dc, back_dc;
    HBITMAP  mem_bmp, dim_bmp, back_bmp;
    HGDIOBJ  old_mem, old_dim, old_back;
    uint32_t *px, *dim_px;
    POINT    cur, drag_start;
    bool     dragging, done;
} T;

static void cleanup(void)
{
    if (T.hwnd) {
        DestroyWindow(T.hwnd);
        T.hwnd = NULL;
    }
    if (T.mem_dc) {
        SelectObject(T.mem_dc, T.old_mem);
        DeleteDC(T.mem_dc);
        T.mem_dc = NULL;
    }
    if (T.dim_dc) {
        SelectObject(T.dim_dc, T.old_dim);
        DeleteDC(T.dim_dc);
        T.dim_dc = NULL;
    }
    if (T.back_dc) {
        SelectObject(T.back_dc, T.old_back);
        DeleteDC(T.back_dc);
        T.back_dc = NULL;
    }
    if (T.mem_bmp) { DeleteObject(T.mem_bmp); T.mem_bmp = NULL; }
    if (T.dim_bmp) { DeleteObject(T.dim_bmp); T.dim_bmp = NULL; }
    if (T.back_bmp) { DeleteObject(T.back_bmp); T.back_bmp = NULL; }
    T.px = T.dim_px = NULL;
}

static bool capture_screen(bool need_dim)
{
    T.vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    T.vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    T.vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    T.vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (T.vw <= 0 || T.vh <= 0) return false;
    HDC scr = GetDC(NULL);
    if (!scr) return false;
    BITMAPINFO bi = {0};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = T.vw;
    bi.bmiHeader.biHeight = -T.vh;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;

    T.mem_dc = CreateCompatibleDC(scr);
    T.back_dc = CreateCompatibleDC(scr);
    T.mem_bmp = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, (void **)&T.px, NULL, 0);
    T.back_bmp = CreateCompatibleBitmap(scr, T.vw, T.vh);
    bool ok = T.mem_dc && T.back_dc && T.mem_bmp && T.back_bmp && T.px;
    if (ok) {
        T.old_mem = SelectObject(T.mem_dc, T.mem_bmp);
        T.old_back = SelectObject(T.back_dc, T.back_bmp);
        BitBlt(T.mem_dc, 0, 0, T.vw, T.vh, scr, T.vx, T.vy, SRCCOPY | CAPTUREBLT);
        if (need_dim) {
            T.dim_dc = CreateCompatibleDC(scr);
            T.dim_bmp = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, (void **)&T.dim_px, NULL, 0);
            if (T.dim_dc && T.dim_bmp && T.dim_px) {
                T.old_dim = SelectObject(T.dim_dc, T.dim_bmp);
                size_t total = (size_t)T.vw * (size_t)T.vh;
                for (size_t i = 0; i < total; i++) {
                    uint32_t c = T.px[i];
                    uint32_t r = ((c >> 16) & 0xFFu) * 140u / 255u;
                    uint32_t g = ((c >> 8) & 0xFFu) * 140u / 255u;
                    uint32_t b = (c & 0xFFu) * 140u / 255u;
                    T.dim_px[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
                }
            }
        }
    }
    ReleaseDC(NULL, scr);
    return ok;
}

static uint32_t sample_pixel(int x, int y)
{
    if (!T.px) return 0;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= T.vw) x = T.vw - 1;
    if (y >= T.vh) y = T.vh - 1;
    return T.px[(size_t)y * (size_t)T.vw + (size_t)x];
}

static void draw_round_box(HDC dc, RECT r, COLORREF fill, COLORREF border, int radius)
{
    HBRUSH br = CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    HGDIOBJ ob = SelectObject(dc, br);
    HGDIOBJ op = SelectObject(dc, pen);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, radius, radius);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(br);
    DeleteObject(pen);
}

static void paint_picker(HDC dc)
{
    BitBlt(T.back_dc, 0, 0, T.vw, T.vh, T.mem_dc, 0, 0, SRCCOPY);
    int cx = T.cur.x, cy = T.cur.y;
    uint32_t col = sample_pixel(cx, cy);
    int rr = (int)((col >> 16) & 0xFFu), gg = (int)((col >> 8) & 0xFFu), bb = (int)(col & 0xFFu);

    const int cells = 11, zoom = 12, box = cells * zoom;
    int lx = cx + 22, ly = cy + 22;
    if (lx + box + 18 > T.vw) lx = cx - box - 26;
    if (ly + box + 64 > T.vh) ly = cy - box - 68;
    if (lx < 4) lx = 4;
    if (ly < 4) ly = 4;

    RECT frame = { lx - 4, ly - 4, lx + box + 4, ly + box + 48 };
    draw_round_box(T.back_dc, frame, RGB(24, 24, 28), RGB(95, 95, 105), 14);

    for (int gy = 0; gy < cells; gy++) {
        for (int gx = 0; gx < cells; gx++) {
            uint32_t p = sample_pixel(cx + gx - cells / 2, cy + gy - cells / 2);
            HBRUSH br = CreateSolidBrush(RGB((p >> 16) & 0xFFu, (p >> 8) & 0xFFu, p & 0xFFu));
            RECT pr = { lx + gx * zoom, ly + gy * zoom, lx + (gx + 1) * zoom - 1, ly + (gy + 1) * zoom - 1 };
            FillRect(T.back_dc, &pr, br);
            DeleteObject(br);
        }
    }
    int mid = cells / 2;
    RECT center = { lx + mid * zoom - 1, ly + mid * zoom - 1, lx + (mid + 1) * zoom, ly + (mid + 1) * zoom };
    HBRUSH hollow = (HBRUSH)GetStockObject(NULL_BRUSH);
    HPEN wp = CreatePen(PS_SOLID, 2, RGB(255, 255, 255));
    HGDIOBJ ob = SelectObject(T.back_dc, hollow);
    HGDIOBJ op = SelectObject(T.back_dc, wp);
    Rectangle(T.back_dc, center.left, center.top, center.right, center.bottom);
    SelectObject(T.back_dc, ob);
    SelectObject(T.back_dc, op);
    DeleteObject(wp);

    RECT sw = { lx + 2, ly + box + 10, lx + 30, ly + box + 38 };
    draw_round_box(T.back_dc, sw, RGB(rr, gg, bb), RGB(220, 220, 225), 8);

    wchar_t hex[16], rgb[32];
    swprintf(hex, ARRAYSIZE(hex), L"#%02X%02X%02X", rr, gg, bb);
    swprintf(rgb, ARRAYSIZE(rgb), L"%d, %d, %d", rr, gg, bb);
    SetBkMode(T.back_dc, TRANSPARENT);
    HFONT f1 = CreateFontW(-15, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HFONT f2 = CreateFontW(-12, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    HGDIOBJ of = SelectObject(T.back_dc, f1);
    SetTextColor(T.back_dc, RGB(248, 248, 252));
    TextOutW(T.back_dc, lx + 38, ly + box + 8, hex, (int)wcslen(hex));
    SelectObject(T.back_dc, f2);
    SetTextColor(T.back_dc, RGB(180, 182, 190));
    TextOutW(T.back_dc, lx + 38, ly + box + 25, rgb, (int)wcslen(rgb));
    SelectObject(T.back_dc, of);
    DeleteObject(f1);
    DeleteObject(f2);
    BitBlt(dc, 0, 0, T.vw, T.vh, T.back_dc, 0, 0, SRCCOPY);
}

static RECT selection_rect(void)
{
    RECT r = {
        T.drag_start.x < T.cur.x ? T.drag_start.x : T.cur.x,
        T.drag_start.y < T.cur.y ? T.drag_start.y : T.cur.y,
        T.drag_start.x > T.cur.x ? T.drag_start.x : T.cur.x,
        T.drag_start.y > T.cur.y ? T.drag_start.y : T.cur.y
    };
    if (r.left < 0) r.left = 0;
    if (r.top < 0) r.top = 0;
    if (r.right > T.vw) r.right = T.vw;
    if (r.bottom > T.vh) r.bottom = T.vh;
    return r;
}

static void paint_shot(HDC dc)
{
    BitBlt(T.back_dc, 0, 0, T.vw, T.vh, T.dim_dc ? T.dim_dc : T.mem_dc, 0, 0, SRCCOPY);
    if (T.dragging) {
        RECT r = selection_rect();
        int rw = r.right - r.left, rh = r.bottom - r.top;
        if (rw > 0 && rh > 0) {
            BitBlt(T.back_dc, r.left, r.top, rw, rh, T.mem_dc, r.left, r.top, SRCCOPY);
            HBRUSH hollow = (HBRUSH)GetStockObject(NULL_BRUSH);
            HPEN pen = CreatePen(PS_SOLID, 2, RGB(59, 130, 246));
            HGDIOBJ ob = SelectObject(T.back_dc, hollow);
            HGDIOBJ op = SelectObject(T.back_dc, pen);
            Rectangle(T.back_dc, r.left, r.top, r.right, r.bottom);
            SelectObject(T.back_dc, ob);
            SelectObject(T.back_dc, op);
            DeleteObject(pen);
            wchar_t dim[32];
            swprintf(dim, ARRAYSIZE(dim), L"%d \x00D7 %d", rw, rh);
            int bx = r.left, by = r.top - 28;
            if (by < 6) by = r.bottom + 8;
            if (bx + 92 > T.vw) bx = T.vw - 96;
            RECT pill = { bx, by, bx + 90, by + 22 };
            draw_round_box(T.back_dc, pill, RGB(24, 24, 28), RGB(59, 130, 246), 10);
            SetBkMode(T.back_dc, TRANSPARENT);
            SetTextColor(T.back_dc, RGB(245, 245, 250));
            HFONT f = CreateFontW(-12, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
            HGDIOBJ of = SelectObject(T.back_dc, f);
            DrawTextW(T.back_dc, dim, -1, &pill, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            SelectObject(T.back_dc, of);
            DeleteObject(f);
        }
    }
    BitBlt(dc, 0, 0, T.vw, T.vh, T.back_dc, 0, 0, SRCCOPY);
}

static bool save_region_png(RECT r)
{
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return false;
    wchar_t desk[MAX_PATH], path[MAX_PATH];
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_DESKTOPDIRECTORY, NULL, 0, desk))) return false;
    SYSTEMTIME st;
    GetLocalTime(&st);
    swprintf(path, ARRAYSIZE(path), L"%ls\\Screenshot %04u-%02u-%02u %02u-%02u-%02u.png",
             desk, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
    IWICImagingFactory *fac = NULL;
    IWICBitmapEncoder *enc = NULL;
    IWICBitmapFrameEncode *frame = NULL;
    IWICStream *stream = NULL;
    HRESULT hr = CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory, (void **)&fac);
    if (SUCCEEDED(hr)) hr = IWICImagingFactory_CreateStream(fac, &stream);
    if (SUCCEEDED(hr)) hr = IWICStream_InitializeFromFilename(stream, path, GENERIC_WRITE);
    if (SUCCEEDED(hr)) hr = IWICImagingFactory_CreateEncoder(fac, &GUID_ContainerFormatPng, NULL, &enc);
    if (SUCCEEDED(hr)) hr = IWICBitmapEncoder_Initialize(enc, (IStream *)stream, WICBitmapEncoderNoCache);
    if (SUCCEEDED(hr)) hr = IWICBitmapEncoder_CreateNewFrame(enc, &frame, NULL);
    if (SUCCEEDED(hr)) hr = IWICBitmapFrameEncode_Initialize(frame, NULL);
    if (SUCCEEDED(hr)) hr = IWICBitmapFrameEncode_SetSize(frame, (UINT)w, (UINT)h);
    WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGR;
    if (SUCCEEDED(hr)) hr = IWICBitmapFrameEncode_SetPixelFormat(frame, &fmt);
    if (SUCCEEDED(hr)) {
        UINT stride = (UINT)T.vw * 4u;
        BYTE *row = (BYTE *)T.px + ((size_t)r.top * (size_t)T.vw + (size_t)r.left) * 4u;
        hr = IWICBitmapFrameEncode_WritePixels(frame, (UINT)h, stride, (UINT)h * stride, row);
    }
    if (SUCCEEDED(hr)) hr = IWICBitmapFrameEncode_Commit(frame);
    if (SUCCEEDED(hr)) hr = IWICBitmapEncoder_Commit(enc);
    if (frame) IWICBitmapFrameEncode_Release(frame);
    if (enc) IWICBitmapEncoder_Release(enc);
    if (stream) IWICStream_Release(stream);
    if (fac) IWICImagingFactory_Release(fac);
    return SUCCEEDED(hr);
}

static bool copy_region_dib(RECT r)
{
    int w = r.right - r.left, h = r.bottom - r.top;
    if (w <= 0 || h <= 0) return false;
    SIZE_T img_bytes = (SIZE_T)w * (SIZE_T)h * 4u;
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + img_bytes);
    if (!mem) return false;
    BYTE *dst = GlobalLock(mem);
    if (!dst) { GlobalFree(mem); return false; }
    BITMAPINFOHEADER *bh = (BITMAPINFOHEADER *)dst;
    memset(bh, 0, sizeof *bh);
    bh->biSize = sizeof *bh;
    bh->biWidth = w;
    bh->biHeight = h;
    bh->biPlanes = 1;
    bh->biBitCount = 32;
    bh->biCompression = BI_RGB;
    BYTE *out = dst + sizeof *bh;
    for (int y = 0; y < h; y++) {
        const uint32_t *src = T.px + (size_t)(r.top + (h - 1 - y)) * (size_t)T.vw + (size_t)r.left;
        memcpy(out + (size_t)y * (size_t)w * 4u, src, (size_t)w * 4u);
    }
    GlobalUnlock(mem);
    if (!OpenClipboard(T.hwnd)) { GlobalFree(mem); return false; }
    EmptyClipboard();
    if (!SetClipboardData(CF_DIB, mem)) {
        CloseClipboard();
        GlobalFree(mem);
        return false;
    }
    CloseClipboard();
    return true;
}

static LRESULT CALLBACK tool_proc(HWND h, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        if (T.mode == TOOL_PICKER) paint_picker(dc);
        else paint_shot(dc);
        EndPaint(h, &ps);
        return 0;
    }
    case WM_MOUSEMOVE:
        T.cur.x = GET_X_LPARAM(lp);
        T.cur.y = GET_Y_LPARAM(lp);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONDOWN:
        T.cur.x = GET_X_LPARAM(lp);
        T.cur.y = GET_Y_LPARAM(lp);
        if (T.mode == TOOL_PICKER) {
            uint32_t col = sample_pixel(T.cur.x, T.cur.y);
            wchar_t hex[16];
            swprintf(hex, ARRAYSIZE(hex), L"#%02X%02X%02X",
                     (int)((col >> 16) & 0xFFu), (int)((col >> 8) & 0xFFu), (int)(col & 0xFFu));
            clipboard_set_text(h, hex);
            T.done = true;
            return 0;
        }
        T.drag_start = T.cur;
        T.dragging = true;
        SetCapture(h);
        InvalidateRect(h, NULL, FALSE);
        return 0;
    case WM_LBUTTONUP:
        if (T.mode != TOOL_PICKER && T.dragging) {
            T.cur.x = GET_X_LPARAM(lp);
            T.cur.y = GET_Y_LPARAM(lp);
            T.dragging = false;
            ReleaseCapture();
            RECT r = selection_rect();
            if (r.right - r.left >= 4 && r.bottom - r.top >= 4) {
                copy_region_dib(r);
                if (T.mode == TOOL_SHOT_SAVE) save_region_png(r);
            }
            T.done = true;
        }
        return 0;
    case WM_RBUTTONUP:
    case WM_KEYDOWN:
        if (msg == WM_RBUTTONUP || wp == VK_ESCAPE) T.done = true;
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

static void run_tool(int mode)
{
    if (T.hwnd) return;
    T.mode = mode;
    T.dragging = T.done = false;
    if (!capture_screen(mode != TOOL_PICKER)) {
        cleanup();
        return;
    }
    static bool registered;
    if (!registered) {
        WNDCLASSEXW wc = {0};
        wc.cbSize = sizeof wc;
        wc.hInstance = app.inst;
        wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_CROSS);
        wc.lpfnWndProc = tool_proc;
        wc.lpszClassName = L"DockToolOverlay";
        RegisterClassExW(&wc);
        registered = true;
    }
    POINT p;
    GetCursorPos(&p);
    T.cur.x = p.x - T.vx;
    T.cur.y = p.y - T.vy;
    T.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"DockToolOverlay", APP_NAME,
                             WS_POPUP | WS_VISIBLE, T.vx, T.vy, T.vw, T.vh, NULL, NULL, app.inst, NULL);
    if (!T.hwnd) {
        cleanup();
        return;
    }
    SetForegroundWindow(T.hwnd);
    SetFocus(T.hwnd);
    InvalidateRect(T.hwnd, NULL, FALSE);
    MSG msg;
    while (!T.done && GetMessageW(&msg, NULL, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    cleanup();
}

void tools_color_picker(void) { run_tool(TOOL_PICKER); }
void tools_screenshot(bool save_file) { run_tool(save_file ? TOOL_SHOT_SAVE : TOOL_SHOT); }
