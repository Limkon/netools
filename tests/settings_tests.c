#include "app_settings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
int main(void) {
    AppSettings s, defaults; app_settings_defaults(&s); defaults = s;
    app_settings_validate(&s);
    CHECK(!memcmp(&s, &defaults, sizeof(s)));
    s.timeoutMs = 99; s.retryCount = 101; s.concurrency = 0; s.intervalMs = 60001;
    s.dnsSelection = 8; s.alertSelection = 3; s.showLocation = 2;
    wcscpy(s.ports, L"65536"); wcscpy(s.singlePorts, L"80junk"); wcscpy(s.dnsServer, L"1.2.3.256");
    app_settings_validate(&s);
    CHECK(s.timeoutMs == defaults.timeoutMs && s.retryCount == defaults.retryCount && s.concurrency == defaults.concurrency);
    CHECK(s.intervalMs == defaults.intervalMs && s.dnsSelection == 0 && s.alertSelection == 2 && s.showLocation == 0);
    CHECK(!wcscmp(s.ports, defaults.ports) && !wcscmp(s.singlePorts, defaults.singlePorts) && !*s.dnsServer);
    s.timeoutMs = 30000; s.retryCount = 100; s.concurrency = 32; s.intervalMs = 200;
    s.dnsSelection = 7; s.alertSelection = 0; s.showLocation = 1;
    wcscpy(s.ports, L"1-65535"); wcscpy(s.singlePorts, L"80,443,80"); wcscpy(s.dnsServer, L"192.168.1.1");
    app_settings_validate(&s);
    CHECK(s.timeoutMs == 30000 && s.retryCount == 100 && s.concurrency == 32 && s.intervalMs == 200);
    CHECK(s.dnsSelection == 7 && s.alertSelection == 0 && s.showLocation == 1);
    CHECK(!wcscmp(s.ports, L"1-65535") && !wcscmp(s.dnsServer, L"192.168.1.1"));
    const wchar_t* invalid[] = {L"::1", L"host.example", L"1.2.3", L"1.2.3.4.5", L"1.2.3.4 ", L"-1.2.3.4", L"999999999.1.1.1"};
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        wcscpy(s.dnsServer, invalid[i]); app_settings_validate(&s); CHECK(!*s.dnsServer);
    }
    memset(&s, 0xff, sizeof(s)); app_settings_validate(&s);
    CHECK(s.timeoutMs == 1000 && s.ports[511] == 0 && s.dnsServer[63] == 0);
    puts("settings validation tests passed"); return 0;
}
