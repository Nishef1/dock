#include "ai_usage.h"
#include "core/platform.h"
#include "ui/popup.h"
#include "shell/shell.h"
#include "render/canvas.h"
#include <cJSON.h>
#include <shlobj.h>
#include <shlwapi.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#define AI_REFRESH_MS 120000
#define AI_CODEX_REFRESH_MS 300000
#define AI_INPUT_LIMIT (64 * 1024)
#define AI_EPOCH_OFFSET INT64_C(11644473600)
#define AI_CLAUDE_FILE L"claude-usage.json"
#define AI_IMPORT_FILE L"ai-usage.json"

static SRWLOCK usage_lock = SRWLOCK_INIT;
static const wchar_t *const provider_names[AI_BUILTIN_PROVIDERS] = {
    [AI_PROVIDER_CODEX] = L"Codex", [AI_PROVIDER_CLAUDE] = L"Claude Code",
    [AI_PROVIDER_GROK] = L"Grok", [AI_PROVIDER_ANTIGRAVITY] = L"Antigravity",
};
static AiUsage snapshot;
static ULONGLONG last_request, last_codex;
static HWND watch;
static bool allow_path_cli;

typedef struct AiRefresh { bool codex, use_path; } AiRefresh;

int64_t ai_usage_now(void)
{
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    uint64_t ticks = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    return (int64_t)(ticks / UINT64_C(10000000)) - AI_EPOCH_OFFSET;
}

bool ai_usage_path(const wchar_t *name, wchar_t out[PATH_CAP])
{
    return app_data_path(name, out);
}

static const cJSON *field(const cJSON *item, const char *name)
{
    return cJSON_GetObjectItemCaseSensitive(item, name);
}

static int64_t timestamp(const cJSON *value)
{
    if (!cJSON_IsNumber(value) || value->valuedouble <= 0 || value->valuedouble > 4102444800.0) return 0;
    return (int64_t)value->valuedouble;
}

static void window_add(AiUsageProvider *provider, const cJSON *object, bool claude, int duration)
{
    if (provider->windows >= AI_USAGE_WINDOWS) return;
    const cJSON *used = field(object, claude ? "used_percentage" : "usedPercent");
    if (!cJSON_IsNumber(used) || !isfinite(used->valuedouble) || used->valuedouble < 0.0 ||
        (used->valuedouble > 100.0 && (!claude || duration))) return;
    const cJSON *minutes = field(object, "windowDurationMins");
    if (cJSON_IsNumber(minutes) && minutes->valueint > 0 && minutes->valueint <= 525600)
        duration = minutes->valueint;
    provider->window[provider->windows++] = (AiUsageWindow){
        fmin(100.0, used->valuedouble), duration, timestamp(field(object, claude ? "resets_at" : "resetsAt"))
    };
}

static cJSON *read_json_file(const wchar_t *name)
{
    wchar_t path[PATH_CAP];
    if (!ai_usage_path(name, path)) return NULL;
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return NULL;
    LARGE_INTEGER size;
    cJSON *json = NULL;
    if (GetFileSizeEx(file, &size) && size.QuadPart > 0 && size.QuadPart <= AI_INPUT_LIMIT) {
        DWORD bytes = (DWORD)size.QuadPart, got = 0;
        char *buf = malloc((size_t)bytes + 1);
        if (buf && ReadFile(file, buf, bytes, &got, NULL) && got == bytes) {
            buf[got] = 0;
            json = cJSON_ParseWithLengthOpts(buf, (size_t)got + 1, NULL, TRUE);
        }
        free(buf);
    }
    CloseHandle(file);
    return json;
}

static void read_windows(AiUsageProvider *provider, const cJSON *object)
{
    provider->observed_at = timestamp(field(object, "observedAt"));
    if (!provider->observed_at || provider->observed_at > ai_usage_now() + 60) return;
    const cJSON *windows = field(object, "windows"), *window;
    if (!cJSON_IsArray(windows)) return;
    cJSON_ArrayForEach(window, windows) window_add(provider, window, false, 0);
}

static void read_imports(AiUsage *out)
{
    cJSON *claude = read_json_file(AI_CLAUDE_FILE);
    read_windows(&out->provider[1], claude);
    cJSON_Delete(claude);
    cJSON *imports = read_json_file(AI_IMPORT_FILE);
    const cJSON *providers = field(imports, "providers"), *entry;
    if (cJSON_IsArray(providers)) cJSON_ArrayForEach(entry, providers) {
        const cJSON *name = field(entry, "name");
        if (!cJSON_IsString(name) || !name->valuestring) continue;
        AiUsageProvider next = {0};
        if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, name->valuestring, -1, next.name, ARRAYSIZE(next.name)) ||
            !next.name[0] || wcspbrk(next.name, L"\r\n\t")) continue;
        int existing = 0;
        while (existing < out->count && _wcsicmp(next.name, out->provider[existing].name)) existing++;
        if (existing == AI_PROVIDER_GROK || existing == AI_PROVIDER_ANTIGRAVITY) {
            AiUsageProvider *provider = &out->provider[existing];
            if (!provider->windows) read_windows(provider, entry);
        } else if (existing == out->count && out->count < AI_USAGE_PROVIDERS) {
            read_windows(&next, entry);
            if (next.windows) out->provider[out->count++] = next;
        }
    }
    cJSON_Delete(imports);
}

static bool executable_at(wchar_t exe[PATH_CAP], const wchar_t *base, const wchar_t *name)
{
    int n = swprintf(exe, PATH_CAP, L"%ls\\%ls", base, name);
    DWORD attrs = n > 0 && n < PATH_CAP ? GetFileAttributesW(exe) : INVALID_FILE_ATTRIBUTES;
    return attrs != INVALID_FILE_ATTRIBUTES && !(attrs & FILE_ATTRIBUTE_DIRECTORY);
}

static bool tool_at(REFKNOWNFOLDERID folder, const wchar_t *relative, wchar_t exe[PATH_CAP])
{
    PWSTR base = NULL;
    bool found = SUCCEEDED(SHGetKnownFolderPath(folder, KF_FLAG_DEFAULT, NULL, &base)) && base &&
                 executable_at(exe, base, relative);
    CoTaskMemFree(base);
    return found;
}

static bool tool_on_path(const wchar_t *name, wchar_t exe[PATH_CAP])
{
    wchar_t path[32768];
    DWORD size = GetEnvironmentVariableW(L"PATH", path, ARRAYSIZE(path));
    if (!size || size >= ARRAYSIZE(path)) return false;
    wchar_t *context = NULL;
    for (wchar_t *entry = wcstok_s(path, L";", &context); entry; entry = wcstok_s(NULL, L";", &context))
        if (!PathIsRelativeW(entry) && entry[0] != L'"' && executable_at(exe, entry, name)) return true;
    return false;
}

static bool claude_installed(void)
{
    wchar_t exe[PATH_CAP];
    return tool_at(&FOLDERID_Profile, L".local\\bin\\claude.exe", exe) ||
           tool_on_path(L"claude.exe", exe) || tool_on_path(L"claude.cmd", exe);
}

static bool codex_executable(wchar_t exe[PATH_CAP])
{
    return tool_at(&FOLDERID_LocalAppData, L"Programs\\OpenAI\\Codex\\bin\\codex.exe", exe);
}

static bool codex_response(const char *line, AiUsageProvider *out)
{
    cJSON *response = cJSON_Parse(line);
    const cJSON *id = field(response, "id");
    bool matching = cJSON_IsNumber(id) && id->valuedouble == 2.0;
    if (matching) {
        const cJSON *result = field(response, "result");
        const cJSON *limits = field(field(result, "rateLimitsByLimitId"), "codex");
        if (!limits) limits = field(result, "rateLimits");
        window_add(out, field(limits, "primary"), false, 0);
        window_add(out, field(limits, "secondary"), false, 0);
        if (out->windows) out->observed_at = ai_usage_now();
    }
    cJSON_Delete(response);
    return matching;
}

static void codex_exchange(HANDLE input, HANDLE output, HANDLE process, AiUsageProvider *provider)
{
    static const char request[] =
        "{\"id\":1,\"method\":\"initialize\",\"params\":{\"clientInfo\":{\"name\":\"dock\",\"version\":\"1.0.0\"}}}\n"
        "{\"method\":\"initialized\",\"params\":{}}\n"
        "{\"id\":2,\"method\":\"account/rateLimits/read\"}\n";
    DWORD bytes;
    if (!WriteFile(input, request, sizeof request - 1, &bytes, NULL) || bytes != sizeof request - 1) return;
    char *line = malloc(AI_INPUT_LIMIT + 1);
    if (!line) return;
    DWORD filled = 0;
    ULONGLONG until = GetTickCount64() + 12000;
    while (GetTickCount64() < until && filled < AI_INPUT_LIMIT) {
        DWORD ready = 0;
        if (!PeekNamedPipe(output, NULL, 0, NULL, &ready, NULL)) break;
        if (!ready) {
            if (WaitForSingleObject(process, 30) == WAIT_OBJECT_0) break;
            continue;
        }
        DWORD space = AI_INPUT_LIMIT - filled;
        if (!ReadFile(output, line + filled, ready < space ? ready : space, &bytes, NULL) || !bytes) break;
        filled += bytes;
        line[filled] = 0;
        char *start = line, *end;
        bool done = false;
        while ((end = strchr(start, '\n'))) {
            *end = 0;
            done = codex_response(start, provider);
            start = end + 1;
            if (done) break;
        }
        if (done) break;
        filled -= (DWORD)(start - line);
        if (start != line) memmove(line, start, filled);
    }
    free(line);
}

static AiCodexState read_codex(AiUsageProvider *provider, bool use_path)
{
    wchar_t exe[PATH_CAP], command[PATH_CAP + 48];
    if (!codex_executable(exe)) {
        if (!tool_on_path(L"codex.exe", exe)) {
            provider->installed = tool_on_path(L"codex.cmd", exe);
            return provider->installed ? AI_CODEX_UNAVAILABLE : AI_CODEX_MISSING;
        }
        provider->installed = true;
        if (!use_path) return AI_CODEX_MANUAL;
    }
    provider->installed = true;
    swprintf(command, ARRAYSIZE(command), L"\"%ls\" app-server --listen stdio://", exe);
    SECURITY_ATTRIBUTES security = {sizeof security, NULL, TRUE};
    HANDLE child_in = NULL, input = NULL, output = NULL, child_out = NULL;
    HANDLE errors = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                &security, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    STARTUPINFOEXW si = {0};
    si.StartupInfo.cb = sizeof si;
    PROCESS_INFORMATION child = {0};
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &size);
    if (size) si.lpAttributeList = malloc(size);
    bool initialized = si.lpAttributeList && InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size);
    if (initialized && errors != INVALID_HANDLE_VALUE &&
        CreatePipe(&child_in, &input, &security, 0) && CreatePipe(&output, &child_out, &security, 0) &&
        SetHandleInformation(input, HANDLE_FLAG_INHERIT, 0) &&
        SetHandleInformation(output, HANDLE_FLAG_INHERIT, 0)) {
        HANDLE inherit[] = {child_in, child_out, errors};
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = child_in;
        si.StartupInfo.hStdOutput = child_out;
        si.StartupInfo.hStdError = errors;
        if (UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                     inherit, sizeof inherit, NULL, NULL) &&
            CreateProcessW(exe, command, NULL, NULL, TRUE, CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
                           NULL, NULL, &si.StartupInfo, &child)) {
            CloseHandle(child_in); child_in = NULL;
            CloseHandle(child_out); child_out = NULL;
            CloseHandle(child.hThread);
            codex_exchange(input, output, child.hProcess, provider);
            CloseHandle(input); input = NULL;
            if (WaitForSingleObject(child.hProcess, 350) == WAIT_TIMEOUT) TerminateProcess(child.hProcess, 1);
            CloseHandle(child.hProcess);
        }
    }
    if (initialized) DeleteProcThreadAttributeList(si.lpAttributeList);
    free(si.lpAttributeList);
    if (child_in) CloseHandle(child_in);
    if (child_out) CloseHandle(child_out);
    if (input) CloseHandle(input);
    if (output) CloseHandle(output);
    if (errors != INVALID_HANDLE_VALUE) CloseHandle(errors);
    return provider->windows ? AI_CODEX_READY : AI_CODEX_UNAVAILABLE;
}

typedef struct AiBrand {
    bool found, installed;
    uint32_t icon[AI_ICON_SIDE * AI_ICON_SIDE];
} AiBrand;

static AiBrand brands[AI_BUILTIN_PROVIDERS];
static bool codex_start_registered;
static ULONGLONG brand_updated;

static bool extract_brand(const wchar_t *path, bool file, AiBrand *brand)
{
    IconMips icon = {0};
    bool ok = file ? icon_load_file(path, AI_ICON_SIDE, &icon) : icon_load_without_shadow(path, AI_ICON_SIDE, &icon);
    if (ok) {
        const Image *image = icon_pick(&icon, AI_ICON_SIDE);
        if (image && image->px) {
            memset(brand->icon, 0, sizeof brand->icon);
            blit_scaled(brand->icon, AI_ICON_SIDE, AI_ICON_SIDE, image, 0.f, 0.f, AI_ICON_SIDE, 1.f, 1.f);
            brand->found = true;
        }
    }
    icon_free(&icon);
    return brand->found;
}

static bool read_start_brand(const wchar_t *name, const wchar_t *path, void *unused)
{
    (void)unused;
    if (!_wcsicmp(name, L"Codex") || !_wcsicmp(name, L"OpenAI Codex")) codex_start_registered = true;
    int index = -1;
    if (!_wcsicmp(name, L"ChatGPT") || !_wcsicmp(name, L"OpenAI ChatGPT")) index = AI_PROVIDER_CODEX;
    else if (!_wcsicmp(name, L"Claude") || !_wcsicmp(name, L"Claude Desktop") || !_wcsicmp(name, L"Claude Code"))
        index = AI_PROVIDER_CLAUDE;
    else if (!_wcsicmp(name, L"Grok") || !_wcsicmp(name, L"Grok Build") || !_wcsicmp(name, L"Grok Desktop"))
        index = AI_PROVIDER_GROK;
    else if (!_wcsicmp(name, L"Antigravity") || !_wcsicmp(name, L"Google Antigravity") || !_wcsicmp(name, L"Antigravity IDE"))
        index = AI_PROVIDER_ANTIGRAVITY;
    if (index >= 0) {
        if (index != AI_PROVIDER_CODEX) brands[index].installed = true;
        if (!brands[index].found) extract_brand(path, false, &brands[index]);
    }
    return true;
}

static void read_brands(AiUsage *next)
{
    ULONGLONG now = GetTickCount64();
    if (!brand_updated || now-brand_updated >= 600000) {
        brand_updated = now;
        memset(brands, 0, sizeof brands);
        codex_start_registered = false;
        const wchar_t *names[AI_BUILTIN_PROVIDERS] = {
            [AI_PROVIDER_CODEX] = L"Icons\\ChatGPT.ico", [AI_PROVIDER_CLAUDE] = L"Icons\\Claude.ico",
            [AI_PROVIDER_GROK] = L"Icons\\Grok.ico", [AI_PROVIDER_ANTIGRAVITY] = L"Icons\\Antigravity.ico",
        };
        HRESULT apt = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
        if (SUCCEEDED(apt)) {
            for (int i = 0; i < (int)ARRAYSIZE(names); i++) {
                wchar_t file[PATH_CAP];
                if (app_data_path(names[i], file) && GetFileAttributesW(file) != INVALID_FILE_ATTRIBUTES)
                    extract_brand(file, true, &brands[i]);
            }
            apps_visit_start(read_start_brand, NULL);
            wchar_t exe[PATH_CAP];
            brands[AI_PROVIDER_GROK].installed |= tool_on_path(L"grok.exe", exe) || tool_on_path(L"grok.cmd", exe);
            brands[AI_PROVIDER_ANTIGRAVITY].installed |= tool_on_path(L"antigravity.exe", exe) ||
                tool_on_path(L"antigravity.cmd", exe) || tool_on_path(L"agy.exe", exe) || tool_on_path(L"agy.cmd", exe);
            if (!brands[0].found) {
                wchar_t legacy[PATH_CAP];
                if (app_data_path(L"Icons\\Codex.ico", legacy) && GetFileAttributesW(legacy) != INVALID_FILE_ATTRIBUTES)
                    extract_brand(legacy, true, &brands[0]);
            }
            CoUninitialize();
        }
    }
    for (int i = 0; i < (int)ARRAYSIZE(brands); i++) {
        next->provider[i].have_icon = brands[i].found;
        if (brands[i].found) memcpy(next->provider[i].icon, brands[i].icon, sizeof brands[i].icon);
    }
}

static unsigned usage_alerts(AiUsage *next)
{
    unsigned alerts = 0;
    for (int i = 0; i < next->count; i++) {
        AiUsageProvider *p = &next->provider[i];
        const AiUsageProvider *prior = NULL;
        for (int j = 0; j < snapshot.count; j++)
            if (!_wcsicmp(p->name, snapshot.provider[j].name)) {
                prior = &snapshot.provider[j];
                break;
            }
        for (int j = 0; j < p->windows; j++) {
            const AiUsageWindow *w = &p->window[j];
            if (prior)
                for (int k = 0; k < prior->windows; k++)
                    if (w->minutes == prior->window[k].minutes) {
                        p->quota[j] = prior->quota[k];
                        break;
                    }
            if (ai_quota_fresh(p->observed_at, w->reset_at, ai_usage_now()))
                alerts |= ai_quota_step(&p->quota[j], w->used, w->reset_at, p->observed_at);
        }
    }
    return alerts;
}

static DWORD WINAPI refresh_usage(void *context)
{
    AiRefresh job = *(AiRefresh *)context;
    free(context);
    AiUsage next = { .count = AI_BUILTIN_PROVIDERS };
    for (int i = 0; i < AI_BUILTIN_PROVIDERS; i++) wcscpy(next.provider[i].name, provider_names[i]);
    read_imports(&next);
    next.provider[AI_PROVIDER_CLAUDE].installed = claude_installed();
    if (job.codex) next.codex = read_codex(&next.provider[0], job.use_path);
    read_brands(&next);
    AcquireSRWLockExclusive(&usage_lock);
    if (!job.codex) next.codex = snapshot.codex;
    if (snapshot.count && (!job.codex || (next.codex == AI_CODEX_UNAVAILABLE && snapshot.provider[0].windows))) {
        next.provider[0] = snapshot.provider[0];
        next.provider[0].have_icon = brands[0].found;
        if (brands[0].found) memcpy(next.provider[0].icon, brands[0].icon, sizeof brands[0].icon);
    }
    next.provider[0].installed |= codex_start_registered;
    for (int i = AI_PROVIDER_CLAUDE; i < AI_BUILTIN_PROVIDERS; i++)
        next.provider[i].installed |= brands[i].installed;
    unsigned alerts = usage_alerts(&next);
    snapshot = next;
    if (watch) PostMessageW(watch, WM_AI_USAGE_CHANGED, (WPARAM)alerts, 0);
    ReleaseSRWLockExclusive(&usage_lock);
    trace("ai usage: Codex state=%d windows=%d, Claude windows=%d, imported=%d",
          next.codex, next.provider[0].windows, next.provider[1].windows, next.count - AI_BUILTIN_PROVIDERS);
    popup_invalidate();
    return 0;
}

void ai_usage_watch(HWND window)
{
    AcquireSRWLockExclusive(&usage_lock);
    watch = window;
    ReleaseSRWLockExclusive(&usage_lock);
}

void ai_usage_request(bool force)
{
    ULONGLONG now = GetTickCount64();
    AcquireSRWLockExclusive(&usage_lock);
    if (!snapshot.busy && (!last_request || force || now - last_request >= AI_REFRESH_MS)) {
        AiRefresh *job = malloc(sizeof *job);
        if (job) {
            job->codex = !last_codex || force || now-last_codex >= AI_CODEX_REFRESH_MS;
            if (force) allow_path_cli = true;
            job->use_path = allow_path_cli;
            bool codex = job->codex;
            snapshot.busy = true;
            if (QueueUserWorkItem(refresh_usage, job, WT_EXECUTELONGFUNCTION)) {
                last_request = now;
                if (codex) last_codex = now;
            } else {
                snapshot.busy = false;
                free(job);
            }
        }
    }
    ReleaseSRWLockExclusive(&usage_lock);
}

static const AiUsageWindow *limiting_window(const AiUsageProvider *provider, int64_t now)
{
    const AiUsageWindow *limiting = NULL;
    for (int i = 0; i < provider->windows; i++) {
        const AiUsageWindow *w = &provider->window[i];
        if (ai_quota_fresh(provider->observed_at, w->reset_at, now) && (!limiting || w->used > limiting->used)) limiting = w;
    }
    return limiting;
}

double ai_usage_remaining(const AiUsageProvider *provider, int64_t now)
{
    const AiUsageWindow *limiting = limiting_window(provider, now);
    return limiting ? 100.0-limiting->used : -1.0;
}

void ai_usage_reset_short(const AiUsageProvider *provider, int64_t now, wchar_t *label, size_t cap)
{
    const AiUsageWindow *limiting = limiting_window(provider, now);
    if (!limiting || !limiting->reset_at) { swprintf(label, cap, L""); return; }
    long long minutes = (limiting->reset_at - now + 59) / 60;
    if (minutes >= 1440) swprintf(label, cap, L"%lldd", minutes / 1440);
    else if (minutes >= 60) swprintf(label, cap, L"%lldh", minutes / 60);
    else swprintf(label, cap, L"%lldm", minutes < 0 ? 0 : minutes);
}

bool ai_usage_provider_visible(const AiUsageProvider *provider, bool enabled, int64_t now)
{
    return ai_provider_visible(enabled, provider->installed, ai_usage_remaining(provider, now));
}

void ai_usage_percent(double remaining, wchar_t *label, size_t cap)
{
    if (remaining < 0.0) swprintf(label, cap, L"—");
    else if (remaining > 0.0 && remaining < 1.0) swprintf(label, cap, L"<1%%");
    else swprintf(label, cap, L"%ld%%", lround(remaining));
}

void ai_usage_snapshot(AiUsage *out)
{
    AcquireSRWLockShared(&usage_lock);
    *out = snapshot;
    ReleaseSRWLockShared(&usage_lock);
}

static bool save_claude(const AiUsageProvider *provider)
{
    wchar_t folder[PATH_CAP], path[PATH_CAP], tmp[PATH_CAP];
    if (!ai_usage_path(NULL, folder) || !ai_usage_path(AI_CLAUDE_FILE, path)) return false;
    if (!CreateDirectoryW(folder, NULL) && GetLastError() != ERROR_ALREADY_EXISTS) return false;
    int length = swprintf(tmp, PATH_CAP, L"%ls.%lu.tmp", path, (unsigned long)GetCurrentProcessId());
    if (length < 0 || length >= PATH_CAP) return false;
    char json[416];
    int n = snprintf(json, sizeof json, "{\"observedAt\":%lld,\"windows\":[", (long long)ai_usage_now());
    for (int i = 0; i < provider->windows; i++) {
        AiUsageWindow w = provider->window[i];
        int wrote = snprintf(json+n, sizeof json-(size_t)n, "%s{\"windowDurationMins\":%d,\"usedPercent\":%.3f,\"resetsAt\":%lld}",
                             i ? "," : "", w.minutes, w.used, (long long)w.reset_at);
        if (wrote < 0 || (size_t)wrote >= sizeof json-(size_t)n) return false;
        n += wrote;
    }
    memcpy(json+n, "]}", 2);
    HANDLE file = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD wrote;
    bool ok = WriteFile(file, json, (DWORD)(n+2), &wrote, NULL) && wrote == (DWORD)(n+2);
    CloseHandle(file);
    ok = ok && MoveFileExW(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) DeleteFileW(tmp);
    return ok;
}

int ai_usage_claude_status(void)
{
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE), output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (!input || input == INVALID_HANDLE_VALUE) return 1;
    char *buf = malloc(AI_INPUT_LIMIT + 1);
    if (!buf) return 1;
    DWORD used = 0, bytes;
    while (used < AI_INPUT_LIMIT && ReadFile(input, buf+used, AI_INPUT_LIMIT-used, &bytes, NULL) && bytes) used += bytes;
    buf[used] = 0;
    cJSON *json = cJSON_ParseWithLengthOpts(buf, (size_t)used+1, NULL, TRUE);
    free(buf);
    const cJSON *limits = field(json, "rate_limits");
    AiUsageProvider provider = {0};
    window_add(&provider, field(limits, "five_hour"), true, 300);
    window_add(&provider, field(limits, "seven_day"), true, 10080);
    window_add(&provider, field(limits, "spend_limit"), true, 0);
    cJSON_Delete(json);
    if (!provider.windows) return 0;
    if (!save_claude(&provider)) return 1;
    char line[128] = "Claude Code";
    size_t len = strlen(line);
    for (int i = 0; i < provider.windows; i++) {
        AiUsageWindow w = provider.window[i];
        const char *label = w.minutes == 300 ? "5h" : w.minutes == 10080 ? "7d" : "spend";
        int n = snprintf(line+len, sizeof line-len, " | %s %d%% left", label, (int)lround(100.0-w.used));
        if (n < 0 || (size_t)n >= sizeof line-len) break;
        len += (size_t)n;
    }
    line[len++] = '\n';
    if (output && output != INVALID_HANDLE_VALUE) WriteFile(output, line, (DWORD)len, &bytes, NULL);
    return 0;
}
