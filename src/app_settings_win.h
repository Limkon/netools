#ifndef APP_SETTINGS_WIN_H
#define APP_SETTINGS_WIN_H
#include <winsock2.h>
#include <windows.h>
#include "app_settings.h"
#define APP_PREFERENCES_KEY L"Software\\Limkon\\NetToolPro\\Preferences"
/* Explicit root/path allow isolated tests without touching the user's preferences. */
int app_settings_load(HKEY root, const wchar_t* path, AppSettings* settings);
int app_settings_save(HKEY root, const wchar_t* path, const AppSettings* settings);
#endif
