#include "app_task.h"
#include <wchar.h>

typedef union AppTaskUser {
    TOKEN_USER token;
    BYTE buf[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE];
} AppTaskUser;

static bool task_user(HANDLE process, AppTaskUser *user)
{
    HANDLE token = NULL;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) return false;
    DWORD size = 0;
    bool ok = GetTokenInformation(token, TokenUser, user->buf, sizeof user->buf, &size) != 0;
    CloseHandle(token);
    return ok;
}

static bool task_owned(HANDLE process, DWORD pid)
{
    DWORD own_session = 0, other_session = 0;
    if (!ProcessIdToSessionId(GetCurrentProcessId(), &own_session) ||
        !ProcessIdToSessionId(pid, &other_session) || !own_session || own_session != other_session) return false;
    AppTaskUser own, other;
    return task_user(GetCurrentProcess(), &own) && task_user(process, &other) &&
           EqualSid(own.token.User.Sid, other.token.User.Sid);
}

static bool task_executable(HANDLE process, const Item *item)
{
    wchar_t path[PATH_CAP];
    DWORD len = ARRAYSIZE(path);
    if (!QueryFullProcessImageNameW(process, 0, path, &len) || !len) return false;
    if (item && item->match_exe[0] && _wcsicmp(item->match_exe, path)) return false;
    const wchar_t *slash = wcsrchr(path, L'\\');
    const wchar_t *name = slash ? slash + 1 : path;
    static const wchar_t *const hosts[] = {
        L"explorer.exe", L"ApplicationFrameHost.exe", L"ShellExperienceHost.exe",
        L"StartMenuExperienceHost.exe", L"SearchHost.exe", L"SearchApp.exe",
        L"RuntimeBroker.exe", L"Taskmgr.exe", L"taskhostw.exe", L"sihost.exe",
        L"dwm.exe", L"svchost.exe", L"conhost.exe", L"OpenConsole.exe",
        L"dllhost.exe", L"rundll32.exe", L"backgroundTaskHost.exe",
    };
    for (size_t i = 0; i < ARRAYSIZE(hosts); i++)
        if (!_wcsicmp(name, hosts[i])) return false;
    return true;
}

static bool task_identity(HANDLE process, AppTaskTarget target, FILETIME *created)
{
    DWORD current = 0, shell_pid = 0;
    HWND shell = GetShellWindow();
    if (shell) GetWindowThreadProcessId(shell, &shell_pid);
    HWND root = GetAncestor(target.window, GA_ROOT);
    if (!target.pid || target.pid == shell_pid || target.pid == GetCurrentProcessId() ||
        root != target.window || !GetWindowThreadProcessId(target.window, &current) ||
        current != target.pid || GetProcessId(process) != target.pid ||
        WaitForSingleObject(process, 0) != WAIT_TIMEOUT) return false;
    BOOL critical = TRUE;
    FILETIME exit_time, kernel, user;
    return IsProcessCritical(process, &critical) && !critical &&
           GetProcessTimes(process, created, &exit_time, &kernel, &user);
}

bool apps_task_target(const Item *item, AppTaskTarget *target)
{
    *target = (AppTaskTarget){0};
    if (!item || item->kind != ITEM_APP || item->nwin <= 0 || item->nwin > ITEM_MAX_WINDOWS) return false;
    AppTaskTarget next = {0};
    for (int i = 0; i < item->nwin; i++) {
        DWORD pid = 0;
        if (!GetWindowThreadProcessId(item->wins[i], &pid) || !pid) continue;
        if (next.pid && next.pid != pid) return false;
        if (!next.pid) {
            next.pid = pid;
            next.window = item->wins[i];
        }
    }
    if (!next.pid || next.pid == GetCurrentProcessId()) return false;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE | PROCESS_TERMINATE, FALSE, next.pid);
    if (!process) return false;
    bool ok = task_identity(process, next, &next.created) && task_owned(process, next.pid) && task_executable(process, item);
    CloseHandle(process);
    if (ok) *target = next;
    return ok;
}

HANDLE apps_task_open(const AppTaskTarget *target)
{
    if (!target->pid || target->pid == GetCurrentProcessId()) return NULL;
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE | PROCESS_TERMINATE, FALSE, target->pid);
    if (!process) return NULL;
    FILETIME created;
    if (task_identity(process, *target, &created) && !CompareFileTime(&created, &target->created) &&
        task_owned(process, target->pid) && task_executable(process, NULL)) return process;
    CloseHandle(process);
    return NULL;
}

bool apps_task_terminate(HANDLE process, const AppTaskTarget *target)
{
    FILETIME created;
    return process && target->pid != GetCurrentProcessId() &&
           task_identity(process, *target, &created) && !CompareFileTime(&created, &target->created) &&
           TerminateProcess(process, 1);
}
