/*
 * input.c - keyboard layouts (the menu bar's input menu) and the emoji shortcut.
 */
#include "system.h"
#include <string.h>
#include <wchar.h>
#include <wctype.h>

int keyboard_layouts(KbLayout *out, int cap)
{
    HKL list[32];
    int n = GetKeyboardLayoutList(32, list);
    if (n > cap) n = cap;
    for (int i = 0; i < n; i++) {
        KbLayout *k = &out[i];
        memset(k, 0, sizeof *k);
        k->hkl = list[i];
        LCID lcid = MAKELCID(LOWORD((UINT_PTR)list[i]), SORT_DEFAULT);
        wchar_t loc[LOCALE_NAME_MAX_LENGTH] = L"";
        if (LCIDToLocaleName(lcid, loc, LOCALE_NAME_MAX_LENGTH, 0)) {
            GetLocaleInfoEx(loc, LOCALE_SLOCALIZEDDISPLAYNAME, k->name, 96);
            GetLocaleInfoEx(loc, LOCALE_SISO639LANGNAME, k->code, 8);
        }
        if (!k->name[0]) wcscpy(k->name, L"Keyboard");
        for (wchar_t *c = k->code; *c; c++) *c = (wchar_t)towupper(*c);
        if (!k->code[0]) wcscpy(k->code, L"KB");
    }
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
    INPUT in[4];
    memset(in, 0, sizeof in);
    for (int i = 0; i < 4; i++) {
        in[i].type = INPUT_KEYBOARD;
        in[i].ki.wVk = i == 0 || i == 3 ? VK_LWIN : VK_OEM_PERIOD;
        in[i].ki.dwFlags = (i == 0 || i == 3 ? KEYEVENTF_EXTENDEDKEY : 0) |
                           (i >= 2 ? KEYEVENTF_KEYUP : 0);
    }
    SendInput(4, in, sizeof(INPUT));
}
