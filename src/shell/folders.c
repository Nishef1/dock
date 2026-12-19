#include "shell.h"
#include "core/platform.h"
#include <shlobj.h>
#include <shellapi.h>
#include <wchar.h>
#include <stdlib.h>
#include <string.h>
#include <shlwapi.h>
#include <cJSON.h>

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

bool folder_pick(HWND owner, const wchar_t *title, wchar_t out[MAX_PATH])
{
    BROWSEINFOW info = {0};
    info.hwndOwner = owner;
    info.lpszTitle = title;
    info.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE selected = SHBrowseForFolderW(&info);
    if (!selected) return false;
    bool ok = SHGetPathFromIDListW(selected, out) != FALSE;
    CoTaskMemFree(selected);
    return ok;
}

static bool workspace_file(const wchar_t *path)
{
    return !_wcsicmp(PathFindExtensionW(path), L".code-workspace");
}

static int newest_project(const void *a, const void *b)
{
    const ProjectPath *first = a, *second = b;
    int order = CompareFileTime(&second->modified, &first->modified);
    return order ? order : _wcsicmp(first->path, second->path);
}

int project_folders(const wchar_t *root, ProjectPath **out)
{
    *out = NULL;
    size_t length = wcslen(root);
    if (!length || length >= MAX_PATH - 2u) return 0;
    const wchar_t *separator = root[length - 1] == L'\\' ? L"" : L"\\";
    wchar_t pattern[MAX_PATH];
    swprintf(pattern, ARRAYSIZE(pattern), L"%ls%ls*", root, separator);
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileExW(pattern, FindExInfoBasic, &data, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (find == INVALID_HANDLE_VALUE) return 0;
    int count = 0, cap = 0;
    do {
        bool folder = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        const wchar_t *name = data.cFileName;
        if (!wcscmp(name, L".") || !wcscmp(name, L"..") ||
            (data.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) ||
            (!folder && !workspace_file(name))) continue;
        if (length + wcslen(separator) + wcslen(name) >= MAX_PATH) continue;
        if (count == cap) {
            if (cap == 4096) break;
            cap = cap ? cap * 2 : 32;
            ProjectPath *next = realloc(*out, (size_t)cap * sizeof **out);
            if (!next) break;
            *out = next;
        }
        ProjectPath *entry = &(*out)[count++];
        swprintf(entry->path, ARRAYSIZE(entry->path), L"%ls%ls%ls", root, separator, name);
        entry->modified = data.ftLastWriteTime;
        entry->folder = folder;
        entry->frequent = false;
    } while (FindNextFileW(find, &data));
    FindClose(find);
    if (count > 1) qsort(*out, (size_t)count, sizeof **out, newest_project);
    return count;
}

bool vscode_app(const Item *it, bool *insiders)
{
    const wchar_t *name = PathFindFileNameW(it->match_exe);
    *insiders = !_wcsicmp(name, L"Code - Insiders.exe");
    return *insiders || !_wcsicmp(name, L"Code.exe");
}

typedef struct sqlite3 sqlite3;
typedef struct sqlite3_stmt sqlite3_stmt;

bool vscode_local_path(const char *uri, wchar_t path[MAX_PATH])
{
    wchar_t url[MAX_PATH * 4];
    if (!uri || strncmp(uri, "file:", 5) ||
        !MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, uri, -1, url, ARRAYSIZE(url))) return false;
    size_t n = wcslen(url);
    if (n >= 12 && !wcsncmp(url, L"file:///", 8) &&
        ((url[8] >= L'A' && url[8] <= L'Z') || (url[8] >= L'a' && url[8] <= L'z')) &&
        url[9] == L'%' && url[10] == L'3' && (url[11] == L'A' || url[11] == L'a')) {
        url[9] = L':';
        wmemmove(url + 10, url + 12, n - 11);
    }
    DWORD length = MAX_PATH;
    return PathCreateFromUrlW(url, path, &length, 0) == S_OK && path[0] && path[1] == L':';
}

static int recent_paths(const unsigned char *json, int size, ProjectPath *out, int cap)
{
    if (!json || size <= 0 || size > 524288) return 0;
    cJSON *state = cJSON_ParseWithLength((const char *)json, (size_t)size);
    const cJSON *entries = cJSON_GetObjectItemCaseSensitive(state, "entries"), *entry;
    int count = 0;
    cJSON_ArrayForEach(entry, entries) {
        if (count == cap) break;
        if (cJSON_IsString(cJSON_GetObjectItemCaseSensitive(entry, "remoteAuthority"))) continue;
        const cJSON *item = cJSON_GetObjectItemCaseSensitive(entry, "folderUri");
        bool folder = cJSON_IsString(item);
        if (!folder) {
            const cJSON *workspace = cJSON_GetObjectItemCaseSensitive(entry, "workspace");
            item = cJSON_GetObjectItemCaseSensitive(workspace, "configPath");
        }
        const char *uri = cJSON_GetStringValue(item);
        wchar_t path[MAX_PATH];
        if (!vscode_local_path(uri, path) || (!folder && !workspace_file(path))) continue;
        bool duplicate = false;
        for (int i = 0; i < count && !duplicate; i++)
            duplicate = !_wcsicmp(out[i].path, path);
        if (duplicate) continue;
        wcscpy(out[count].path, path);
        out[count].folder = folder;
        out[count++].frequent = false;
    }
    cJSON_Delete(state);
    return count;
}

static int recent_db(const wchar_t *path, ProjectPath *out, int cap)
{
    HMODULE module = LoadLibraryExW(L"winsqlite3.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module) return 0;
    int (*open_db)(const char *, sqlite3 **, int, const char *) =
        (int (*)(const char *, sqlite3 **, int, const char *))(void *)GetProcAddress(module, "sqlite3_open_v2");
    int (*prepare)(sqlite3 *, const char *, int, sqlite3_stmt **, const char **) =
        (int (*)(sqlite3 *, const char *, int, sqlite3_stmt **, const char **))(void *)GetProcAddress(module, "sqlite3_prepare_v2");
    int (*step)(sqlite3_stmt *) = (int (*)(sqlite3_stmt *))(void *)GetProcAddress(module, "sqlite3_step");
    int (*finish)(sqlite3_stmt *) = (int (*)(sqlite3_stmt *))(void *)GetProcAddress(module, "sqlite3_finalize");
    int (*close_db)(sqlite3 *) = (int (*)(sqlite3 *))(void *)GetProcAddress(module, "sqlite3_close");
    const unsigned char *(*read_text)(sqlite3_stmt *, int) =
        (const unsigned char *(*)(sqlite3_stmt *, int))(void *)GetProcAddress(module, "sqlite3_column_text");
    int (*read_size)(sqlite3_stmt *, int) = (int (*)(sqlite3_stmt *, int))(void *)GetProcAddress(module, "sqlite3_column_bytes");
    enum { DB_OK = 0, DB_READONLY = 1, DB_ROW = 100 };
    char utf8[MAX_PATH * 4];
    sqlite3 *db = NULL;
    sqlite3_stmt *statement = NULL;
    int count = 0;
    if (open_db && prepare && step && finish && close_db && read_text && read_size &&
        WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, path, -1, utf8, ARRAYSIZE(utf8), NULL, NULL) &&
        open_db(utf8, &db, DB_READONLY, NULL) == DB_OK &&
        prepare(db, "SELECT value FROM ItemTable WHERE key='history.recentlyOpenedPathsList' AND length(value)<=524288",
                -1, &statement, NULL) == DB_OK && step(statement) == DB_ROW) {
        const unsigned char *raw = read_text(statement, 0);
        count = recent_paths(raw, read_size(statement, 0), out, cap);
    }
    if (statement) finish(statement);
    if (db) close_db(db);
    FreeLibrary(module);
    return count;
}

int vscode_recent(bool insiders, ProjectPath *out, int cap)
{
    wchar_t root[MAX_PATH], path[MAX_PATH * 2];
    DWORD length = GetEnvironmentVariableW(L"USERPROFILE", root, ARRAYSIZE(root));
    if (length && length < ARRAYSIZE(root)) {
        swprintf(path, ARRAYSIZE(path), L"%ls\\.%ls-shared\\sharedStorage\\state.vscdb",
                 root, insiders ? L"vscode-insiders" : L"vscode");
        if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) {
            int count = recent_db(path, out, cap);
            if (count) return count;
        }
    }
    if (FAILED(SHGetFolderPathW(NULL, CSIDL_APPDATA, NULL, SHGFP_TYPE_CURRENT, root))) return 0;
    swprintf(path, ARRAYSIZE(path), L"%ls\\%ls\\User\\globalStorage\\state.vscdb",
             root, insiders ? L"Code - Insiders" : L"Code");
    return recent_db(path, out, cap);
}
