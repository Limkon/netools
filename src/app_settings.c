#include "app_settings.h"
#include "target_parser.h"
#include <stdlib.h>
#include <string.h>

void app_settings_defaults(AppSettings* s) {
    memset(s, 0, sizeof(*s));
    s->timeoutMs = 1000; s->retryCount = 5; s->concurrency = 8;
    s->intervalMs = 1000; s->alertSelection = 2;
    wcscpy(s->ports, L"80,443,8080,1433,3306,3389");
    wcscpy(s->singlePorts, L"1-1024,3306,8080");
}
static int valid_ports(const wchar_t* text) {
    int n; int* ports = parse_ports(text, &n);
    free(ports);
    return n > 0;
}
static int valid_ipv4(const wchar_t* p) {
    for (unsigned part = 0; part < 4; ++part) {
        unsigned digits = 0, value = 0;
        while (*p >= L'0' && *p <= L'9') {
            value = value * 10 + (unsigned)(*p++ - L'0');
            if (++digits > 3 || value > 255) return 0;
        }
        if (!digits) return 0;
        if (part < 3 && *p++ != L'.') return 0;
    }
    return *p == 0;
}
void app_settings_validate(AppSettings* s) {
    AppSettings defaults; app_settings_defaults(&defaults);
    if (s->timeoutMs < 100 || s->timeoutMs > 30000) s->timeoutMs = defaults.timeoutMs;
    if (s->retryCount < 1 || s->retryCount > 100) s->retryCount = defaults.retryCount;
    if (s->concurrency < 1 || s->concurrency > 32) s->concurrency = defaults.concurrency;
    if (s->intervalMs < 200 || s->intervalMs > 60000) s->intervalMs = defaults.intervalMs;
    if (s->dnsSelection > 7) s->dnsSelection = defaults.dnsSelection;
    if (s->alertSelection > 2) s->alertSelection = defaults.alertSelection;
    if (s->showLocation > 1) s->showLocation = defaults.showLocation;
    /* Ensure all strings terminate even if loaded from malformed storage. */
    s->ports[511] = s->singlePorts[511] = s->dnsServer[63] = 0;
    if (!valid_ports(s->ports)) wcscpy(s->ports, defaults.ports);
    if (!valid_ports(s->singlePorts)) wcscpy(s->singlePorts, defaults.singlePorts);
    if (*s->dnsServer && !valid_ipv4(s->dnsServer)) s->dnsServer[0] = 0;
}
