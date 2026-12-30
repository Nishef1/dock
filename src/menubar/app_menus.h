#ifndef DOCK_APP_MENUS_H
#define DOCK_APP_MENUS_H

#include "core/common.h"

enum { APP_MENU_MAX = 12, APP_MENU_TITLE = 40 };

typedef struct AppMenus {
    int     count;
    wchar_t title[APP_MENU_MAX][APP_MENU_TITLE];
} AppMenus;

void app_menus_request(HWND window, HWND notify, UINT message);
bool app_menus_read(HWND window, AppMenus *out);
void app_menus_expand(HWND window, int index);

#endif
