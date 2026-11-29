#include "app_settings_win.h"
#include <stddef.h>

typedef struct { const wchar_t* name; size_t offset; } NumberField;
static const NumberField numbers[] = {
    {L"TimeoutMs", offsetof(AppSettings, timeoutMs)}, {L"RetryCount", offsetof(AppSettings, retryCount)},
    {L"Concurrency", offsetof(AppSettings, concurrency)}, {L"IntervalMs", offsetof(AppSettings, intervalMs)},
    {L"DnsSelection", offsetof(AppSettings, dnsSelection)}, {L"AlertSelection", offsetof(AppSettings, alertSelection)},
    {L"ShowLocation", offsetof(AppSettings, showLocation)}
};
static void load_text(HKEY key, const wchar_t* name, wchar_t* text, DWORD capacity) {
    wchar_t buffer[512] = {0};
    DWORD type = 0, bytes = capacity * sizeof(wchar_t);
    if (capacity > 512) return;
    if (RegQueryValueExW(key, name, NULL, &type, (BYTE*)buffer, &bytes) == ERROR_SUCCESS && type == REG_SZ &&
        bytes >= sizeof(wchar_t) && bytes % sizeof(wchar_t) == 0 && bytes <= capacity * sizeof(wchar_t) &&
        buffer[bytes / sizeof(wchar_t) - 1] == 0) wcscpy_s(text, capacity, buffer);
}
int app_settings_load(HKEY root, const wchar_t* path, AppSettings* settings) {
    app_settings_defaults(settings);
    HKEY key;
    LONG error = RegOpenKeyExW(root, path, 0, KEY_QUERY_VALUE, &key);
    if (error != ERROR_SUCCESS) return error == ERROR_FILE_NOT_FOUND;
    DWORD version = 0, type = 0, bytes = sizeof(version);
    if (RegQueryValueExW(key, L"Version", NULL, &type, (BYTE*)&version, &bytes) != ERROR_SUCCESS ||
        type != REG_DWORD || bytes != sizeof(version) || version != 1) { RegCloseKey(key); return 0; }
    for (unsigned i = 0; i < sizeof(numbers) / sizeof(numbers[0]); ++i) {
        DWORD value = 0; type = 0; bytes = sizeof(value);
        if (RegQueryValueExW(key, numbers[i].name, NULL, &type, (BYTE*)&value, &bytes) == ERROR_SUCCESS && type == REG_DWORD && bytes == sizeof(value))
            *(unsigned*)((char*)settings + numbers[i].offset) = (unsigned)value;
    }
    load_text(key, L"Ports", settings->ports, 512);
    load_text(key, L"SinglePorts", settings->singlePorts, 512);
    load_text(key, L"DnsServer", settings->dnsServer, 64);
    RegCloseKey(key);
    app_settings_validate(settings);
    return 1;
}
static int save_text(HKEY key, const wchar_t* name, const wchar_t* text) {
    return RegSetValueExW(key, name, 0, REG_SZ, (const BYTE*)text, (DWORD)((wcslen(text) + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}
int app_settings_save(HKEY root, const wchar_t* path, const AppSettings* settings) {
    AppSettings checked = *settings; app_settings_validate(&checked);
    HKEY key;
    if (RegCreateKeyExW(root, path, 0, NULL, 0, KEY_SET_VALUE, NULL, &key, NULL) != ERROR_SUCCESS) return 0;
    /* Invalidate the schema marker first: interrupted writes load defaults, not a mixed configuration. */
    DWORD version = 0;
    int ok = RegSetValueExW(key, L"Version", 0, REG_DWORD, (const BYTE*)&version, sizeof(version)) == ERROR_SUCCESS;
    if (!ok) { RegCloseKey(key); return 0; }
    for (unsigned i = 0; i < sizeof(numbers) / sizeof(numbers[0]); ++i) {
        DWORD value = *(const unsigned*)((const char*)&checked + numbers[i].offset);
        if (RegSetValueExW(key, numbers[i].name, 0, REG_DWORD, (const BYTE*)&value, sizeof(value)) != ERROR_SUCCESS) ok = 0;
    }
    if (!save_text(key, L"Ports", checked.ports) || !save_text(key, L"SinglePorts", checked.singlePorts) || !save_text(key, L"DnsServer", checked.dnsServer)) ok = 0;
    version = 1;
    if (ok) ok = RegSetValueExW(key, L"Version", 0, REG_DWORD, (const BYTE*)&version, sizeof(version)) == ERROR_SUCCESS;
    RegCloseKey(key);
    return ok;
}
