#include "shell/app_task.h"
#include <stdio.h>
#include <string.h>
#include <wchar.h>

static void fixture_title(wchar_t *title, size_t cap, DWORD pid)
{
    swprintf(title, cap, L"LiteDock End Task fixture %lu", (unsigned long)pid);
}

static int fixture(void)
{
    wchar_t title[80];
    fixture_title(title, ARRAYSIZE(title), GetCurrentProcessId());
    HWND window = CreateWindowExW(0, L"STATIC", title, WS_OVERLAPPEDWINDOW,
                                  40, 40, 240, 120, NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!window) return 1;
    ShowWindow(window, SW_SHOWNOACTIVATE);
    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) DispatchMessageW(&msg);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--fixture-window")) return fixture();
    wchar_t exe[PATH_CAP], cmd[] = L"app-task-test --fixture-window";
    DWORD len = GetModuleFileNameW(NULL, exe, ARRAYSIZE(exe));
    if (!len || len >= ARRAYSIZE(exe)) return 1;
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION child = {0};
    if (!CreateProcessW(exe, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &child)) return 1;
    CloseHandle(child.hThread);
    wchar_t title[80];
    fixture_title(title, ARRAYSIZE(title), child.dwProcessId);
    HWND window = NULL;
    for (int i = 0; i < 100 && !window; i++) {
        window = FindWindowW(L"STATIC", title);
        if (!window) Sleep(25);
    }
    Item item = {0};
    item.nwin = 1;
    item.wins[0] = window;
    AppTaskTarget target = {0};
    bool ok = window && apps_task_target(&item, &target) && target.pid == child.dwProcessId;
    if (ok) {
        AppTaskTarget stale = target;
        stale.created.dwLowDateTime ^= 1u;
        HANDLE wrong = apps_task_open(&stale);
        ok = !wrong && WaitForSingleObject(child.hProcess, 0) == WAIT_TIMEOUT;
        if (wrong) CloseHandle(wrong);
    }
    if (ok) {
        HWND own = CreateWindowExW(0, L"STATIC", L"LiteDock own process fixture", WS_OVERLAPPEDWINDOW,
                                   0, 0, 10, 10, NULL, NULL, GetModuleHandleW(NULL), NULL);
        AppTaskTarget unexpected;
        item.nwin = 2;
        item.wins[1] = own;
        ok = own && !apps_task_target(&item, &unexpected);
        item.nwin = 1;
        item.wins[0] = own;
        ok = ok && !apps_task_target(&item, &unexpected);
        if (own) DestroyWindow(own);
    }
    if (ok) {
        HANDLE process = apps_task_open(&target);
        ok = process && apps_task_terminate(process, &target) &&
             WaitForSingleObject(child.hProcess, 3000) == WAIT_OBJECT_0;
        if (process) CloseHandle(process);
    }
    if (WaitForSingleObject(child.hProcess, 0) == WAIT_TIMEOUT) TerminateProcess(child.hProcess, 1);
    CloseHandle(child.hProcess);
    if (!ok) fputs("End Task did not safely validate and stop its disposable fixture\n", stderr);
    return ok ? 0 : 1;
}
