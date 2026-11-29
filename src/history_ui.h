#ifndef HISTORY_UI_H
#define HISTORY_UI_H
#include <winsock2.h>
#include <windows.h>
int history_ui_save(HWND owner, HWND list, unsigned task, int complete, const wchar_t* description, int automatic);
int history_ui_open(HWND owner, HWND list, unsigned* task, int* complete, wchar_t** description);
int history_ui_compare(HWND owner, HWND list, unsigned task, int complete, const wchar_t* description);
#endif
