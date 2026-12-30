#include "keys.h"
#include "core/platform.h"
#include "search/quicklook_model.h"

static struct {
    HWND   target;
    UINT   message;
    volatile LONG wanted;
    HANDLE thread, ready;
    DWORD  thread_id;
    DWORD  windows_key;
    unsigned volume_down;
    volatile LONG switching;
    DWORD  typed_at;
    bool   swallowed[256];
} k;

static bool changes_layout(DWORD key)
{
    return key == VK_SPACE || key == VK_LWIN || key == VK_RWIN || (key >= VK_LSHIFT && key <= VK_RMENU);
}

static void cancel_menu_tap(void)
{
    INPUT unused[2] = {0};
    unused[0].type = unused[1].type = INPUT_KEYBOARD;
    unused[0].ki.wVk = unused[1].ki.wVk = 0xE8;
    unused[1].ki.dwFlags = KEYEVENTF_KEYUP;
    send_shortcut_input(unused, 2);
}

static bool above_tab(const KBDLLHOOKSTRUCT *event)
{
    return event->scanCode ? event->scanCode == 0x29 && !(event->flags & LLKHF_EXTENDED) : event->vkCode == VK_OEM_3;
}

static wchar_t typed_character(const KBDLLHOOKSTRUCT *event)
{
    BYTE state[256] = {0};
    if (GetAsyncKeyState(VK_SHIFT) & 0x8000) state[VK_SHIFT] = 0x80;
    if (GetKeyState(VK_CAPITAL) & 1) state[VK_CAPITAL] = 1;
    HWND front = GetForegroundWindow();
    HKL layout = GetKeyboardLayout(front ? GetWindowThreadProcessId(front, NULL) : 0);
    wchar_t text[4] = {0};
    int n = ToUnicodeEx(event->vkCode, event->scanCode, state, text, 4, 4, layout);
    return n == 1 && text[0] >= 32 ? text[0] : 0;
}

static bool switcher_key_event(const KBDLLHOOKSTRUCT *event, bool up)
{
    DWORD key = event->vkCode;
    if (up) {
        if (key < 256 && k.swallowed[key]) {
            k.swallowed[key] = false;
            return true;
        }
        if (k.switching && (key == VK_LMENU || key == VK_RMENU || key == VK_MENU)) {
            InterlockedExchange(&k.switching, 0);
            PostMessageW(k.target, k.message, KEYS_SWITCHER, MAKELPARAM(VK_MENU, 0));
        }
        return false;
    }
    if ((key >= VK_LSHIFT && key <= VK_RMENU) || key == VK_SHIFT || key == VK_MENU || key == VK_CAPITAL)
        return false;
    bool alt = (event->flags & LLKHF_ALTDOWN) != 0;
    bool cycle = above_tab(event), steps = key == VK_TAB || cycle;
    if (k.switching) {
        if (!alt || key == VK_LWIN || key == VK_RWIN) {
            InterlockedExchange(&k.switching, 0);
            PostMessageW(k.target, k.message, KEYS_SWITCHER, MAKELPARAM(VK_ESCAPE, 0));
            return false;
        }
    } else {
        SHORT blocking = GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN);
        if (!(k.wanted & KEYS_SWITCHER) || !steps || !alt || (blocking & 0x8000)) return false;
        InterlockedExchange(&k.switching, 1);
    }
    wchar_t typed = steps ? (wchar_t)((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0) : typed_character(event);
    if (steps) cancel_menu_tap();
    if (key < 256) k.swallowed[key] = true;
    if (key == VK_ESCAPE) InterlockedExchange(&k.switching, 0);
    PostMessageW(k.target, k.message, KEYS_SWITCHER, MAKELPARAM(cycle ? VK_OEM_3 : key, typed));
    return true;
}

static HWND focused_file_view(void)
{
    HWND front = GetForegroundWindow();
    GUITHREADINFO gui = { .cbSize = sizeof gui };
    if (!front || !GetGUIThreadInfo(GetWindowThreadProcessId(front, NULL), &gui) || !gui.hwndFocus ||
        (gui.flags & (GUI_INMENUMODE | GUI_INMOVESIZE))) return NULL;
    wchar_t focus[32] = L"", parent[32] = L"";
    HWND view = GetParent(gui.hwndFocus);
    GetClassNameW(gui.hwndFocus, focus, ARRAYSIZE(focus));
    GetClassNameW(view, parent, ARRAYSIZE(parent));
    return !wcscmp(parent, L"SHELLDLL_DefView") &&
           (!wcscmp(focus, L"DirectUIHWND") || !wcscmp(focus, L"SysListView32")) ? view : NULL;
}

static bool quicklook_key_event(const KBDLLHOOKSTRUCT *event)
{
    DWORD key = event->vkCode;
    if (key != VK_SPACE) {
        if ((key >= '0' && key <= 'Z') || key >= VK_OEM_1 || (key >= VK_NUMPAD0 && key <= VK_DIVIDE))
            k.typed_at = event->time;
        return false;
    }
    if (k.swallowed[VK_SPACE]) return true;
    SHORT held = GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_MENU) | GetAsyncKeyState(VK_SHIFT) |
                 GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN);
    DWORD quiet = k.typed_at ? event->time - k.typed_at : LOOK_TYPING_MS;
    HWND view = look_starts(true, (held & 0x8000) != 0, quiet) ? focused_file_view() : NULL;
    if (!view) return false;
    k.swallowed[VK_SPACE] = true;
    PostMessageW(k.target, k.message, KEYS_QUICKLOOK, (LPARAM)view);
    return true;
}

static LRESULT CALLBACK key_event(int code, WPARAM wp, LPARAM lp)
{
    const KBDLLHOOKSTRUCT *event = (const KBDLLHOOKSTRUCT *)lp;
    if (code != HC_ACTION) return CallNextHookEx(NULL, code, wp, lp);
    DWORD key = event->vkCode;
    bool up = (event->flags & LLKHF_UP) != 0;
    if ((k.wanted & KEYS_LAYOUT) && changes_layout(key)) PostMessageW(k.target, k.message, KEYS_LAYOUT, up);
    if (event->dwExtraInfo == (ULONG_PTR)send_shortcut_input) return CallNextHookEx(NULL, code, wp, lp);
    if (switcher_key_event(event, up)) return 1;
    if ((k.wanted & KEYS_QUICKLOOK) && !up && quicklook_key_event(event)) return 1;
    if ((k.wanted & KEYS_INDICATORS) &&
        (up ? key == VK_CAPITAL : key >= VK_MEDIA_NEXT_TRACK && key <= VK_MEDIA_PLAY_PAUSE))
        PostMessageW(k.target, k.message, KEYS_INDICATORS, (LPARAM)key);
    if (key >= VK_VOLUME_MUTE && key <= VK_VOLUME_UP) {
        unsigned bit = 1u << (key - VK_VOLUME_MUTE);
        bool held = (k.volume_down & bit) != 0;
        if (up ? !held : !(k.wanted & KEYS_VOLUME)) return CallNextHookEx(NULL, code, wp, lp);
        if (up) k.volume_down &= ~bit;
        else {
            k.volume_down |= bit;
            if (!held || key != VK_VOLUME_MUTE) PostMessageW(k.target, k.message, KEYS_VOLUME, (LPARAM)key);
        }
        return 1;
    }
    if (k.windows_key && key == k.windows_key) {
        if (up) {
            k.windows_key = 0;
            PostMessageW(k.target, k.message, KEYS_LAUNCHER, 0);
        }
        return 1;
    }
    if (k.windows_key && !up && key != VK_LWIN && key != VK_RWIN) {
        INPUT chord[2] = {0};
        chord[0].type = chord[1].type = INPUT_KEYBOARD;
        chord[0].ki.wVk = (WORD)k.windows_key;
        chord[0].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
        chord[1].ki.wVk = (WORD)key;
        chord[1].ki.wScan = (WORD)event->scanCode;
        if (event->flags & LLKHF_EXTENDED) chord[1].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
        k.windows_key = 0;
        if (send_shortcut_input(chord, 2) == 2) return 1;
    } else if (!up && (k.wanted & KEYS_LAUNCHER) && (key == VK_LWIN || key == VK_RWIN)) {
        SHORT other_win = GetAsyncKeyState(key == VK_LWIN ? VK_RWIN : VK_LWIN);
        SHORT held = GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_MENU) |
                     GetAsyncKeyState(VK_SHIFT) | other_win;
        if (!(held & 0x8000)) {
            k.windows_key = key;
            return 1;
        }
    } else if (up && (key == VK_LWIN || key == VK_RWIN)) {
        k.windows_key = 0;
    }
    return CallNextHookEx(NULL, code, wp, lp);
}

static DWORD WINAPI key_thread(void *unused)
{
    (void)unused;
    MSG msg;
    PeekMessageW(&msg, NULL, WM_USER, WM_USER, PM_NOREMOVE);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST);
    HHOOK hook = SetWindowsHookExW(WH_KEYBOARD_LL, key_event, GetModuleHandleW(NULL), 0);
    if (!hook) trace("keys: keyboard hook unavailable (%lu)", GetLastError());
    SetEvent(k.ready);
    while (hook && GetMessageW(&msg, NULL, 0, 0) > 0) DispatchMessageW(&msg);
    if (hook) UnhookWindowsHookEx(hook);
    k.windows_key = 0;
    k.volume_down = 0;
    k.switching = 0;
    memset(k.swallowed, 0, sizeof k.swallowed);
    return 0;
}

static void stop(void)
{
    PostThreadMessageW(k.thread_id, WM_QUIT, 0, 0);
    WaitForSingleObject(k.thread, 1000);
    CloseHandle(k.thread);
    k.thread = NULL;
}

void keys_replay_space(void)
{
    INPUT space[2] = {0};
    space[0].type = space[1].type = INPUT_KEYBOARD;
    space[0].ki.wVk = space[1].ki.wVk = VK_SPACE;
    space[1].ki.dwFlags = KEYEVENTF_KEYUP;
    send_shortcut_input(space, 2);
}

void keys_switch_end(void) { InterlockedExchange(&k.switching, 0); }

void keys_apply(HWND target, UINT message, unsigned wanted)
{
    k.target = target;
    k.message = message;
    InterlockedExchange(&k.wanted, (LONG)wanted);
    if (k.thread && (!wanted || WaitForSingleObject(k.thread, 0) == WAIT_OBJECT_0)) stop();
    if (!wanted || k.thread) return;
    if (!k.ready && !(k.ready = CreateEventW(NULL, FALSE, FALSE, NULL))) return;
    k.thread = CreateThread(NULL, 64 * 1024, key_thread, NULL, STACK_SIZE_PARAM_IS_A_RESERVATION, &k.thread_id);
    if (k.thread) WaitForSingleObject(k.ready, 1000);
}
