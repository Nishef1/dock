#include "icon_worker.h"
#include "icon_worker_policy.h"
#include "core/platform.h"
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

typedef struct IconRequest {
    uint32_t size;
    wchar_t path[300];
} IconRequest;

typedef struct IconReply {
    uint32_t levels;
    uint32_t reserved;
    IconLoadTiming timing;
} IconReply;

static bool pipe_read(HANDLE pipe, void *data, DWORD bytes, ULONGLONG started, DWORD timeout)
{
    unsigned char *cursor = data;
    while (bytes) {
        DWORD chunk = bytes;
        if (timeout) {
            DWORD ready = 0;
            if (GetTickCount64() - started >= timeout ||
                !PeekNamedPipe(pipe, NULL, 0, NULL, &ready, NULL)) return false;
            if (!ready) { Sleep(2); continue; }
            if (chunk > ready) chunk = ready;
        }
        DWORD got = 0;
        if (!ReadFile(pipe, cursor, chunk, &got, NULL) || !got) return false;
        cursor += got;
        bytes -= got;
    }
    return true;
}

static bool pipe_write(HANDLE pipe, const void *data, DWORD bytes)
{
    const unsigned char *cursor = data;
    while (bytes) {
        DWORD sent = 0;
        if (!WriteFile(pipe, cursor, bytes, &sent, NULL) || !sent) return false;
        cursor += sent;
        bytes -= sent;
    }
    return true;
}

static bool icon_worker_start(IconWorker *worker)
{
    wchar_t exe[PATH_CAP];
    DWORD chars = GetModuleFileNameW(NULL, exe, ARRAYSIZE(exe));
    if (!chars || chars >= ARRAYSIZE(exe)) return false;
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE read_request = NULL, write_request = NULL, read_reply = NULL, write_reply = NULL;
    HANDLE errors = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    STARTUPINFOEXW si = {0};
    si.StartupInfo.cb = sizeof si;
    SIZE_T size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &size);
    if (size) si.lpAttributeList = malloc(size);
    bool initialized = si.lpAttributeList && InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &size);
    PROCESS_INFORMATION process = {0};
    wchar_t command[] = L"LiteDock --launcher-icon-worker";
    if (initialized && errors != INVALID_HANDLE_VALUE &&
        CreatePipe(&read_request, &write_request, &sa, 4096) &&
        CreatePipe(&read_reply, &write_reply, &sa, 65536) &&
        SetHandleInformation(write_request, HANDLE_FLAG_INHERIT, 0) &&
        SetHandleInformation(read_reply, HANDLE_FLAG_INHERIT, 0)) {
        HANDLE inherit[] = {read_request, write_reply, errors};
        si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
        si.StartupInfo.hStdInput = read_request;
        si.StartupInfo.hStdOutput = write_reply;
        si.StartupInfo.hStdError = errors;
        if (UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
                                      inherit, sizeof inherit, NULL, NULL) &&
            CreateProcessW(exe, command, NULL, NULL, TRUE,
                           EXTENDED_STARTUPINFO_PRESENT | CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS,
                           NULL, NULL, &si.StartupInfo, &process)) {
            CloseHandle(process.hThread);
            worker->input = write_request;
            worker->output = read_reply;
            worker->child = process.hProcess;
            write_request = read_reply = NULL;
        }
    }
    if (initialized) DeleteProcThreadAttributeList(si.lpAttributeList);
    free(si.lpAttributeList);
    if (read_request) CloseHandle(read_request);
    if (write_request) CloseHandle(write_request);
    if (read_reply) CloseHandle(read_reply);
    if (write_reply) CloseHandle(write_reply);
    if (errors != INVALID_HANDLE_VALUE) CloseHandle(errors);
    return worker->child != NULL;
}

void icon_worker_stop(IconWorker *worker)
{
    if (worker->input) CloseHandle(worker->input);
    if (worker->output) CloseHandle(worker->output);
    if (worker->child) {
        if (WaitForSingleObject(worker->child, 250) == WAIT_TIMEOUT) {
            TerminateProcess(worker->child, 1);
            WaitForSingleObject(worker->child, 250);
        }
        CloseHandle(worker->child);
    }
    *worker = (IconWorker){0};
}

IconWorkerResult icon_worker_load(IconWorker *worker, const wchar_t *path, unsigned size, IconMips *mips, IconLoadTiming *timing)
{
    unsigned expected = icon_worker_expected_levels(size);
    IconRequest request = {0};
    if (!expected || !path || !path[0] || wcslen(path) >= ARRAYSIZE(request.path) || worker->failed)
        return ICON_WORKER_ERROR;
    request.size = size;
    wcscpy(request.path, path);
    if (!worker->child && !icon_worker_start(worker)) goto error;
    ULONGLONG started = GetTickCount64();
    IconReply reply;
    if (!pipe_write(worker->input, &request, sizeof request) ||
        !pipe_read(worker->output, &reply, sizeof reply, started, 2500) ||
        reply.reserved || reply.levels > expected) goto error;
    if (!reply.levels) return ICON_WORKER_MISSING;
    for (unsigned i = 0; i < reply.levels; i++, size /= 2) {
        Image *image = &mips->lv[i];
        if (!image_alloc(image, (int)size, (int)size)) goto error;
        mips->levels++;
        DWORD bytes = size * size * (DWORD)sizeof *image->px;
        if (!pipe_read(worker->output, image->px, bytes, started, 2500)) goto error;
    }
    if (timing) *timing = reply.timing;
    return ICON_WORKER_READY;

error:
    icon_free(mips);
    icon_worker_stop(worker);
    worker->failed = true;
    return ICON_WORKER_ERROR;
}

int icon_worker_run(void)
{
    HANDLE input = GetStdHandle(STD_INPUT_HANDLE), output = GetStdHandle(STD_OUTPUT_HANDLE);
    if (GetFileType(input) != FILE_TYPE_PIPE || GetFileType(output) != FILE_TYPE_PIPE) return 1;
    enable_per_monitor_dpi();
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    if (FAILED(co)) return 1;
    IconRequest request;
    while (pipe_read(input, &request, sizeof request, 0, 0)) {
        if (!icon_worker_size_valid(request.size) || !wmemchr(request.path, L'\0', ARRAYSIZE(request.path)) ||
            !request.path[0]) break;
        IconMips mips = {0};
        IconReply reply = {0};
        if (icon_load_timed(request.path, (int)request.size, &mips, &reply.timing))
            reply.levels = (uint32_t)mips.levels;
        bool written = pipe_write(output, &reply, sizeof reply);
        for (unsigned i = 0; written && i < reply.levels; i++) {
            const Image *image = &mips.lv[i];
            DWORD bytes = (DWORD)image->w * (DWORD)image->h * (DWORD)sizeof *image->px;
            written = pipe_write(output, image->px, bytes);
        }
        icon_free(&mips);
        if (!written) break;
    }
    CoUninitialize();
    return 0;
}
