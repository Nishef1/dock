#include "core/config.h"
#include "core/platform.h"
#include "search/index.h"
#include "shell/shell.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "Line %d: %s\n", __LINE__, #x); return false; } } while (0)

static bool applies(const Config *c, const char *key)
{
    for (int i = 0; i < kSettingCount; i++)
        if (!strcmp(kSettings[i].key, key)) return setting_applies(c, &kSettings[i]);
    return false;
}

static void check_launchpad_category(void *ctx, const char *key, const char *value)
{
    if (!strcmp(key, "0123456789abcdef") && (!strcmp(value, "7") || !strcmp(value, "3"))) *(bool *)ctx = true;
}

static bool test_settings(const wchar_t *path)
{
    Config cfg;
    CHECK(search_executable_match("nba2k14.exe", 11, false, "NBA", 3));
    CHECK(search_executable_match("nba2k13.exe", 11, false, "nba.exe", 7));
    CHECK(!search_executable_match("nba2k14.exe", 11, true, "nba", 3));
    CHECK(!search_executable_match("nba2k14.txt", 11, false, "nba", 3));
    CHECK(!search_executable_match("anba.exe", 8, false, "nba", 3));
    CHECK(search_matches_folder("nba2k14.exe", 7, "NBA 2K14"));
    CHECK(!search_matches_folder("nba2k14.exe", 7, "Backup"));
    CHECK(!search_matches_folder("nba2k14-core.exe", 12, "NBA 2K14"));
    AppEntry apps[4];
    int n;
    wchar_t exe[MAX_PATH];
    CHECK(GetModuleFileNameW(NULL, exe, MAX_PATH));
    FILE *f = _wfopen(path, L"wb");
    CHECK(f);
    CHECK(fprintf(f, "[dock]\nmonitor = primary\nshow_running = 1\nshow_recent = 8\npreview_delay = 1250\n[apps]\n; keep this comment\napp = %ls | Other\nseparator =\napp = %ls | Fixture | --one | --two ; inline comment stays\n", exe, exe) > 0);
    CHECK(fclose(f) == 0);
    CHECK(config_load(path, &cfg, apps, &n, 4) && n == 3 && apps[1].separator);
    CHECK(cfg.sr_windows_key);
    CHECK(!cfg.sr_quicklook && !cfg.follow_pointer);
    CHECK(config_set(path, "search", "windows_key", L"0"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && cfg.sr_windows_key);
    CHECK(config_set(path, "search", "launcher_windows_key", L"0"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && !cfg.sr_windows_key);
    CHECK(config_set(path, "search", "launcher_windows_key", L"1"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && cfg.sr_windows_key && cfg.sr_hotkey == 0);
    CHECK(cfg.show_running);
    CHECK(config_set(path, "dock", "vscode_projects", L"D:\\Data"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && !wcscmp(cfg.vscode_projects, L"D:\\Data"));
    CHECK(config_set(path, "dock", "show_unpinned_windows", L"1"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && cfg.show_running && n == 3);
    CHECK(config_set(path, "dock", "show_unpinned_windows", L"0"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && !cfg.show_running && n == 3);
    CHECK(wcscmp(apps[2].args, L"--one | --two") == 0);
    CHECK(!apps[2].icon_file[0]);
    CHECK(!config_set_app_icon(path, 1, exe, L"C:\\name %25 ; test.ico"));
    CHECK(!config_set_app_icon(path, 2, L"C:\\different.exe", L"C:\\name %25 ; test.ico"));
    CHECK(config_set_app_icon(path, 2, exe, L"C:\\name %25 ; test.ico"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && n == 3);
    CHECK(wcscmp(apps[2].args, L"--one | --two") == 0);
    CHECK(wcscmp(apps[2].label, L"Fixture") == 0);
    CHECK(wcscmp(apps[2].icon_file, L"C:\\name %25 ; test.ico") == 0);
    int entries[] = {2, 1, 0};
    CHECK(config_reorder(path, entries, 3));
    CHECK(config_load(path, &cfg, apps, &n, 4) && n == 3 && !apps[0].separator);
    CHECK(wcscmp(apps[0].icon_file, L"C:\\name %25 ; test.ico") == 0);
    CHECK(config_set_app_icon(path, 0, exe, L""));
    CHECK(config_load(path, &cfg, apps, &n, 4) && !apps[0].icon_file[0]);
    CHECK(wcscmp(apps[0].args, L"--one | --two") == 0);
    CHECK(config_set(path, "dock", "monitor", L"\\\\.\\DISPLAY9"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && wcscmp(cfg.monitor, L"\\\\.\\DISPLAY9") == 0);
    CHECK(config_separator(path, 0, false));
    CHECK(config_separator(path, -1, false));
    CHECK(config_load(path, &cfg, apps, &n, 4) && n == 4 && apps[0].separator);
    CHECK(config_separator(path, 0, true));
    CHECK(config_load(path, &cfg, apps, &n, 4) && n == 4 && apps[3].separator);
    CHECK(!config_separator(path, 0, true));
    CHECK(config_separator(path, 3, true));
    CHECK(config_load(path, &cfg, apps, &n, 4) && n == 3 && apps[1].separator);
    CHECK(cfg.zoom_trigger == 0 && cfg.fast_popups);
    CHECK(cfg.intellihide);
    CHECK(cfg.st_gpu_temp && cfg.mb_calendar == 2 && !cfg.mb_solar_words && cfg.mb_date_digits == 1);
    CHECK(config_set(path, "menubar", "persian_day_words", L"1"));
    CHECK(config_set(path, "menubar", "date_digits", L"persian"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && cfg.mb_solar_words && cfg.mb_date_digits == 2);
    CHECK(cfg.mb_volume_feedback && cfg.mb_reserve_space);
    CHECK(cfg.mb_clock_position == 1 && cfg.mb_weather_position == 2);
    CHECK(config_set(path, "menubar", "weather_position", L"left"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && cfg.mb_weather_position == 0);
    CHECK(config_set(path, "menubar", "weather_position", L"center"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && cfg.mb_weather_position == 1);
    CHECK(config_set(path, "menubar", "clock_position", L"left"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && cfg.mb_clock_position == 0);
    CHECK(config_set(path, "menubar", "clock_position", L"right"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && cfg.mb_clock_position == 2);
    CHECK((int)cfg.preview_delay == 500);
    CHECK(cfg.bounce_height == 80.f && cfg.bounce_duration == 1050.f && cfg.bounce_count == 4.f);
    CHECK(cfg.icon_size == 36.f && cfg.max_size == 50.f && cfg.tint == 0.f && cfg.blur == 0.f && cfg.refraction == 60.f);
    CHECK(cfg.spacing == 4.f && cfg.margin == 2.f && cfg.roundness == 65.f && cfg.shadow == 51.f);
    CHECK(cfg.magnify && cfg.magnify_range == 3.f && cfg.magnify_speed == 600.f);
    CHECK(cfg.windows_taskbar_hide);
    CHECK(config_set(path, "dock", "icon_size", L"40"));
    CHECK(config_set(path, "dock", "windows_taskbar_hide", L"0"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && cfg.icon_size == 40.f && !cfg.windows_taskbar_hide);
    CHECK(config_set(path, "dock", "preview_delay", L"700"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && (int)cfg.preview_delay == 700);
    CHECK(config_set(path, "dock", "preview_hover_delay", L"1250"));
    CHECK(config_set(path, "dock", "preview_delay", L"1250"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && (int)cfg.preview_delay == 1250);
    CHECK(config_set(path, "dock", "preview_hover_delay", L"1000"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && (int)cfg.preview_delay == 1000);
    CHECK(cfg.launchpad_floating);
    Config shown = cfg;
    shown.st_menubar = shown.st_cpu = shown.windows_taskbar_hide = true;
    shown.reserve_space = shown.autohide = false;
    shown.mb_calendar = 2;
    CHECK(applies(&shown, "launchpad_width") && !applies(&shown, "launchpad_speed"));
    CHECK(!applies(&shown, "windows_taskbar_autohide") && !applies(&shown, "calendar2"));
    CHECK(applies(&shown, "cpu_color") && applies(&shown, "intellihide") && applies(&shown, "icon_size"));
    shown.st_menubar = shown.launchpad_floating = false;
    shown.reserve_space = true;
    CHECK(!applies(&shown, "cpu_color") && !applies(&shown, "intellihide"));
    CHECK(!applies(&shown, "launchpad_width") && applies(&shown, "launchpad_speed"));
    CHECK(config_set_launchpad_size(path, &cfg, 946.f, 623.f, 3u));
    CHECK(config_load(path, &cfg, apps, &n, 4) && cfg.lp_width == 946.f && cfg.lp_height == 623.f);
    CHECK(config_set_launchpad_size(path, &cfg, 960.f, 455.f, 1u));
    CHECK(config_load(path, &cfg, apps, &n, 4) && cfg.lp_width == 960.f && cfg.lp_height == 623.f);
    CHECK(cfg.icon_size == 40.f && cfg.preview_delay == 1000.f);
    CHECK(config_set(path, "dock", "launchpad_game_folders", L"D:\\Games"));
    CHECK(config_set(path, "dock", "launchpad_group_1", L"Local projects"));
    CHECK(config_set(path, "launchpad-categories", "0123456789abcdef", L"7"));
    CHECK(config_set(path, "launchpad-result-options", "0123456789abcdef", L"3"));
    CHECK(config_load(path, &cfg, apps, &n, 4));
    CHECK(!wcscmp(cfg.lp_game_folders, L"D:\\Games") && !wcscmp(cfg.lp_group_names[0], L"Local projects"));
    CHECK(config_set(path, "menubar", "gregorian_template", L"{year}/{month}/{day}"));
    CHECK(config_set(path, "menubar", "date_color", L"#E2731A"));
    CHECK(config_set(path, "dock", "accent_color", L"#007AFF"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && !wcscmp(cfg.mb_date_template, L"{year}/{month}/{day}") &&
          !wcscmp(cfg.mb_date_color, L"#E2731A") && !wcscmp(cfg.accent_color, L"#007AFF"));
    CHECK(config_set(path, "stats", "cpu_display", L"graph"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && cfg.st_display[0] == 6);
    const AppEntry first = apps[0], last = apps[2];
    cfg.spacing = 7.f;
    cfg.mb_gap = 11.f;
    cfg.st_gpu_temp = false;
    cfg.st_marker[0] = 2;
    cfg.st_marker[1] = 1;
    for (int style = STYLE_GLASS; style <= STYLE_CLEAR; style++) {
        cfg.style = style == STYLE_CLEAR ? STYLE_SOLID : style;
        cfg.mb_style = style;
        cfg.theme = style % (THEME_DARK + 1);
        cfg.tint = 27.25f;
        cfg.blur = 18.5f;
        cfg.highlight = 69.75f;
        cfg.refraction = 52.5f;
        CHECK(config_save(path, &cfg));
        CHECK(config_load(path, &cfg, apps, &n, 4));
        CHECK(cfg.style == (style == STYLE_CLEAR ? STYLE_SOLID : style) && cfg.mb_style == style);
        CHECK(cfg.theme == style % (THEME_DARK + 1));
        CHECK(cfg.tint == 27.25f && cfg.blur == 18.5f && cfg.highlight == 69.75f && cfg.refraction == 52.5f);
    }
    CHECK(config_save(path, &cfg));
    bool launcher_category = false;
    config_read_section(path, "launchpad-categories", check_launchpad_category, &launcher_category);
    CHECK(launcher_category);
    bool result_option = false;
    config_read_section(path, "launchpad-result-options", check_launchpad_category, &result_option);
    CHECK(result_option);
    CHECK(config_load(path, &cfg, apps, &n, 4));
    CHECK((int)cfg.spacing == 7 && (int)cfg.mb_gap == 11);
    CHECK(cfg.mb_clock_position == 2 && cfg.mb_weather_position == 1);
    CHECK(!cfg.st_gpu_temp);
    CHECK(cfg.st_marker[0] == 2 && cfg.st_marker[1] == 1);
    CHECK(n == 3 && apps[1].separator);
    CHECK(!wcscmp(apps[0].label, first.label) && !wcscmp(apps[0].args, first.args));
    CHECK(!wcscmp(apps[2].label, last.label) && !wcscmp(apps[2].args, last.args));

    CHECK(config_set(path, "stats", "memory_display", L"amount"));
    CHECK(config_set(path, "stats", "memory_color", L"#39aaff"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && cfg.st_display[1] == 2);
    COLORREF color;
    CHECK(config_color(cfg.st_color[1], &color) && color == RGB(0x39, 0xaa, 0xff));
    CHECK(!config_color(L"automatic", &color));
    CHECK(!config_color(L"#abcxzz", &color));
    CHECK(cfg.mb_tray_apps && (int)cfg.mb_tray_limit == 10);
    CHECK(config_set(path, "menubar", "tray_apps", L"0"));
    CHECK(config_set(path, "menubar", "tray_limit", L"99"));
    CHECK(config_load(path, &cfg, apps, &n, 4) && !cfg.mb_tray_apps && (int)cfg.mb_tray_limit == 16);
    f = _wfopen(path, L"rb");
    CHECK(f);
    char line[2048];
    bool standalone_preserved = false, inline_preserved = false;
    while (fgets(line, sizeof line, f)) {
        if (strstr(line, "; keep this comment")) standalone_preserved = true;
        if (strstr(line, "; inline comment stays")) inline_preserved = true;
        if (standalone_preserved && inline_preserved) break;
    }
    fclose(f);
    CHECK(standalone_preserved);
    CHECK(inline_preserved);
    return true;
}

static bool test_display(void)
{
    wchar_t devices[32][CCHDEVICENAME];
    int n = display_list(devices, 32);
    CHECK(n >= 1 && n <= 32);
    RECT primary, missing, selected;
    display_select(L"primary");
    display_area(&primary, NULL);
    CHECK(primary.left == 0 && primary.top == 0);
    display_select(L"unplugged-test-monitor");
    display_area(&missing, NULL);
    CHECK(EqualRect(&primary, &missing));
    display_select(devices[n - 1]);
    display_area(&selected, NULL);
    CHECK(selected.right > selected.left && selected.bottom > selected.top);
    return true;
}

static bool test_projects(const wchar_t *root)
{
    wchar_t old[MAX_PATH], latest[MAX_PATH], ignored[MAX_PATH];
    if (wcslen(root) > MAX_PATH - 16u) return false;
    swprintf(old, MAX_PATH, L"%ls\\old", root);
    swprintf(latest, MAX_PATH, L"%ls\\new", root);
    swprintf(ignored, MAX_PATH, L"%ls\\file.txt", root);
    if (!CreateDirectoryW(root, NULL)) return false;
    bool made_old = CreateDirectoryW(old, NULL) != 0, made_latest = CreateDirectoryW(latest, NULL) != 0;
    HANDLE file = CreateFileW(ignored, GENERIC_WRITE, 0, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
    HANDLE old_handle = CreateFileW(old, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                    NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    FILETIME earlier = { 0, 0x01D90000u };
    bool timed = old_handle != INVALID_HANDLE_VALUE && SetFileTime(old_handle, NULL, NULL, &earlier);
    if (old_handle != INVALID_HANDLE_VALUE) CloseHandle(old_handle);
    ProjectPath *entries = NULL;
    int n = project_folders(root, &entries);
    bool ok = made_old && made_latest && file != INVALID_HANDLE_VALUE && timed && n == 2 &&
              entries[0].folder && !wcscmp(entries[0].path, latest) && !wcscmp(entries[1].path, old);
    free(entries);
    DeleteFileW(ignored);
    RemoveDirectoryW(old);
    RemoveDirectoryW(latest);
    RemoveDirectoryW(root);
    return ok;
}

static bool test_recent_paths(void)
{
    wchar_t path[MAX_PATH];
    CHECK(vscode_local_path("file:///d%3A/data/Code%20Repo", path));
    CHECK(!wcscmp(path, L"d:\\data\\Code Repo"));
    CHECK(vscode_local_path("file:///C:/data/100%2520.code-workspace", path));
    CHECK(!wcscmp(path, L"C:\\data\\100%20.code-workspace"));
    CHECK(!vscode_local_path("vscode-remote://ssh-remote+x/home/code", path));
    return true;
}

int main(void)
{
    wchar_t dir[MAX_PATH], path[MAX_PATH];
    if (!GetTempPathW(MAX_PATH, dir) || !GetTempFileNameW(dir, L"LDK", 0, path)) return 1;
    bool ok = test_settings(path) && test_display() && test_recent_paths();
    DeleteFileW(path);
    ok = test_projects(path) && ok;
    if (ok) puts("Customization checks passed.");
    return ok ? 0 : 1;
}
