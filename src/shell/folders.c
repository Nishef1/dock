/*
 * folders.c - folders shown as stacks, and the Recycle Bin.
 */
#include "shell.h"
#include "core/platform.h"
#include <shlobj.h>
#include <shellapi.h>
#include <wchar.h>

bool folder_path(const wchar_t *path, wchar_t *out, int cap)
{
    if (is_shell_path(path)) {
        PIDLIST_ABSOLUTE pidl = NULL;
        if (FAILED(SHParseDisplayName(path, NULL, &pidl, 0, NULL)) || !pidl) return false;
        wchar_t buf[MAX_PATH];
        bool ok = SHGetPathFromIDListW(pidl, buf) != FALSE;
        CoTaskMemFree(pidl);
        if (!ok) return false;
        wcsncpy(out, buf, (size_t)cap - 1);
        out[cap - 1] = 0;
    } else {
        wcsncpy(out, path, (size_t)cap - 1);
        out[cap - 1] = 0;
    }
    DWORD a = GetFileAttributesW(out);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

bool is_recycle_bin(const wchar_t *path)
{
    return !_wcsicmp(path, L"shell:RecycleBinFolder") ||
           !_wcsicmp(path, L"::{645FF040-5081-101B-9F08-00AA002F954E}");
}

bool recycle_bin_empty(void)
{
    SHQUERYRBINFO q;
    q.cbSize = sizeof q;
    if (FAILED(SHQueryRecycleBinW(NULL, &q))) return true;
    return q.i64NumItems == 0;
}
