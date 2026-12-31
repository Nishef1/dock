#include "launchpad.h"
#include "icon_queue.h"
#include "catalog.h"
#include "search/match_model.h"
#include "ui/menu.h"
#include "app/app.h"
#include "dock/dock.h"
#include "menubar/menubar.h"
#include "core/platform.h"
#include "shell/shell.h"
#include "shell/icon_store.h"
#include "shell/icon_worker.h"
#include "ui/popup.h"
#include <shlobj.h>
#include <shellapi.h>
#include <match.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#include <wctype.h>
#include <limits.h>

#define LP_MAX 1200
#define LAUNCH_FILE L"launches.bin"

typedef struct LpApp {
    wchar_t name[96];
    wchar_t path[300];
    wchar_t artwork[MAX_PATH];
    int category;
    LpUsage usage;
} LpApp;

typedef struct ScanFolders { wchar_t apps[1024], games[1024]; } ScanFolders;
typedef struct CategoryOverride { char key[17]; int category; } CategoryOverride;
typedef struct UsageEntry { char key[17]; LpUsage usage; } UsageEntry;

enum { LP_LAUNCHES = 128 };

typedef struct IconSlot {
    wchar_t  path[300];
    IconMips mips;
    unsigned touched, demand;
    int      px, state;
    bool     ok, stale;
} IconSlot;

static struct {
    CRITICAL_SECTION lock;
    bool    lock_ok;
    LpApp  *list;
    int     n;
    volatile LONG busy;
    ScanFolders *pending;
    CategoryOverride overrides[LP_MAX];
    uint64_t folders;
    unsigned catalog_stamp, policy_stamp, usage_stamp;
    int override_count;
    CategoryOverride policies[LP_MAX];
    int policy_count;
    bool policy_ready;
    bool context_pending, pick_game_folder, filter_dirty, power_pending, usage_tracking;
    RECT power_at;
    UsageEntry launches[LP_LAUNCHES];
    POINT context_at;
    LpApp context_app;
    wchar_t query[96];
    int     page;
    int     float_category, float_selected, category_scroll;
    float   slide, slide_v;
    bool    focus_search, started;
    bool    armed;
    int     filtered[LP_MAX];
    int     nf;
} L;


static bool contains_i(const wchar_t *hay, const wchar_t *needle)
{
    if (!needle[0]) return true;
    for (; *hay; hay++) {
        const wchar_t *h = hay, *n = needle;
        while (*h && *n && towlower(*h) == towlower(*n)) { h++; n++; }
        if (!*n) return true;
    }
    return false;
}

static bool skip_entry(const wchar_t *name, const wchar_t *target)
{
    static const wchar_t *bad_ext[] = { L".txt", L".chm", L".pdf", L".htm", L".html", L".url", L".ini", L".log", L".rtf" };
    if (contains_i(name, L"uninstall") || contains_i(target, L"unins0")) return true;
    for (size_t i = 0; i < sizeof bad_ext / sizeof bad_ext[0]; i++)
        if (text_ends_with(target, bad_ext[i])) return true;
    return false;
}

static void add_app(LpApp *list, int *n, const wchar_t *name, const wchar_t *path, bool game, const wchar_t *art)
{
    if (*n >= LP_MAX || !name[0] || !path[0] || wcslen(path) >= ARRAYSIZE(list[0].path)) return;
    for (int i = 0; i < *n; i++) {
        LpApp *a = &list[i];
        if (!_wcsicmp(a->path, path)) {
            if (game) a->category = LP_GAMES;
            if (art && !a->artwork[0]) wcsncpy(a->artwork, art, ARRAYSIZE(a->artwork) - 1);
            return;
        }
        if (!game && !_wcsicmp(a->name, name)) return;
    }
    LpApp *a = &list[(*n)++];
    wcsncpy(a->name, name, ARRAYSIZE(a->name) - 1);
    wcscpy(a->path, path);
    a->category = lp_category(name, path, game);
    if (art) wcsncpy(a->artwork, art, ARRAYSIZE(a->artwork) - 1);
}

typedef struct StartCatalog { LpApp *list; int *count; } StartCatalog;

static bool add_start_app(const wchar_t *name, const wchar_t *path, void *context)
{
    StartCatalog *status = context;
    if (!skip_entry(name, path)) add_app(status->list, status->count, name, path, false, NULL);
    return *status->count < LP_MAX;
}

static void read_apps_folder(LpApp *list, int *n)
{
    StartCatalog scan = {list, n};
    apps_visit_start(add_start_app, &scan);
}

static bool local_folder(const wchar_t *path)
{
    return wcslen(path) > 3 && path[1] == L':' && (path[2] == L'\\' || path[2] == L'/');
}

static bool game_shortcut(const wchar_t *path, wchar_t steam[64])
{
    wchar_t url[512];
    GetPrivateProfileStringW(L"InternetShortcut", L"URL", L"", url, ARRAYSIZE(url), path);
    const wchar_t *id = NULL;
    if (!_wcsnicmp(url, L"steam://run/", 12)) id = url + 12;
    else if (!_wcsnicmp(url, L"steam://rungameid/", 18)) id = url + 18;
    if (id && *id && wcslen(id) <= 10 && wcsspn(id, L"0123456789") == wcslen(id))
        swprintf(steam, 64, L"steam://run/%ls", id);
    return id || !_wcsnicmp(url, L"com.epicgames.launcher://apps/", 30) || !_wcsnicmp(url, L"goggalaxy://launch/", 19);
}

static void read_folder(LpApp *list, int *n, const wchar_t *dir, int depth, int limit,
                        bool games, bool shortcuts, unsigned *budget)
{
    if (depth > limit || *n >= LP_MAX || !*budget) return;
    wchar_t pat[MAX_PATH];
    int size = swprintf(pat, ARRAYSIZE(pat), L"%ls\\*", dir);
    if (size < 0 || size >= (int)ARRAYSIZE(pat)) return;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileExW(pat, FindExInfoBasic, &fd, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        --*budget;
        if (fd.cFileName[0] == L'.' || (fd.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM))) continue;
        wchar_t full[MAX_PATH];
        size = swprintf(full, ARRAYSIZE(full), L"%ls\\%ls", dir, fd.cFileName);
        if (size < 0 || size >= (int)ARRAYSIZE(full)) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (!shortcuts && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) &&
                _wcsicmp(fd.cFileName, L"_CommonRedist") && _wcsicmp(fd.cFileName, L"redist"))
                read_folder(list, n, full, depth + 1, limit, games, false, budget);
            continue;
        }
        bool exe = !shortcuts && text_ends_with(fd.cFileName, L".exe");
        wchar_t steam[64] = L"";
        bool game_link = text_ends_with(fd.cFileName, L".url") && game_shortcut(full, steam);
        if (!exe && !game_link && !text_ends_with(fd.cFileName, L".lnk")) continue;
        wchar_t name[96];
        wcsncpy(name, fd.cFileName, 95);
        name[95] = 0;
        wchar_t *dot = wcsrchr(name, L'.');
        if (dot) *dot = 0;
        if (exe && games && (contains_i(name, L"unins") || contains_i(name, L"crashreport") ||
                             contains_i(name, L"crashpad") || contains_i(name, L"setup") ||
                             contains_i(name, L"redistributable") || !_wcsicmp(name, L"updater"))) continue;
        if (exe) {
            wchar_t desc[96];
            if (exe_description(full, desc, 96) && desc[0]) wcscpy(name, desc);
        }
        if (game_link || !skip_entry(name, full))
            add_app(list, n, name, steam[0] ? steam : full, games || game_link, steam[0] ? full : NULL);
    } while (*budget && *n < LP_MAX && FindNextFileW(h, &fd));
    FindClose(h);
}

static void read_desktop(LpApp *list, int *n, REFKNOWNFOLDERID folder)
{
    PWSTR path = NULL;
    unsigned budget = 2000;
    if (SUCCEEDED(SHGetKnownFolderPath(folder, 0, NULL, &path)) && path)
        read_folder(list, n, path, 0, 0, false, true, &budget);
    CoTaskMemFree(path);
}

static bool read_registry_text(HKEY key, const wchar_t *name, wchar_t value[MAX_PATH])
{
    DWORD bytes = MAX_PATH * sizeof(wchar_t);
    return RegGetValueW(key, NULL, name, RRF_RT_REG_SZ | RRF_RT_REG_EXPAND_SZ, NULL, value, &bytes) == ERROR_SUCCESS &&
           value[0] != 0;
}

static void read_steam_games(LpApp *list, int *n, HKEY root, REGSAM view)
{
    HKEY uninst;
    if (RegOpenKeyExW(root, L"Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall", 0,
                      KEY_READ | view, &uninst) != ERROR_SUCCESS) return;
    for (DWORD i = 0; i < 4096 && *n < LP_MAX; ++i) {
        wchar_t sub[256];
        DWORD len = ARRAYSIZE(sub);
        LONG status = RegEnumKeyExW(uninst, i, sub, &len, NULL, NULL, NULL, NULL);
        if (status == ERROR_NO_MORE_ITEMS) break;
        if (status != ERROR_SUCCESS || wcsncmp(sub, L"Steam App ", 10)) continue;
        const wchar_t *id = sub + 10;
        if (!*id || wcsspn(id, L"0123456789") != wcslen(id) || wcslen(id) > 10) continue;
        HKEY entry;
        if (RegOpenKeyExW(uninst, sub, 0, KEY_QUERY_VALUE, &entry) != ERROR_SUCCESS) continue;
        wchar_t name[MAX_PATH], location[MAX_PATH], art[MAX_PATH] = L"", url[64];
        if (read_registry_text(entry, L"DisplayName", name) && !contains_i(name, L"Steamworks Common Redistributables") &&
            read_registry_text(entry, L"InstallLocation", location) && local_folder(location)) {
            DWORD attrs = GetFileAttributesW(location);
            if (attrs != INVALID_FILE_ATTRIBUTES && (attrs & FILE_ATTRIBUTE_DIRECTORY) &&
                swprintf(url, ARRAYSIZE(url), L"steam://run/%ls", id) > 0) {
                read_registry_text(entry, L"DisplayIcon", art);
                if (!local_folder(art) || GetFileAttributesW(art) == INVALID_FILE_ATTRIBUTES) art[0] = 0;
                add_app(list, n, name, url, true, art[0] ? art : NULL);
            }
        }
        RegCloseKey(entry);
    }
    RegCloseKey(uninst);
}

static void read_configured_folders(LpApp *list, int *n, wchar_t *folders, bool games)
{
    unsigned budget = 16000;
    for (wchar_t *ctx = NULL, *tok = wcstok_s(folders, L";|", &ctx); tok && budget; tok = wcstok_s(NULL, L";|", &ctx)) {
        while (*tok == L' ') tok++;
        wchar_t dir[MAX_PATH];
        DWORD size = ExpandEnvironmentStringsW(tok, dir, ARRAYSIZE(dir));
        if (!size || size > ARRAYSIZE(dir)) continue;
        size_t len = wcslen(dir);
        while (len && (dir[len - 1] == L'\\' || dir[len - 1] == L'/' || dir[len - 1] == L' ')) dir[--len] = 0;
        if (local_folder(dir)) read_folder(list, n, dir, 0, games ? 6 : 3, games, false, &budget);
    }
}

static int by_usage_key(const void *a, const void *b)
{
    return strcmp(((const UsageEntry *)a)->key, ((const UsageEntry *)b)->key);
}

static void usage_identity(const wchar_t *name, char key[17])
{
    const wchar_t shell[] = L"shell:AppsFolder\\";
    if (!_wcsnicmp(name, shell, ARRAYSIZE(shell) - 1)) name += ARRAYSIZE(shell) - 1;
    lp_category_key(name, key);
}

static void read_usage_key(const wchar_t *group, UsageEntry *entries, int *n, int cap)
{
    wchar_t path[192];
    swprintf(path, ARRAYSIZE(path), L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\UserAssist\\%ls\\Count", group);
    HKEY key;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS) return;
    for (DWORD i = 0; i < 8192 && *n < cap; ++i) {
        wchar_t name[1024], expanded[1024];
        unsigned char record[96];
        DWORD chars = ARRAYSIZE(name), bytes = sizeof record, type = 0;
        LONG status = RegEnumValueW(key, i, name, &chars, NULL, &type, record, &bytes);
        if (status == ERROR_NO_MORE_ITEMS) break;
        if (status != ERROR_SUCCESS || type != REG_BINARY || chars >= ARRAYSIZE(name)) continue;
        LpUsage usage = lp_usage_read(record, bytes);
        if (!usage.launches) continue;
        for (DWORD j = 0; j < chars; j++) name[j] = lp_rot13(name[j]);
        name[chars] = 0;
        const wchar_t *identity = name;
        if (chars > 39 && name[0] == L'{' && name[37] == L'}' && name[38] == L'\\') {
            wchar_t guid[39];
            wmemcpy(guid, name, 38);
            guid[38] = 0;
            GUID folder;
            PWSTR dir = NULL;
            if (SUCCEEDED(CLSIDFromString(guid, &folder)) &&
                SUCCEEDED(SHGetKnownFolderPath(&folder, KF_FLAG_DONT_VERIFY, NULL, &dir)) && dir) {
                int len = swprintf(expanded, ARRAYSIZE(expanded), L"%ls%ls", dir, name + 38);
                if (len > 0 && len < (int)ARRAYSIZE(expanded)) identity = expanded;
            }
            CoTaskMemFree(dir);
        }
        if (identity[0] == L'{' || !*identity || !_wcsicmp(identity, L"UEME_CTLSESSION")) continue;
        usage_identity(identity, entries[*n].key);
        entries[(*n)++].usage = usage;
    }
    RegCloseKey(key);
}

static LpUsage find_usage(UsageEntry *entries, int count, const wchar_t *identity)
{
    UsageEntry needle = {0};
    usage_identity(identity, needle.key);
    UsageEntry *found = bsearch(&needle, entries, (size_t)count, sizeof *entries, by_usage_key);
    return found ? found->usage : (LpUsage){0};
}

static bool usage_tracking_enabled(void)
{
    DWORD tracking = 1, bytes = sizeof tracking;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                 L"Start_TrackProgs", RRF_RT_REG_DWORD, NULL, &tracking, &bytes);
    return tracking != 0;
}

static void apply_windows_usage(LpApp *list, int n)
{
    if (!usage_tracking_enabled()) return;
    enum { USAGE_CAP = 8192 };
    UsageEntry *entries = malloc(USAGE_CAP * sizeof *entries);
    if (!entries) return;
    int count = 0;
    read_usage_key(L"{CEBFF5CD-ACE2-4F4F-9178-9926F41749EA}", entries, &count, USAGE_CAP);
    read_usage_key(L"{F4E57C4B-2036-45F0-A9AB-443BCFE33D9F}", entries, &count, USAGE_CAP);
    qsort(entries, (size_t)count, sizeof *entries, by_usage_key);
    int unique = 0;
    for (int i = 0; i < count; ++i) {
        if (!unique || by_usage_key(&entries[unique - 1], &entries[i])) entries[unique++] = entries[i];
        else if (lp_usage_order(entries[i].usage, entries[unique - 1].usage) < 0) entries[unique - 1].usage = entries[i].usage;
    }
    static const PROPERTYKEY target_key = {
        {0xb9b4b3fc, 0x2b51, 0x4a42, {0xb5, 0xd8, 0x32, 0x41, 0x46, 0xaf, 0xcf, 0x25}}, 2
    };
    if (unique) for (int i = 0; i < n; ++i) {
        LpApp *a = &list[i];
        a->usage = find_usage(entries, unique, a->path);
        if (_wcsnicmp(a->path, L"shell:AppsFolder\\", 17) && !text_ends_with(a->path, L".lnk")) continue;
        IShellItem2 *item = NULL;
        if (SUCCEEDED(SHCreateItemFromParsingName(a->path, NULL, &IID_IShellItem2, (void **)&item)) && item) {
            PWSTR target = NULL;
            if (SUCCEEDED(IShellItem2_GetString(item, &target_key, &target)) && target) {
                LpUsage fallback = find_usage(entries, unique, target);
                if (lp_usage_order(fallback, a->usage) < 0) a->usage = fallback;
            }
            CoTaskMemFree(target);
            IShellItem2_Release(item);
        }
    }
    free(entries);
}

static int by_name(const void *a, const void *b)
{
    int usage = lp_usage_order(((const LpApp *)a)->usage, ((const LpApp *)b)->usage);
    if (usage) return usage;
    return CompareStringEx(LOCALE_NAME_USER_DEFAULT, LINGUISTIC_IGNORECASE | SORT_DIGITSASNUMBERS,
                           ((const LpApp *)a)->name, -1, ((const LpApp *)b)->name, -1, NULL, NULL, 0) - 2;
}

static DWORD WINAPI scan_thread(void *arg)
{
    ScanFolders *folders = arg;
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    while (folders) {
        LpApp *list = calloc(LP_MAX, sizeof *list);
        int n = 0;
        if (list) {
            DWORD t0 = GetTickCount();
            read_apps_folder(list, &n);
            int from_shell = n;
            read_steam_games(list, &n, HKEY_CURRENT_USER, 0);
            read_steam_games(list, &n, HKEY_LOCAL_MACHINE, KEY_WOW64_32KEY);
            read_steam_games(list, &n, HKEY_LOCAL_MACHINE, KEY_WOW64_64KEY);
            read_desktop(list, &n, &FOLDERID_Desktop);
            read_desktop(list, &n, &FOLDERID_PublicDesktop);
            read_configured_folders(list, &n, folders->games, true);
            read_configured_folders(list, &n, folders->apps, false);
            apply_windows_usage(list, n);
            qsort(list, (size_t)n, sizeof *list, by_name);
            if (n < LP_MAX) {
                LpApp *compact = realloc(list, (size_t)(n ? n : 1) * sizeof *list);
                if (compact) list = compact;
            }
            trace("launchpad: %d apps (%d from the Applications folder) in %lu ms", n, from_shell, GetTickCount() - t0);
        }
        free(folders);
        EnterCriticalSection(&L.lock);
        LpApp *old = list ? L.list : NULL;
        if (list) { L.list = list; L.n = n; ++L.catalog_stamp; }
        folders = L.pending;
        L.pending = NULL;
        if (!folders) InterlockedExchange(&L.busy, 0);
        LeaveCriticalSection(&L.lock);
        free(old);
        popup_invalidate();
    }
    if (SUCCEEDED(co)) CoUninitialize();
    return 0;
}

static void load_launches(void)
{
    wchar_t path[PATH_CAP];
    int bytes = 0;
    char *data = app_data_path(LAUNCH_FILE, path) ? file_read(path, &bytes) : NULL;
    if (data && bytes == (int)sizeof L.launches) {
        memcpy(L.launches, data, sizeof L.launches);
        for (int i = 0; i < LP_LAUNCHES; i++) L.launches[i].key[ARRAYSIZE(L.launches[i].key) - 1] = 0;
    }
    free(data);
}

static void save_launches(void)
{
    wchar_t folder[PATH_CAP], path[PATH_CAP];
    if (!app_data_path(NULL, folder) || !app_data_path(LAUNCH_FILE, path)) return;
    CreateDirectoryW(folder, NULL);
    file_write(path, (const char *)L.launches, (int)sizeof L.launches);
}

static uint64_t folders_mark(void)
{
    char apps[17], games[17];
    lp_category_key(app.cfg.lp_folders, apps);
    lp_category_key(app.cfg.lp_game_folders, games);
    return strtoull(apps, NULL, 16) * 31u + strtoull(games, NULL, 16);
}

bool launchpad_folders_changed(void) { return folders_mark() != L.folders; }

void launchpad_refresh(void)
{
    L.folders = folders_mark();
    L.usage_tracking = usage_tracking_enabled();
    if (!L.lock_ok) {
        InitializeCriticalSection(&L.lock);
        load_launches();
        L.lock_ok = true;
    }
    ScanFolders *folders = malloc(sizeof *folders);
    if (!folders) return;
    wcscpy(folders->apps, app.cfg.lp_folders);
    wcscpy(folders->games, app.cfg.lp_game_folders);
    EnterCriticalSection(&L.lock);
    if (InterlockedCompareExchange(&L.busy, 1, 0) != 0) {
        free(L.pending);
        L.pending = folders;
        LeaveCriticalSection(&L.lock);
        return;
    }
    HANDLE thread = CreateThread(NULL, 0, scan_thread, folders, 0, NULL);
    if (thread) CloseHandle(thread);
    else { free(folders); InterlockedExchange(&L.busy, 0); }
    LeaveCriticalSection(&L.lock);
}

void launchpad_add_folder(HWND owner, bool games)
{
    wchar_t dir[MAX_PATH];
    if (!folder_pick(owner, games ? L"Choose a game folder (not the whole drive)" : L"Choose a folder with apps", dir)) return;
    if (!local_folder(dir) || wcspbrk(dir, L";|")) {
        MessageBoxW(owner, L"Choose a local subfolder, not a drive root or network location.", L"Launchpad", MB_OK | MB_ICONINFORMATION);
        return;
    }
    Config cfg = app.cfg;
    wchar_t *value = games ? cfg.lp_game_folders : cfg.lp_folders;
    wchar_t existing[1024];
    wcscpy(existing, value);
    for (wchar_t *ctx = NULL, *tok = wcstok_s(existing, L";|", &ctx); tok; tok = wcstok_s(NULL, L";|", &ctx))
        if (!_wcsicmp(tok, dir)) return;
    size_t len = wcslen(value);
    if (len + wcslen(dir) + 2 > ARRAYSIZE(cfg.lp_folders)) {
        MessageBoxW(owner, L"The folder list is full. Remove an unused folder in Launchpad settings first.",
                    L"Launchpad", MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (len) wcscat(value, L"|");
    wcscat(value, dir);
    app_set_config(&cfg);
    launchpad_refresh();
}

enum { ICON_CACHE = 192, ICON_EMPTY = 0, ICON_WAIT, ICON_LOAD, ICON_READY };
static IconSlot icon_cache[ICON_CACHE];
static SRWLOCK icon_lock = SRWLOCK_INIT;
static unsigned icon_clock, icon_revision, icon_demand = 1;
static unsigned icon_workers, announced_demand, icon_batch_loaded, icon_batch_stored, icon_batch_peak;
static ULONGLONG icon_batch_start;
static IconLoadTiming icon_batch_timing;

bool launchpad_trim_idle_icons(void)
{
    size_t bytes = 0;
    unsigned released = 0;
    AcquireSRWLockExclusive(&icon_lock);
    if (icon_workers) {
        ReleaseSRWLockExclusive(&icon_lock);
        return false;
    }
    for (int i = 0; i < ICON_CACHE; i++) {
        IconSlot *slot = &icon_cache[i];
        if (slot->state != ICON_READY || lp_icon_keep_idle(icon_clock, slot->touched)) continue;
        for (int j = 0; j < slot->mips.levels; j++) {
            const Image *im = &slot->mips.lv[j];
            bytes += (size_t)im->w * (size_t)im->h * sizeof *im->px;
        }
        icon_free(&slot->mips);
        slot->state = ICON_EMPTY;
        released++;
    }
    if (released) ++icon_revision;
    ReleaseSRWLockExclusive(&icon_lock);
    if (released) trace("launchpad: released %u idle icon entries (%llu pixel bytes)", released, (unsigned long long)bytes);
    return true;
}

static unsigned icons_version(void)
{
    AcquireSRWLockShared(&icon_lock);
    unsigned v = icon_revision;
    ReleaseSRWLockShared(&icon_lock);
    return v;
}

static int take_stale_icon(void)
{
    for (int i = 0; i < ICON_CACHE; i++)
        if (icon_cache[i].state == ICON_READY && icon_cache[i].stale) {
            icon_cache[i].stale = false;
            return i;
        }
    return -1;
}

static DWORD WINAPI icon_worker(void *arg)
{
    (void)arg;
    HRESULT co = E_FAIL;
    bool fallback_tried = false;
    unsigned isolated = 0;
    IconWorker worker = {0};
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
    bool profiling = GetEnvironmentVariableW(L"DOCK_TRACE", NULL, 0) != 0;
    LARGE_INTEGER freq;
    QueryPerformanceFrequency(&freq);
    int batch = 0;
    ULONGLONG ping = GetTickCount64();
    for (;;) {
        wchar_t path[300];
        int slot = -1, px = 0;
        AcquireSRWLockExclusive(&icon_lock);
        for (int i = 0; i < ICON_CACHE; i++) {
            IconSlot *cur = &icon_cache[i];
            if (cur->state != ICON_WAIT) continue;
            if (slot < 0) { slot = i; continue; }
            const IconSlot *best = &icon_cache[slot];
            if (lp_icon_before(cur->demand, cur->touched, best->demand, best->touched, icon_demand))
                slot = i;
        }
        bool refresh = slot < 0 && !batch && (slot = take_stale_icon()) >= 0;
        if (slot < 0 && batch) {
            ReleaseSRWLockExclusive(&icon_lock);
            popup_invalidate();
            batch = 0;
            continue;
        }
        if (slot < 0) {
            bool complete = --icon_workers == 0;
            unsigned count = icon_batch_loaded, stored = icon_batch_stored, peak = icon_batch_peak;
            ULONGLONG began = icon_batch_start;
            IconLoadTiming sums = icon_batch_timing;
            ReleaseSRWLockExclusive(&icon_lock);
            if (complete && count) trace("launchpad: loaded %u queued icons (%u stored) in %llu ms (%u workers)",
                                         count, stored, GetTickCount64() - began, peak);
            if (complete && count && profiling && freq.QuadPart) {
                double ms = 1000.0 / (double)freq.QuadPart;
                trace("launchpad: icon stages %u samples (worker sums): lookup=%.1fms fetch=%.1fms pixels=%.1fms resize=%.1fms",
                      count, sums.lookup*ms, sums.acquire*ms, sums.convert*ms, sums.finish*ms);
            }
            break;
        }
        IconSlot *item = &icon_cache[slot];
        if (!refresh) item->state = ICON_LOAD;
        wcscpy(path, item->path);
        px = item->px;
        ReleaseSRWLockExclusive(&icon_lock);

        IconMips data = {0};
        IconLoadTiming timing = {0};
        char key[17];
        lp_category_key(path, key);
        bool stale = false;
        bool stored = !refresh && icon_store_read(key, path, px, &data, &stale);
        IconWorkerResult result = stored ? ICON_WORKER_READY :
            icon_worker_load(&worker, path, (unsigned)px, &data, profiling ? &timing : NULL);
        bool ok = result == ICON_WORKER_READY;
        if (ok) isolated += !stored;
        else if (result == ICON_WORKER_ERROR) {
            if (!fallback_tried) {
                fallback_tried = true;
                co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
            }
            ok = SUCCEEDED(co) && icon_load_timed(path, px, &data, profiling ? &timing : NULL);
        }
        if (ok && !stored) icon_store_write(key, &data);
        if (refresh) {
            icon_free(&data);
            continue;
        }
        AcquireSRWLockExclusive(&icon_lock);
        icon_batch_loaded++;
        icon_batch_stored += stored;
        if (profiling) {
            icon_batch_timing.lookup += timing.lookup;
            icon_batch_timing.acquire += timing.acquire;
            icon_batch_timing.convert += timing.convert;
            icon_batch_timing.finish += timing.finish;
        }
        item->mips = data;
        item->ok = ok;
        item->stale = stale;
        item->state = ICON_READY;
        icon_revision++;
        unsigned demand = item->demand;
        bool first_visible = demand == icon_demand && demand != announced_demand;
        if (first_visible) announced_demand = demand;
        ReleaseSRWLockExclusive(&icon_lock);

        ++batch;
        if (first_visible || batch >= 8 || GetTickCount64() - ping >= 80) {
            popup_invalidate();
            ping = GetTickCount64();
            batch = 0;
        }
    }
    icon_worker_stop(&worker);
    if (isolated) trace("launchpad: isolated icon worker delivered %u icons and exited", isolated);
    if (SUCCEEDED(co)) CoUninitialize();
    return 0;
}

static IconSlot *icon_for(const wchar_t *path, int px, int *budget, bool visible)
{
    if (wcslen(path) >= ARRAYSIZE(icon_cache[0].path)) return NULL;
    int size = px <= 32 ? 32 : px <= 64 ? 64 : px <= 128 ? 128 : 256;
    int evict = -1, least_pending = -1;
    unsigned visible_waiting = 0;
    AcquireSRWLockExclusive(&icon_lock);
    for (int i = 0; i < ICON_CACHE; i++) {
        IconSlot *item = &icon_cache[i];
        if (item->state && item->px >= size && !wcscmp(item->path, path)) {
            if (item->state == ICON_READY) item->touched = ++icon_clock;
            else if (item->state == ICON_WAIT && visible && item->demand != icon_demand) {
                item->demand = icon_demand;
                item->touched = ++icon_clock;
            }
            bool ready = item->state == ICON_READY;
            ReleaseSRWLockExclusive(&icon_lock);
            return ready ? item : NULL;
        }
        if (item->state == ICON_EMPTY ||
            (item->state == ICON_READY && (evict < 0 || (icon_cache[evict].state != ICON_EMPTY &&
                                                        item->touched < icon_cache[evict].touched))))
            evict = i;
        if (item->state == ICON_WAIT && item->demand == icon_demand) visible_waiting++;
        if (item->state == ICON_WAIT && item->demand != icon_demand &&
            (least_pending < 0 || item->touched < icon_cache[least_pending].touched))
            least_pending = i;
    }
    if (evict < 0) evict = least_pending;
    if (evict >= 0 && *budget > 0) {
        (*budget)--;
        IconSlot *item = &icon_cache[evict];
        IconMips before = item->mips;
        *item = (IconSlot){0};
        wcscpy(item->path, path);
        item->px = size;
        item->touched = ++icon_clock;
        item->state = ICON_WAIT;
        item->demand = visible ? icon_demand : 0;
        if (lp_icon_start(icon_workers, visible_waiting + (visible ? 1u : 0u), visible)) {
            HANDLE h = CreateThread(NULL, 0, icon_worker, NULL, 0, NULL);
            if (h) {
                if (!icon_workers) {
                    icon_batch_start = GetTickCount64();
                    icon_batch_loaded = icon_batch_stored = icon_batch_peak = 0;
                    icon_batch_timing = (IconLoadTiming){0};
                }
                if (++icon_workers > icon_batch_peak) icon_batch_peak = icon_workers;
                CloseHandle(h);
            } else if (!icon_workers) item->state = ICON_READY;
        }
        ReleaseSRWLockExclusive(&icon_lock);
        icon_free(&before);
        return NULL;
    }
    ReleaseSRWLockExclusive(&icon_lock);
    return NULL;
}


static int by_category_key(const void *a, const void *b);

static void read_policy(void *ctx, const char *key, const char *value)
{
    (void)ctx;
    if (strlen(key) != 16 || value[0] < '1' || value[0] > '3' || (value[1] && value[1] != ',') ||
        L.policy_count >= LP_MAX) return;
    int rank = value[1] ? atoi(value + 2) : 0;
    if (rank < 0 || rank > LP_MAX) rank = 0;
    CategoryOverride *entry = &L.policies[L.policy_count++];
    memcpy(entry->key, key, sizeof entry->key);
    entry->category = value[0] - '0' + rank * LP_RESULT_RANK;
}

static void reload_policy(void)
{
    L.policy_count = 0;
    config_read_section(app.cfg_path, "launchpad-result-options", read_policy, NULL);
    qsort(L.policies, (size_t)L.policy_count, sizeof L.policies[0], by_category_key);
    L.policy_ready = true;
    ++L.policy_stamp;
    L.filter_dirty = true;
}

int launchpad_result_policy(const wchar_t *path)
{
    if (!L.policy_ready) reload_policy();
    if (!L.policy_count || !*path) return 0;
    CategoryOverride key = {0};
    lp_category_key(path, key.key);
    const CategoryOverride *entry = bsearch(&key, L.policies, (size_t)L.policy_count, sizeof L.policies[0], by_category_key);
    return entry ? entry->category : 0;
}

static void policy_text(int policy, wchar_t text[16])
{
    int bits = policy % LP_RESULT_RANK, rank = policy / LP_RESULT_RANK;
    if ((bits & LP_RESULT_PIN) && rank) swprintf(text, 16, L"%d,%d", bits, rank);
    else swprintf(text, 16, L"%d", bits);
}

bool launchpad_result_option(const wchar_t *path, int option)
{
    if (!path || !*path || (option != LP_RESULT_PIN && option != LP_RESULT_HIDE)) return false;
    char key[17];
    lp_category_key(path, key);
    int policy = launchpad_result_policy(path) ^ option;
    wchar_t value[16];
    policy_text(policy, value);
    if (!config_set(app.cfg_path, "launchpad-result-options", key, value)) return false;
    reload_policy();
    return true;
}

static int app_match(const wchar_t *name, const wchar_t *q, const char *fuzzy)
{
    int score = search_match_tokens_w(name, q);
    if (score > 0) return score;
    size_t n = wcslen(q);
    if (n < 3 || !fuzzy[0]) return 0;
    char utf8[sizeof(((LpApp *)0)->name) * 2];
    return WideCharToMultiByte(CP_UTF8, 0, name, -1, utf8, sizeof utf8, NULL, NULL) &&
           has_match(fuzzy, utf8);
}

static LpUsage app_recent_usage(const LpApp *a)
{
    char key[17];
    lp_category_key(a->path, key);
    LpUsage usage = L.usage_tracking ? a->usage : (LpUsage){0};
    for (int i = 0; i < LP_LAUNCHES; i++)
        if (!strcmp(L.launches[i].key, key)) {
            usage.last = lp_recent_last(usage, L.launches[i].usage.last, true);
            if (L.launches[i].usage.launches > usage.launches)
                usage.launches = L.launches[i].usage.launches;
            break;
        }
    return usage;
}

typedef struct BrowseEntry {
    int index, policy;
    LpUsage usage;
} BrowseEntry;

static int by_home_entry(const void *left, const void *right)
{
    const BrowseEntry *a = left, *b = right;
    if (a->policy & b->policy & LP_RESULT_PIN) {
        int left_rank = a->policy / LP_RESULT_RANK, right_rank = b->policy / LP_RESULT_RANK;
        if (left_rank != right_rank)
            return !left_rank ? 1 : !right_rank ? -1 : left_rank - right_rank;
    }
    int order = lp_home_order(a->policy & LP_RESULT_PIN, a->usage, b->policy & LP_RESULT_PIN, b->usage);
    return order ? order : a->index - b->index;
}

static int home_entries(BrowseEntry *visible, bool include_hidden)
{
    int count = 0;
    for (int i = 0; i < L.n; i++) {
        int policy = launchpad_result_policy(L.list[i].path);
        if (!lp_search_visible(true, include_hidden, policy & LP_RESULT_HIDE)) continue;
        visible[count++] = (BrowseEntry){i, policy, app_recent_usage(&L.list[i])};
    }
    qsort(visible, (size_t)count, sizeof *visible, by_home_entry);
    return count;
}

static int by_hit(const void *a, const void *b)
{
    const AppHit *x = a, *y = b;
    if (x->score != y->score) return y->score - x->score;
    if (x->pinned != y->pinned) return y->pinned - x->pinned;
    int usage = lp_usage_order((LpUsage){x->launches, x->last}, (LpUsage){y->launches, y->last});
    return usage ? usage : _wcsicmp(x->name, y->name);
}

static void keep_hit(AppHit *hits, int *count, int cap, const AppHit *candidate,
                     int (*compare)(const void *, const void *))
{
    if (*count < cap) { hits[(*count)++] = *candidate; return; }
    int worst = 0;
    for (int i = 1; i < cap; i++)
        if (compare(&hits[i], &hits[worst]) > 0) worst = i;
    if (compare(candidate, &hits[worst]) < 0) hits[worst] = *candidate;
}

static AppHit app_hit(const LpApp *app, int policy)
{
    AppHit hit = {0};
    wcscpy(hit.name, app->name);
    wcscpy(hit.path, app->path);
    wcscpy(hit.artwork, app->artwork);
    hit.pinned = (policy & LP_RESULT_PIN) != 0;
    hit.hidden = (policy & LP_RESULT_HIDE) != 0;
    return hit;
}

int launchpad_find(const wchar_t *query, AppHit *out, int cap, bool include_hidden, int *page, int *total)
{
    if (cap <= 0) return 0;
    if (!L.lock_ok) launchpad_refresh();
    if (!L.policy_ready) reload_policy();
    static struct {
        AppHit best[LP_FIND_MAX];
        wchar_t query[128];
        unsigned catalog, policy, usage;
        int n, cap, page, total;
        bool hidden, valid, tracking;
    } cache;
    AppHit *best = cache.best;
    int n = 0;
    char fuzzy[128] = "";
    size_t length = 0;
    while (query[length] && query[length] <= 0x7f && length < sizeof fuzzy - 1) length++;
    if (length >= 3 && !query[length])
        for (size_t i = 0; i < length; i++)
            fuzzy[i] = (char)search_ascii_lower((unsigned char)query[i]);
    EnterCriticalSection(&L.lock);
    if (cache.valid && cache.catalog == L.catalog_stamp && cache.policy == L.policy_stamp && cache.cap == cap &&
        cache.usage == L.usage_stamp && cache.page == *page && cache.tracking == L.usage_tracking && cache.hidden == include_hidden && !wcscmp(cache.query, query)) {
        *total = cache.total;
        n = cache.n;
        memcpy(out, best, (size_t)n * sizeof *out);
        LeaveCriticalSection(&L.lock);
        return n;
    }
    cache.catalog = L.catalog_stamp;
    cache.policy = L.policy_stamp;
    cache.usage = L.usage_stamp;
    cache.tracking = L.usage_tracking;
    *total = 0;
    if (!*query) {
        BrowseEntry visible[LP_MAX];
        *total = home_entries(visible, include_hidden);
        int last = *total ? (*total - 1) / cap : 0;
        if (*page < 0) *page = last;
        if (*page > last) *page = 0;
        for (int i = *page * cap; i < *total && n < cap; i++)
            best[n++] = app_hit(&L.list[visible[i].index], visible[i].policy);
    } else {
        for (int i = 0; i < L.n; i++) {
            const LpApp *a = &L.list[i];
            int score = app_match(a->name, query, fuzzy);
            if (score < 4 && text_ends_with(a->path, L".exe")) {
                const wchar_t *file = wcsrchr(a->path, L'\\');
                if (file) {
                    int exe_score = search_match_tokens_w(file + 1, query);
                    if (exe_score >= 4) score = exe_score;
                    else if (exe_score > score && score == 0) score = exe_score;
                }
            }
            if (!score) continue;
            int policy = launchpad_result_policy(a->path);
            if (!lp_search_visible(false, include_hidden, policy & LP_RESULT_HIDE)) continue;
            AppHit h = app_hit(a, policy);
            h.score = score;
            LpUsage usage = app_recent_usage(a);
            h.launches = usage.launches;
            h.last = usage.last;
            keep_hit(best, &n, cap, &h, by_hit);
        }
        qsort(best, (size_t)n, sizeof best[0], by_hit);
    }
    LeaveCriticalSection(&L.lock);
    cache.page = *page;
    cache.total = *total;
    cache.valid = wcslen(query) < ARRAYSIZE(cache.query);
    if (cache.valid) wcscpy(cache.query, query);
    cache.hidden = include_hidden;
    cache.cap = cap;
    cache.n = n;
    memcpy(out, best, (size_t)n * sizeof *out);
    return n;
}

bool launchpad_home_move(const wchar_t *path, int to)
{
    if (!L.lock_ok || !path || !*path) return false;
    if (!L.policy_ready) reload_policy();
    BrowseEntry visible[LP_MAX];
    int order[LP_MAX + 1], pins = 0, from = -1;
    EnterCriticalSection(&L.lock);
    int count = home_entries(visible, false);
    for (int i = 0; i < count; i++)
        if (!_wcsicmp(L.list[visible[i].index].path, path)) from = i;
    for (int i = 0; from >= 0 && i < count; i++)
        if (i != from && (visible[i].policy & LP_RESULT_PIN)) order[pins++] = i;
    if (from >= 0) {
        if (to < 0) to = 0;
        if (to > pins) to = pins;
        memmove(order + to + 1, order + to, (size_t)(pins - to) * sizeof *order);
        order[to] = from;
        pins++;
    }
    char (*keys)[17] = pins ? malloc((size_t)pins * sizeof *keys) : NULL;
    wchar_t (*values)[16] = pins ? malloc((size_t)pins * sizeof *values) : NULL;
    const char **key_list = pins ? malloc((size_t)pins * sizeof *key_list) : NULL;
    const wchar_t **value_list = pins ? malloc((size_t)pins * sizeof *value_list) : NULL;
    bool ok = keys && values && key_list && value_list;
    for (int i = 0; ok && i < pins; i++) {
        lp_category_key(L.list[visible[order[i]].index].path, keys[i]);
        policy_text(visible[order[i]].policy % LP_RESULT_RANK | LP_RESULT_PIN | ((i + 1) * LP_RESULT_RANK), values[i]);
        key_list[i] = keys[i];
        value_list[i] = values[i];
    }
    LeaveCriticalSection(&L.lock);
    ok = ok && config_set_many(app.cfg_path, "launchpad-result-options", key_list, value_list, pins);
    free(keys);
    free(values);
    free(key_list);
    free(value_list);
    if (ok) reload_policy();
    return ok;
}

const Image *launchpad_icon(const wchar_t *path, float px, int *budget, bool *pending)
{
    IconSlot *slot = icon_for(path, (int)px, budget, true);
    if (!slot && pending) *pending = true;
    return slot && slot->ok ? icon_pick(&slot->mips, px) : NULL;
}


const Image *launchpad_app_icon(const wchar_t *path, const wchar_t *artwork, float px, int *budget)
{
    const Image *im = artwork[0] ? launchpad_icon(artwork, px, budget, NULL) : NULL;
    return im ? im : launchpad_icon(path, px, budget, NULL);
}

static const wchar_t *category_label(int category)
{
    static const wchar_t *const labels[] = {L"All apps", L"Games", L"Work & development", L"Web browsers",
                                            L"Media", L"System tools", L"Other apps", L"Projects", L"Favorites",
                                            L"Recent apps", L"Most used", L"Pinned"};
    if (category >= LP_CUSTOM_1 && category < LP_GROUPS) {
        const wchar_t *name = app.cfg.lp_group_names[category - LP_CUSTOM_1];
        if (*name) return name;
    }
    return labels[category];
}

static void read_category(void *ctx, const char *key, const char *value)
{
    (void)ctx;
    char *end;
    long category = strtol(value, &end, 10);
    if (strlen(key) != 16 || *end || end == value || category <= LP_ALL || category >= LP_GROUPS ||
        L.override_count >= LP_MAX) return;
    CategoryOverride *entry = &L.overrides[L.override_count++];
    memcpy(entry->key, key, sizeof entry->key);
    entry->category = (int)category;
}

static int by_category_key(const void *a, const void *b)
{
    return strcmp(((const CategoryOverride *)a)->key, ((const CategoryOverride *)b)->key);
}

static void read_categories(void)
{
    L.override_count = 0;
    config_read_section(app.cfg_path, "launchpad-categories", read_category, NULL);
    qsort(L.overrides, (size_t)L.override_count, sizeof L.overrides[0], by_category_key);
}

static int app_category(const LpApp *a)
{
    if (!L.override_count) return a->category;
    CategoryOverride key = {0};
    lp_category_key(a->path, key.key);
    CategoryOverride *entry = bsearch(&key, L.overrides, (size_t)L.override_count, sizeof L.overrides[0], by_category_key);
    return entry ? entry->category : a->category;
}

static int by_recent_index(const void *left, const void *right)
{
    int a = *(const int *)left, b = *(const int *)right;
    int rank = lp_recent_order(app_recent_usage(&L.list[a]), app_recent_usage(&L.list[b]));
    return rank ? rank : (a > b) - (a < b);
}

static void filter(void)
{
    L.nf = 0;
    if (L.float_category == LP_PINNED) {
        for (int i = 0; i < L.n; i++)
            if ((launchpad_result_policy(L.list[i].path) & LP_RESULT_PIN) &&
                contains_i(L.list[i].name, L.query)) L.filtered[L.nf++] = i;
        return;
    }
    if (L.float_category == LP_RECENT || L.float_category == LP_FREQUENT) {
        for (int i = 0; i < L.n; i++) {
            LpApp *a = &L.list[i];
            if (contains_i(a->name, L.query) && lp_rank_match(L.float_category, app_recent_usage(a)))
                L.filtered[L.nf++] = i;
        }
        if (L.float_category == LP_RECENT)
            qsort(L.filtered, (size_t)L.nf, sizeof L.filtered[0], by_recent_index);
        return;
    }
    for (int priority = 1; priority >= 0; --priority)
        for (int i = 0; i < L.n; i++) {
            LpApp *a = &L.list[i];
            if ((!!(launchpad_result_policy(a->path) & LP_RESULT_PIN) == priority) &&
                (!L.float_category || app_category(a) == L.float_category) && contains_i(a->name, L.query))
                L.filtered[L.nf++] = i;
        }
}

void launchpad_note_launch(const wchar_t *path)
{
    if (!L.lock_ok) return;
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    uint64_t now = ((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    UsageEntry recent = {0};
    recent.usage.last = now;
    recent.usage.launches = 1;
    lp_category_key(path, recent.key);
    EnterCriticalSection(&L.lock);
    int slot = 0;
    for (int i = 0; i < LP_LAUNCHES; i++) {
        if (!strcmp(L.launches[i].key, recent.key)) {
            slot = i;
            uint32_t launches = L.launches[i].usage.launches;
            recent.usage.launches = launches < UINT32_MAX ? launches + 1 : launches;
            break;
        }
        if (L.launches[i].usage.last < L.launches[slot].usage.last) slot = i;
    }
    L.launches[slot] = recent;
    save_launches();
    ++L.usage_stamp;
    LeaveCriticalSection(&L.lock);
    popup_invalidate();
}

static const wchar_t *empty_message(void)
{
    if (!L.n) return L"Finding your apps…";
    if (*L.query) return L"No matching apps";
    if (L.float_category == LP_PINNED) return L"No pinned apps yet";
    if (L.float_category == LP_RECENT || L.float_category == LP_FREQUENT)
        return L"No app history yet";
    return L"No apps in this category";
}

static void power_button(Popup *p, Ui *u, float x, float y)
{
    if (menubar_power_button(p, u, x, y, &L.power_at)) L.power_pending = u->again = true;
}

static void request_context(Popup *p, Ui *u, const LpApp *a)
{
    L.context_pending = u->again = true;
    L.context_at = (POINT){(LONG)u->mx, (LONG)u->my};
    ClientToScreen(p->hwnd, &L.context_at);
    L.context_app = a ? *a : (LpApp){0};
}

static DWORD WINAPI launch_worker(void *arg)
{
    wchar_t *path = arg;
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    SHELLEXECUTEINFOW sei = {0};
    sei.cbSize = sizeof sei;
    sei.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
    sei.lpVerb = L"open";
    sei.lpFile = path;
    wchar_t dir[MAX_PATH];
    if (local_folder(path) && wcslen(path) < ARRAYSIZE(dir)) {
        wcscpy(dir, path);
        wchar_t *slash = wcsrchr(dir, L'\\');
        if (slash) { slash[slash == dir + 2] = 0; sei.lpDirectory = dir; }
    }
    sei.nShow = SW_SHOWNORMAL;
    if (ShellExecuteExW(&sei)) launchpad_note_launch(path);
    else trace("launchpad: could not open %ls (%lu)", path, GetLastError());
    free(path);
    if (SUCCEEDED(co)) CoUninitialize();
    return 0;
}

static bool launch(const LpApp *a)
{
    wchar_t *path = _wcsdup(a->path);
    HANDLE h = path ? CreateThread(NULL, 0, launch_worker, path, 0, NULL) : NULL;
    if (!h) { free(path); return false; }
    CloseHandle(h);
    return true;
}

enum { LP_OPEN = 1, LP_PIN, LP_REVEAL, LP_REFRESH, LP_ADD_GAMES, LP_ADD_APPS, LP_PIN_LAUNCHER,
       LP_ADMIN, LP_WINDOWS, LP_SET_CATEGORY = 100, LP_SHOW_CATEGORY = 200 };

static void context_menu(Popup *p)
{
    L.context_pending = false;
    LpApp a = L.context_app;
    HMENU m = CreatePopupMenu();
    if (!m) return;
    Item target = {0};
    if (a.path[0]) {
        target.kind = ITEM_APP;
        wcsncpy(target.path, a.path, ARRAYSIZE(target.path) - 1);
        wcsncpy(target.label, a.name, ARRAYSIZE(target.label) - 1);
        item_resolve(&target);
        AppendMenuW(m, MF_STRING, LP_OPEN, L"Open");
        if (apps_can_run_as_admin(&target)) AppendMenuW(m, MF_STRING, LP_ADMIN, L"Run as administrator");
        if (!contains_i(a.path, L"://")) AppendMenuW(m, MF_STRING, LP_WINDOWS, L"Windows options…");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
        AppendMenuW(m, MF_STRING, LP_PIN_LAUNCHER,
                    launchpad_result_policy(a.path) & LP_RESULT_PIN ? L"Unpin from Launcher and Search" : L"Pin in Launcher and Search");
        bool can_pin = app.napps < APP_MAX_ITEMS && !contains_i(a.path, L"://");
        for (int i = 0; i < app.napps && can_pin; ++i)
            if (!app.apps[i].separator && !_wcsicmp(app.apps[i].path, a.path)) can_pin = false;
        if (can_pin) AppendMenuW(m, MF_STRING, LP_PIN, L"Pin to Dock");
        if (local_folder(a.path)) AppendMenuW(m, MF_STRING, LP_REVEAL, L"Show in File Explorer");
        HMENU categories = CreatePopupMenu();
        if (categories) {
            AppendMenuW(categories, MF_STRING, LP_SET_CATEGORY, L"Automatic");
            int selected = app_category(&a);
            for (int i = 1; i < LP_GROUPS; i++)
                AppendMenuW(categories, MF_STRING | (selected == i ? MF_CHECKED : 0), LP_SET_CATEGORY + i, category_label(i));
            if (!AppendMenuW(m, MF_POPUP, (UINT_PTR)categories, L"Move to category")) DestroyMenu(categories);
        }
    } else {
        HMENU categories = CreatePopupMenu();
        if (categories) {
            for (int i = 0; i < LP_GROUPS; i++)
                AppendMenuW(categories, MF_STRING | (L.float_category == i ? MF_CHECKED : 0),
                            LP_SHOW_CATEGORY + i, category_label(i));
            if (!AppendMenuW(m, MF_POPUP, (UINT_PTR)categories, L"Categories")) DestroyMenu(categories);
        }
        AppendMenuW(m, MF_STRING, LP_ADD_GAMES, L"Add game folder…");
        AppendMenuW(m, MF_STRING, LP_ADD_APPS, L"Add app folder…");
        AppendMenuW(m, MF_STRING, LP_REFRESH, L"Refresh apps");
    }
    POINT pt = L.context_at;
    RECT anchor = {pt.x, pt.y, pt.x + 1, pt.y + 1};
    if (a.path[0]) trace("launchpad: context for %ls (category=%ls)", a.name, category_label(app_category(&a)));
    int choice = menu_track_child(m, p, anchor);
    DestroyMenu(m);
    if (choice == LP_OPEN) p->done = launch(&a);
    else if (choice == LP_ADMIN) {
        if (apps_run_as_admin(&target, p->hwnd)) { launchpad_note_launch(a.path); p->done = true; }
    } else if (choice == LP_WINDOWS) {
        if (!apps_windows_menu(&target, p->hwnd, pt))
            MessageBoxW(p->hwnd, L"Windows does not provide a shortcut menu for this item.", L"Launchpad", MB_OK | MB_ICONINFORMATION);
    } else if (choice == LP_PIN_LAUNCHER) {
        if (launchpad_result_option(a.path, LP_RESULT_PIN)) { L.page = L.float_selected = 0; L.slide = 0.f; }
        else MessageBoxW(p->hwnd, L"Launchpad could not save the pin.", L"Launchpad", MB_OK | MB_ICONERROR);
    } else if (choice == LP_PIN && config_pin(app.cfg_path, a.path)) app_reload();
    else if (choice == LP_REVEAL) reveal_in_explorer(a.path);
    else if (choice == LP_REFRESH) launchpad_refresh();
    else if (choice == LP_ADD_GAMES || choice == LP_ADD_APPS) launchpad_add_folder(p->hwnd, choice == LP_ADD_GAMES);
    else if (choice >= LP_SET_CATEGORY && choice < LP_SET_CATEGORY + LP_GROUPS) {
        char key[17];
        wchar_t value[12];
        lp_category_key(a.path, key);
        swprintf(value, ARRAYSIZE(value), L"%d", choice - LP_SET_CATEGORY);
        if (config_set(app.cfg_path, "launchpad-categories", key, value)) read_categories();
        else MessageBoxW(p->hwnd, L"Launchpad could not save the category.", L"Launchpad", MB_OK | MB_ICONERROR);
        L.page = L.float_selected = 0;
        L.slide = 0.f;
        L.filter_dirty = true;
    } else if (choice >= LP_SHOW_CATEGORY && choice < LP_SHOW_CATEGORY + LP_GROUPS) {
        L.float_category = choice - LP_SHOW_CATEGORY;
        L.page = L.float_selected = 0;
        L.slide = 0.f;
        L.filter_dirty = true;
    }
    p->dirty = true;
}

static void body(Popup *p, Canvas *c)
{
    const Image *g = &p->glass.src;
    if (g->px) {
        size_t n = (size_t)g->w * (size_t)g->h;
        uint32_t *backdrop_pixels = malloc(n * sizeof *backdrop_pixels);
        if (backdrop_pixels) {
            unsigned dim = app.dark ? 128u : 158u;
            for (size_t i = 0; i < n; i++) {
                uint32_t p = g->px[i];
                uint32_t r = ((p >> 16) & 255u) * dim / 255u;
                uint32_t green = ((p >> 8) & 255u) * dim / 255u;
                uint32_t b = (p & 255u) * dim / 255u;
                backdrop_pixels[i] = 0xFF000000u | (r << 16) | (green << 8) | b;
            }
            BITMAPINFO bi = {0};
            bi.bmiHeader.biSize = sizeof bi.bmiHeader;
            bi.bmiHeader.biWidth = g->w;
            bi.bmiHeader.biHeight = -g->h;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            SetStretchBltMode(c->dc, HALFTONE);
            SetBrushOrgEx(c->dc, 0, 0, NULL);
            int drawn = StretchDIBits(c->dc, 0, 0, c->w, c->h, 0, 0, g->w, g->h, backdrop_pixels, &bi, DIB_RGB_COLORS, SRCCOPY);
            GdiFlush();
            free(backdrop_pixels);
            if (drawn > 0) {
                size_t total = (size_t)c->w * (size_t)c->h;
                for (size_t i = 0; i < total; i++) c->px[i] |= 0xFF000000u;
                return;
            }
        }
    }
    canvas_fill_rect(c, 0.f, 0.f, (float)c->w, (float)c->h, (Rgba){0.14f, 0.15f, 0.18f, 1.f});
}


typedef struct Layer {
    HWND     h;
    Canvas   cv;
    int      page;
    unsigned stamp;
    unsigned icons;
    uint64_t pending;
    bool     visible;
    int      x, y;
} Layer;

static struct {
    Layer    ly[3];
    unsigned stamp;
    int      alpha;
    HWND     owner;
    float    scale, W, top, cellw, cellh, gx, isz;
    int      cols, rows, per, pages, label_px, lh;
    unsigned demand_stamp;
    int      demand_page;
    int      mx0, my0;
    bool     dragging, drag_armed;
    float    drag_x0, drag_slide0;
    LARGE_INTEGER last;
} G;

static bool g_layer_class;

static void layer_class(void)
{
    if (g_layer_class) return;
    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.hInstance = app.inst;
    wc.lpfnWndProc = DefWindowProcW;
    wc.lpszClassName = L"DockLayer";
    RegisterClassExW(&wc);
    g_layer_class = true;
}

static void layers_free(bool fade)
{
    for (int i = 0; i < 3; i++) {
        Layer *l = &G.ly[i];
        if (l->h) {
            if (fade && l->visible) popup_fade_out(l->h, &l->cv, G.alpha, popup_anim_seconds() * 0.75f, 0, 0);
            else DestroyWindow(l->h);
        }
        canvas_free(&l->cv);
        memset(l, 0, sizeof *l);
        l->page = -1;
    }
}

static int layer_x(int pg) { return G.mx0 + (int)lroundf(((float)pg - L.slide) * G.W); }
static int layer_y(void) { return G.my0 + (int)lroundf(G.top); }

static void layer_draw(Layer *l, int pg, int *budget, unsigned icons)
{
    float s = G.scale;
    int w = (int)G.W, h = G.lh;
    if (!canvas_resize(&l->cv, w, h)) return;
    canvas_clear(&l->cv);
    Canvas *c = &l->cv;
    Rgba white = { 1.f, 1.f, 1.f, 0.96f };
    l->pending = 0;
    for (int k = 0; k < G.per; k++) {
        int idx = pg * G.per + k;
        if (idx >= L.nf) break;
        const LpApp *a = &L.list[L.filtered[idx]];
        float cx = G.gx + (float)(k % G.cols) * G.cellw, cy = (float)(k / G.cols) * G.cellh;
        float isz = G.isz;
        float ix = cx + (G.cellw - isz) * 0.5f, iy = cy + 10.f * s;
        IconSlot *slot = icon_for(a->artwork[0] ? a->artwork : a->path, (int)isz, budget, true);
        if (slot && slot->ok) {
            const Image *im = icon_pick(&slot->mips, isz);
            if (im) canvas_image(c, im, ix, iy, isz, 1.f, 1.f);
        } else {
            Rgba ph = { 1.f, 1.f, 1.f, 0.10f };
            canvas_rrect(c, ix + 4.f * s, iy + 4.f * s, isz - 8.f * s, isz - 8.f * s, UI_RADIUS_CARD * s, ph, ph, 0.f);
            ui_draw_glyph(c, GL_APPWINDOW, ix + isz * 0.5f, iy + isz * 0.48f,
                          (int)roundf(isz * 0.48f), (Rgba){1.f, 1.f, 1.f, 0.6f});
            if (!slot) l->pending |= UINT64_C(1) << k;
        }
        ui_draw_text(c, a->name, cx + G.cellw * 0.5f, cy + 10.f * s + isz + 18.f * s, G.label_px, FW_MEDIUM,
                     white, UI_CENTER, G.cellw - 14.f * s);
    }
    l->page = pg;
    l->stamp = G.stamp;
    l->icons = icons;
    if (!l->h) {
        layer_class();
        l->h = CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
                               L"DockLayer", L"", WS_POPUP, 0, 0, w, h, G.owner, NULL, app.inst, NULL);
        if (!l->h) return;
    }
    l->x = layer_x(pg);
    l->y = layer_y();
    canvas_present_alpha(c, l->h, l->x, l->y, G.alpha);
    if (!l->visible) {
        ShowWindow(l->h, SW_SHOWNOACTIVATE);
        l->visible = true;
    }
}

static Layer *layer_for(int pg, int keep_a, int keep_b)
{
    for (int i = 0; i < 3; i++)
        if (G.ly[i].page == pg) return &G.ly[i];
    for (int i = 0; i < 3; i++)
        if (G.ly[i].page != keep_a && G.ly[i].page != keep_b) return &G.ly[i];
    return &G.ly[0];
}

static void layer_patch(Layer *l, int pg, int *budget, unsigned icons)
{
    Canvas *c = &l->cv;
    RECT dirty = { 0 };
    GdiFlush();
    for (int k = 0; k < G.per; k++) {
        uint64_t bit = UINT64_C(1) << k;
        if (!(l->pending & bit)) continue;
        int idx = pg * G.per + k;
        if (idx >= L.nf) break;
        const LpApp *a = &L.list[L.filtered[idx]];
        IconSlot *slot = icon_for(a->artwork[0] ? a->artwork : a->path, (int)G.isz, budget, true);
        if (!slot) continue;
        l->pending &= ~bit;
        const Image *im = slot->ok ? icon_pick(&slot->mips, G.isz) : NULL;
        if (!im) continue;
        float ix = G.gx + (float)(k % G.cols) * G.cellw + (G.cellw - G.isz) * 0.5f;
        float iy = (float)(k / G.cols) * G.cellh + 10.f * G.scale;
        RECT cell = { (LONG)fmaxf(0.f, floorf(ix)), (LONG)fmaxf(0.f, floorf(iy)),
                      (LONG)fminf((float)c->w, ceilf(ix + G.isz)),
                      (LONG)fminf((float)c->h, ceilf(iy + G.isz)) };
        if (IsRectEmpty(&cell)) continue;
        for (LONG y = cell.top; y < cell.bottom; y++)
            memset(c->px + (size_t)y * (size_t)c->w + (size_t)cell.left, 0,
                   (size_t)(cell.right - cell.left) * sizeof(*c->px));
        canvas_image(c, im, ix, iy, G.isz, 1.f, 1.f);
        UnionRect(&dirty, &dirty, &cell);
    }
    l->icons = icons;
    if (!IsRectEmpty(&dirty))
        canvas_present_rect(c, l->h, l->x, l->y, G.alpha, &dirty);
}

static void layers_update(void)
{
    int first = (int)floorf(L.slide), last = (int)ceilf(L.slide);
    if (first < 0) first = 0;
    if (last >= G.pages) last = G.pages - 1;
    int budget = 48;
    unsigned icons = icons_version();
    bool moving = G.dragging || fabsf(L.slide - (float)L.page) > 0.01f;
    bool used[3] = { false, false, false };
    for (int pg = first; pg <= last; pg++) {
        Layer *l = layer_for(pg, first, last);
        if (!l->h || l->page != pg || l->stamp != G.stamp ||
            l->cv.w != (int)G.W || l->cv.h != G.lh) {
            layer_draw(l, pg, &budget, icons);
        } else {
            int x = layer_x(pg), y = layer_y();
            if ((x != l->x || y != l->y) &&
                SetWindowPos(l->h, NULL, x, y, 0, 0,
                             SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOOWNERZORDER)) {
                l->x = x;
                l->y = y;
            }
            if (!moving && l->pending && l->icons != icons)
                layer_patch(l, pg, &budget, icons);
        }
        if (l->h && !l->visible) { ShowWindow(l->h, SW_SHOWNOACTIVATE); l->visible = true; }
        used[l - G.ly] = true;
    }
    for (int i = 0; i < 3; i++)
        if (!used[i] && G.ly[i].visible) {
            ShowWindow(G.ly[i].h, SW_HIDE);
            G.ly[i].visible = false;
        }
    if (!moving) {
        for (int pg = first - 1; pg <= last + 1; pg++) {
            if (pg < 0 || pg >= G.pages || (pg >= first && pg <= last)) continue;
            for (int row = 0; row < G.per && budget > 0; row++) {
                int i = pg * G.per + row;
                if (i < L.nf) {
                    const LpApp *a = &L.list[L.filtered[i]];
                    icon_for(a->artwork[0] ? a->artwork : a->path, (int)G.isz, &budget, false);
                }
            }
        }
    }
}

static void on_alpha(Popup *p, int alpha)
{
    (void)p;
    if (alpha < 0) {
        layers_free(true);
        return;
    }
    G.alpha = alpha;
    for (int i = 0; i < 3; i++)
        if (G.ly[i].h && G.ly[i].visible) layered_pose(&G.ly[i].cv, G.ly[i].h, INT_MIN, INT_MIN, alpha);
}

static bool smooth_damp(float *x, float *v, float target, float smooth, float dt)
{
    float omega = 2.f / fmaxf(smooth, 0.02f), xx = omega * dt;
    float e = 1.f / (1.f + xx + 0.48f * xx * xx + 0.235f * xx * xx * xx);
    float change = *x - target, temp = (*v + omega * change) * dt;
    *v = (*v - omega * temp) * e;
    *x = target + (change + temp) * e;
    if (fabsf(*x - target) < 0.0005f && fabsf(*v) < 0.01f) {
        *x = target;
        *v = 0.f;
        return false;
    }
    return true;
}

static void draw(Popup *p, Ui *u)
{
    p->vsync = false;
    Canvas *c = u->c;
    float s = u->s, W = (float)c->w, H = (float)c->h;
    LARGE_INTEGER now, f;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&f);
    float dt = G.last.QuadPart ? (float)((double)(now.QuadPart - G.last.QuadPart) / (double)f.QuadPart) : 0.f;
    G.last = now;
    if (dt > 0.05f) dt = 0.05f;
    if (!L.started) {
        L.started = true;
        if (L.focus_search) u->focus = 1;
        G.owner = p->hwnd;
        G.mx0 = p->x;
        G.my0 = p->y;
        G.alpha = p->shown_alpha;
    }
    if (u->pressed) L.armed = true;
    if (!L.armed) u->released = false;
    Rgba white = { 1.f, 1.f, 1.f, 0.96f }, dim = { 1.f, 1.f, 1.f, 0.55f };

    float fw = 260.f * s, fh = 34.f * s, fx = (W - fw) * 0.5f, fy = 46.f * s;
    UiTheme keep = u->th;
    ui_theme(&u->th, true);
    wchar_t before[96];
    wcscpy(before, L.query);
    bool enter = ui_text_field(u, 1, fx, fy, fw, fh, L.query, 96, L"Search", GL_SEARCH, false);
    const int views[] = { LP_ALL, LP_PINNED, LP_RECENT, LP_FREQUENT };
    float tab = fminf(118.f*s, W/4.f), tabs_x = (W - tab*4.f)*0.5f, tabs_y = fy + fh + 6.f*s;
    bool view_changed = false;
    for (int i = 0; i < (int)ARRAYSIZE(views); i++) {
        int view = views[i];
        if (ui_row(u, 70 + i, tabs_x + (float)i*tab, tabs_y, tab, 28.f*s,
                   NULL, category_label(view), NULL, false, true, L.float_category == view)) {
            L.float_category = view;
            view_changed = true;
        }
    }
    power_button(p, u, W - 106.f*s, 20.f*s);
    bool on_field = ui_inside(u, fx, fy, fw, fh + 35.f*s) || ui_inside(u, tabs_x, tabs_y, tab*4.f, 28.f*s) ||
                    ui_inside(u, W - 106.f*s, 20.f*s, 84.f*s, 28.f*s);

    EnterCriticalSection(&L.lock);
    static const LpApp *seen_list;
    if (!G.stamp || view_changed || L.filter_dirty || wcscmp(before, L.query) || seen_list != L.list) {
        seen_list = L.list;
        L.filter_dirty = false;
        filter();
        L.page = 0;
        G.stamp++;
    }

    G.scale = s;
    G.W = W;
    G.cellw = 136.f * s;
    G.cellh = 128.f * s;
    G.top = fy + fh + 40.f * s;
    float bottom = H - 70.f * s;
    G.cols = (int)fmaxf(1.f, fminf(8.f, floorf((W - 80.f * s) / G.cellw)));
    G.rows = (int)fmaxf(1.f, fminf(5.f, floorf((bottom - G.top) / G.cellh)));
    G.per = G.cols * G.rows;
    G.pages = L.nf ? (L.nf + G.per - 1) / G.per : 1;
    G.gx = (W - (float)G.cols * G.cellw) * 0.5f;
    G.isz = roundf(68.f * s);
    G.label_px = (int)roundf(12.5f * s);
    G.lh = (int)ceilf((float)G.rows * G.cellh);
    if (!L.query[0] || G.pages > 1) {
        if (u->wheel < -0.5f || u->key == VK_RIGHT || u->key == VK_NEXT) L.page++;
        if (u->wheel > 0.5f || u->key == VK_LEFT || u->key == VK_PRIOR) L.page--;
    }
    if (L.page >= G.pages) L.page = G.pages - 1;
    if (L.page < 0) L.page = 0;

    int hot_idx = -1;
    bool at_rest = fabsf(L.slide - (float)L.page) < 0.01f && !G.dragging;
    if (at_rest && u->my >= G.top && u->my < G.top + (float)G.lh) {
        int col = (int)floorf((u->mx - G.gx) / G.cellw), row = (int)floorf((u->my - G.top) / G.cellh);
        if (col >= 0 && col < G.cols && row >= 0 && row < G.rows) {
            float lx = u->mx - G.gx - (float)col * G.cellw, ly = u->my - G.top - (float)row * G.cellh;
            int idx = L.page * G.per + row * G.cols + col;
            if (lx > 8.f * s && lx < G.cellw - 8.f * s && ly < G.cellh - 8.f * s && idx < L.nf) hot_idx = idx;
        }
    }

    if (u->context_click && !on_field)
        request_context(p, u, hot_idx < 0 ? NULL : &L.list[L.filtered[hot_idx]]);

    if (u->pressed && !on_field) {
        G.drag_armed = true;
        G.drag_x0 = u->mx;
        G.drag_slide0 = L.slide;
    }
    if (G.drag_armed && u->down && G.pages > 1 && fabsf(u->mx - G.drag_x0) > 8.f * s) G.dragging = true;
    if (G.dragging) {
        float sl = G.drag_slide0 - (u->mx - G.drag_x0) / W;
        float lo = 0.f, hi = (float)(G.pages - 1);
        if (sl < lo) sl = lo - (lo - sl) * 0.3f;
        if (sl > hi) sl = hi + (sl - hi) * 0.3f;
        L.slide = sl;
        L.slide_v = 0.f;
    }
    bool clicked_item = false;
    if (u->released) {
        if (G.dragging) {
            float moved = G.drag_slide0 - L.slide;
            if (moved > 0.12f) L.page = (int)floorf(G.drag_slide0) - 1;
            else if (moved < -0.12f) L.page = (int)ceilf(G.drag_slide0) + 1;
            if (L.page >= G.pages) L.page = G.pages - 1;
            if (L.page < 0) L.page = 0;
            u->consumed = true;
        } else if (hot_idx >= 0 && !u->consumed && G.drag_armed) {
            u->consumed = true;
            clicked_item = true;
            p->done = launch(&L.list[L.filtered[hot_idx]]);
        }
        G.dragging = G.drag_armed = false;
    }
    if (system_reduces_motion() && !G.dragging) { L.slide = (float)L.page; L.slide_v = 0.f; }
    if (!G.dragging && fabsf(L.slide - (float)L.page) > 0.0001f) {
        float secs = fmaxf(0.1f, app.cfg.lp_speed / 1000.f);
        smooth_damp(&L.slide, &L.slide_v, (float)L.page, secs * 0.32f, dt);
        p->vsync = true;
        u->again = true;
    }
    if (enter && L.nf > 0 && !clicked_item) {
        p->done = launch(&L.list[L.filtered[0]]);
    }
    if (!p->done && L.nf > 0) {
        if (G.demand_stamp != G.stamp || G.demand_page != L.page) {
            G.demand_stamp = G.stamp;
            G.demand_page = L.page;
            AcquireSRWLockExclusive(&icon_lock);
            if (!++icon_demand) ++icon_demand;
            ReleaseSRWLockExclusive(&icon_lock);
        }
        layers_update();
    }
    if (L.nf == 0)
        for (int i = 0; i < 3; i++)
            if (G.ly[i].visible) { ShowWindow(G.ly[i].h, SW_HIDE); G.ly[i].visible = false; }

    float my = G.top + (bottom - G.top) * 0.5f;
    if (L.nf == 0) {
        const wchar_t *msg = empty_message();
        ui_draw_text(c, msg, W * 0.5f, my, (int)roundf(15.f * s), FW_MEDIUM, dim, UI_CENTER, 0.f);
    }
    LeaveCriticalSection(&L.lock);

    float dy = H - 42.f * s;
    if (G.pages > 1) {
        float d = 7.f * s, gap = 9.f * s, total = (float)G.pages * d + (float)(G.pages - 1) * gap;
        float x = (W - total) * 0.5f;
        for (int i = 0; i < G.pages && i < 40; i++) {
            float k = 1.f - fminf(1.f, fabsf(L.slide - (float)i));
            Rgba col = { 1.f, 1.f, 1.f, 0.35f + 0.61f * k };
            canvas_rrect(c, x, dy, d, d, d * 0.5f, col, col, 0.f);
            if (ui_inside(u, x - 4.f * s, dy - 8.f * s, d + 8.f * s, d + 16.f * s) && u->released && !u->consumed) {
                L.page = i;
                u->consumed = true;
            }
            x += d + gap;
        }
    }
    (void)white;
    u->th = keep;

    int pad = (int)(10.f * s);
    p->nclip = 4;
    p->clip[0] = (RECT){ (int)fx - pad, (int)fy - pad, (int)(fx + fw) + pad, (int)(fy + fh + 36.f*s) + pad };
    p->clip[3] = (RECT){(int)(W - 110.f*s), 0, (int)W, (int)(58.f*s)};
    p->clip[1] = (RECT){ 0, (int)(dy - 12.f * s), (int)W, (int)(dy + 20.f * s) };
    p->clip[2] = (RECT){ 0, (int)(my - 16.f * s), (int)W, (int)(my + 16.f * s) };

    if (u->released && !u->consumed && !on_field) p->done = true;
}

static bool float_profile;
static int64_t float_render_total, float_render_max;
static unsigned float_render_count;

static void draw_floating(Popup *p, Ui *u)
{
    LARGE_INTEGER began;
    if (float_profile) QueryPerformanceCounter(&began);
    float s = u->s, x = p->ox, y = p->oy, w = p->w * s, h = p->h * s;
    if (!L.started) {
        L.started = true;
        u->focus = 1;
    }
    wchar_t previous[96];
    wcscpy(previous, L.query);
    bool enter = ui_text_field(u, 1, x + 16.f*s, y + 14.f*s, w - 127.f*s, 34.f*s,
                               L.query, 96, L"Search apps", GL_SEARCH, false);
    power_button(p, u, x + w - 101.f*s, y + 17.f*s);
    bool reset = wcscmp(previous, L.query) != 0;
    float rail = fminf(w * 0.34f, 172.f*s), start = x + rail + 16.f*s, usable = w - rail - 28.f*s;
    ui_draw_text(u->c, L"Library", x + 19.f*s, y + 74.f*s,
                 (int)lroundf(11.f*s), FW_SEMIBOLD, u->th.text2, UI_LEFT, rail - 20.f*s);
    static const int views[] = {LP_ALL, LP_PINNED, LP_RECENT, LP_FREQUENT, LP_GAMES, LP_WORK, LP_WEB, LP_MEDIA,
                                LP_SYSTEM, LP_OTHER, LP_CUSTOM_1, LP_CUSTOM_2};
    int visible_groups = (int)fmaxf(1.f, fminf((float)LP_VIEWS, floorf((h / s - 133.f) / 29.f)));
    if (ui_inside(u, x, y + 80.f*s, rail, h - 80.f*s) && u->wheel != 0.f) {
        L.category_scroll += u->wheel < 0.f ? 1 : -1;
        u->wheel = 0.f;
    }
    if (L.category_scroll < 0) L.category_scroll = 0;
    if (L.category_scroll > LP_VIEWS - visible_groups) L.category_scroll = LP_VIEWS - visible_groups;
    for (int row = 0; row < visible_groups; row++) {
        int i = views[L.category_scroll + row];
        if (ui_row(u, 41 + i, x + 9.f*s, y + (87.f+29.f*row)*s, rail - 8.f*s, 27.f*s,
                   NULL, category_label(i), NULL, false, true, L.float_category == i)) {
            L.float_category = i;
            reset = true;
        }
    }
    if (ui_row(u, 59, x + 9.f*s, y + h - 42.f*s, rail - 8.f*s, 27.f*s,
               GL_FOLDER, L"Add game folder…", NULL, false, true, false)) {
        L.context_pending = L.pick_game_folder = u->again = true;
    }
    int cols = lp_grid_fit(usable/s, 91.f);
    int rows = lp_grid_fit(h/s - 112.f, 84.f);
    int per = cols * rows;
    bool grid_changed = G.per != per || G.cols != cols;
    G.per = per;
    G.cols = cols;
    if (grid_changed && float_profile) trace("launchpad: floating grid %dx%d", cols, rows);
    EnterCriticalSection(&L.lock);
    static const LpApp *seen_list;
    if (reset || L.filter_dirty || seen_list != L.list) filter();
    seen_list = L.list;
    L.filter_dirty = false;
    if (reset) L.float_selected = L.page = 0;
    else if (grid_changed) L.page = L.float_selected / per;
    int pages = L.nf ? (L.nf + per - 1) / per : 1;
    int delta_page = (u->wheel < 0.f || u->key == VK_NEXT) - (u->wheel > 0.f || u->key == VK_PRIOR);
    if (ui_row(u, 61, start, y + h - 42.f*s, 85.f*s, 25.f*s, NULL, L"Previous", NULL, false, L.page > 0, false))
        delta_page = -1;
    if (ui_row(u, 62, x + w - 92.f*s, y + h - 42.f*s, 76.f*s, 25.f*s, NULL, L"Next", NULL, false, L.page+1 < pages, false))
        delta_page = 1;
    if (delta_page) {
        L.page = (int)fmaxf(0.f, fminf((float)(pages-1), (float)(L.page+delta_page)));
        L.float_selected = L.page*per;
    }
    int step = u->key == VK_DOWN ? cols : u->key == VK_UP ? -cols :
               u->key == VK_RIGHT ? 1 : u->key == VK_LEFT ? -1 : 0;
    if (step && L.nf) {
        L.float_selected = (int)fmaxf(0.f, fminf((float)(L.nf-1), (float)(L.float_selected+step)));
        L.page = L.float_selected/per;
    }
    if (L.page >= pages) L.page = pages - 1;
    if (L.float_selected >= L.nf) L.float_selected = L.page * per;
    if (grid_changed || G.demand_page != L.page || G.demand_stamp != (unsigned)L.float_category + 1u || reset) {
        G.demand_page = L.page;
        G.demand_stamp = (unsigned)L.float_category + 1u;
        AcquireSRWLockExclusive(&icon_lock);
        if (!++icon_demand) ++icon_demand;
        ReleaseSRWLockExclusive(&icon_lock);
    }
    float cell = usable / (float)cols;
    int budget = per;
    const LpApp *context_app = NULL;
    for (int j = 0; j < per && L.page*per+j < L.nf; j++) {
        int k = L.page*per+j, ident = 100+j;
        const LpApp *a = &L.list[L.filtered[k]];
        float left = start + (float)(j%cols)*cell, top = y + (64.f + (float)(j/cols)*84.f)*s;
        float cx = left + cell*0.5f, sz = 47.f*s;
        bool highlighted = k == L.float_selected || ui_inside(u, left + 2.f*s, top, cell - 4.f*s, 76.f*s);
        if (ui_row(u, ident, left + 2.f*s, top, cell - 4.f*s, 76.f*s,
                   NULL, L"", NULL, false, true, k == L.float_selected)) {
            L.float_selected = k;
            p->done = launch(a);
        }
        if (u->context_click && ui_inside(u, left + 2.f*s, top, cell - 4.f*s, 76.f*s)) context_app = a;
        const Image *im = launchpad_app_icon(a->path, a->artwork, sz, &budget);
        if (im) canvas_image(u->c, im, cx - sz*0.5f, top + 4.f*s, sz, 1.f, 1.f);
        else ui_draw_glyph(u->c, GL_APPWINDOW, cx, top + 28.f*s, (int)lroundf(24.f*s),
                           highlighted ? u->th.on_select : u->th.text2);
        ui_draw_text(u->c, a->name, cx, top + 63.f*s, (int)lroundf(11.f*s),
                     FW_MEDIUM, highlighted ? u->th.on_select : u->th.text, UI_CENTER, cell - 9.f*s);
    }
    if (u->context_click) request_context(p, u, context_app);
    if (enter && L.nf && !p->done) p->done = launch(&L.list[L.filtered[L.float_selected]]);
    if (!L.nf) ui_draw_text(u->c, empty_message(),
                            start + usable*0.5f, y + h*0.49f, (int)lroundf(14.f*s),
                            FW_NORMAL, u->th.text2, UI_CENTER, usable);
    LeaveCriticalSection(&L.lock);
    wchar_t count[32];
    swprintf(count, ARRAYSIZE(count), L"%d / %d", L.page+1, pages);
    ui_draw_text(u->c, count, start + usable*0.5f, y + h - 29.f*s, (int)lroundf(11.f*s),
                 FW_MEDIUM, u->th.text2, UI_CENTER, 0);
    if (float_profile) {
        LARGE_INTEGER ended;
        QueryPerformanceCounter(&ended);
        int64_t elapsed = ended.QuadPart - began.QuadPart;
        float_render_total += elapsed;
        if (elapsed > float_render_max) float_render_max = elapsed;
        float_render_count++;
    }
}

void launchpad_grid(void)
{
    static bool open;
    if (open) return;
    open = true;
    launchpad_refresh();
    read_categories();
    reload_policy();
    L.context_pending = L.pick_game_folder = L.power_pending = false;
    L.filter_dirty = true;
    L.query[0] = 0;
    L.page = L.float_category = L.float_selected = L.category_scroll = 0;
    L.slide = 0.f;
    L.slide_v = 0.f;
    L.started = false;
    L.armed = false;
    L.focus_search = true;
    memset(&G, 0, sizeof G);
    for (int i = 0; i < 3; i++) G.ly[i].page = -1;
    Popup p;
    memset(&p, 0, sizeof p);
    const bool floating = app.cfg.launchpad_floating;
    float_profile = floating && GetEnvironmentVariableW(L"DOCK_TRACE", NULL, 0);
    float_render_count = 0;
    float_render_total = float_render_max = 0;
    p.draw = floating ? draw_floating : draw;
    p.separate_context_click = true;
    p.body_draw = floating ? NULL : body;
    p.on_alpha = floating ? NULL : on_alpha;
    p.place = floating ? POP_CENTER : POP_FULLSCREEN;
    p.plain = !floating;
    p.first_glass = floating;
    p.radius = floating ? 20.f : 0.f;
    POINT pt;
    GetCursorPos(&pt);
    p.anchor.left = pt.x;
    p.anchor.top = pt.y;
    p.anchor.right = pt.x + 1;
    p.anchor.bottom = pt.y + 1;
    p.w = floating ? app.cfg.lp_width : 100.f;
    p.h = floating ? app.cfg.lp_height : 100.f;
    if (floating) { p.min_w = 540.f; p.min_h = 360.f; p.max_w = 1160.f; p.max_h = 780.f; }
    if (popup_open(&p)) {
        unsigned unsaved_size = 0;
        while (popup_step(&p)) {
            if (p.size_axes && !p.resizing) {
                unsaved_size |= p.size_axes;
                p.size_axes = 0;
                if (config_set_launchpad_size(app.cfg_path, &app.cfg, p.w, p.h, unsaved_size))
                    unsaved_size = 0;
            }
            if (L.power_pending) {
                L.power_pending = false;
                menubar_power_menu(&p, L.power_at);
                p.dirty = true;
            }
            if (!L.context_pending) continue;
            if (L.pick_game_folder) {
                L.context_pending = L.pick_game_folder = false;
                launchpad_add_folder(p.hwnd, true);
                p.dirty = true;
            } else context_menu(&p);
        }
        popup_close(&p);
        unsaved_size |= p.size_axes;
        if (unsaved_size && !config_set_launchpad_size(app.cfg_path, &app.cfg, p.w, p.h, unsaved_size))
            trace("launchpad: could not save floating bounds");
    }
    if (float_profile && float_render_count) {
        LARGE_INTEGER freq;
        if (QueryPerformanceFrequency(&freq) && freq.QuadPart) {
            double ms = 1000.0 / (double)freq.QuadPart;
            trace("launchpad: floating content draw frames=%u avg=%.2fms max=%.2fms",
                  float_render_count, float_render_total*ms/float_render_count, float_render_max*ms);
        }
    }
    layers_free(false);
    app_schedule_idle_release();
    dock_background_changed();
    menubar_background_changed();
    open = false;
    app_wake();
}
