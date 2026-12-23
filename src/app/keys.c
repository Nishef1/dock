#include "keys.h"
#include "core/platform.h"

static struct {
    HWND   target;
    UINT   message;
    volatile LONG wanted;
    HANDLE thread, ready;
    DWORD  thread_id;
    DWORD  windows_key;
    unsigned volume_down;
} k;

static bool changes_layout(DWORD key)
{
    return key == VK_SPACE || key == VK_LWIN || key == VK_RWIN || (key >= VK_LSHIFT && key <= VK_RMENU);
}

static LRESULT CALLBACK key_event(int code, WPARAM wp, LPARAM lp)
{
    const KBDLLHOOKSTRUCT *event = (const KBDLLHOOKSTRUCT *)lp;
    if (code != HC_ACTION) return CallNextHookEx(NULL, code, wp, lp);
    DWORD key = event->vkCode;
    bool up = (event->flags & LLKHF_UP) != 0;
    if ((k.wanted & KEYS_LAYOUT) && changes_layout(key)) PostMessageW(k.target, k.message, KEYS_LAYOUT, up);
    if (event->dwExtraInfo == (ULONG_PTR)send_shortcut_input) return CallNextHookEx(NULL, code, wp, lp);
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
    if (k.windows_key && !up) {
        INPUT chord[2] = {0};
        chord[0].type = chord[1].type = INPUT_KEYBOARD;
        chord[0].ki.wVk = (WORD)k.windows_key;
        chord[1].ki.wVk = (WORD)key;
        chord[1].ki.wScan = (WORD)event->scanCode;
        if (event->flags & LLKHF_EXTENDED) chord[1].ki.dwFlags = KEYEVENTF_EXTENDEDKEY;
        k.windows_key = 0;
        if (send_shortcut_input(chord, 2) == 2) return 1;
    } else if (!up && (k.wanted & KEYS_LAUNCHER) && (key == VK_LWIN || key == VK_RWIN)) {
        SHORT held = GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_MENU) |
                     GetAsyncKeyState(VK_SHIFT) | GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN);
        if (!(held & 0x8000)) {
            k.windows_key = key;
            return 1;
        }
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
    return 0;
}

static void stop(void)
{
    PostThreadMessageW(k.thread_id, WM_QUIT, 0, 0);
    WaitForSingleObject(k.thread, 1000);
    CloseHandle(k.thread);
    k.thread = NULL;
}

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
