#ifndef APP_SETTINGS_H
#define APP_SETTINGS_H
#include <wchar.h>
/* Only non-target preferences are persisted. No URLs, target hosts, input text or proxy credentials. */
typedef struct {
    unsigned timeoutMs, retryCount, concurrency, intervalMs;
    unsigned dnsSelection, alertSelection, showLocation;
    wchar_t ports[512], singlePorts[512], dnsServer[64];
} AppSettings;
void app_settings_defaults(AppSettings* settings);
/* Invalid individual fields fall back to defaults, rather than rejecting all preferences. */
void app_settings_validate(AppSettings* settings);
#endif
