/*
 * common.h - project-wide Windows setup and tiny helpers.
 * Every module includes this first.
 */
#ifndef LITEDOCK_COMMON_H
#define LITEDOCK_COMMON_H

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#ifndef NTDDI_VERSION
#define NTDDI_VERSION 0x0A000000
#endif
#ifndef WINVER
#define WINVER 0x0A00
#endif
#ifndef COBJMACROS
#define COBJMACROS
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>   /* before windows.h, for the network APIs */
#include <windows.h>
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define APP_NAME      L"LiteDock"
#define APP_VERSION   L"3.1.0"
#define PATH_CAP      1024

static inline float clampf(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline float lerpf(float a, float b, float t)
{
    return a + (b - a) * t;
}

/* DPI of a window (falls back to the system DPI on old Windows). */
UINT  win_dpi(HWND h);
/* true when Windows apps use the dark theme */
bool  system_is_dark(void);
/* The configured display, or the primary display if it is unavailable. */
void  display_area(RECT *mon, RECT *work);

#endif
