#include "system.h"
#include "core/platform.h"
#include <string.h>
#include <wchar.h>
#include <wctype.h>

void keyboard_describe(HKL hkl, KbLayout *out)
{
    memset(out, 0, sizeof *out);
    out->hkl = hkl;
    LCID lcid = MAKELCID(LOWORD((UINT_PTR)hkl), SORT_DEFAULT);
    wchar_t loc[LOCALE_NAME_MAX_LENGTH] = L"";
    if (LCIDToLocaleName(lcid, loc, LOCALE_NAME_MAX_LENGTH, 0)) {
        GetLocaleInfoEx(loc, LOCALE_SLOCALIZEDDISPLAYNAME, out->name, 96);
        GetLocaleInfoEx(loc, LOCALE_SISO639LANGNAME, out->code, 8);
        if (!GetLocaleInfoEx(loc, LOCALE_SISO3166CTRYNAME, out->country, 4)) out->country[0] = 0;
    }
    if (!out->name[0]) wcscpy(out->name, L"Keyboard");
    for (wchar_t *c = out->code; *c; c++) *c = (wchar_t)towupper(*c);
    if (!out->code[0]) wcscpy(out->code, L"KB");
}

int keyboard_layouts(KbLayout *out, int cap)
{
    HKL list[32];
    int n = GetKeyboardLayoutList(32, list);
    if (n > cap) n = cap;
    for (int i = 0; i < n; i++) keyboard_describe(list[i], &out[i]);
    return n;
}

HKL keyboard_current(HWND fg)
{
    DWORD tid = fg ? GetWindowThreadProcessId(fg, NULL) : 0;
    return GetKeyboardLayout(tid);
}

void keyboard_activate(HWND fg, HKL hkl)
{
    if (fg) PostMessageW(fg, WM_INPUTLANGCHANGEREQUEST, 0, (LPARAM)hkl);
    ActivateKeyboardLayout(hkl, 0);
}

void keyboard_emoji(void)
{
    send_chord(VK_LWIN, 0, VK_OEM_PERIOD);
}
