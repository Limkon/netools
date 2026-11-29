#include "local_info.h"
#include "app_settings_win.h"
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s (error %lu)\n", __LINE__, #x, GetLastError()); exit(1); } } while (0)
typedef struct { wchar_t expected[128]; int found, adapters, errors, rows; } Context;
static void collect(void* arg, const wchar_t* a, const wchar_t* b, const wchar_t* c, const wchar_t* d, const wchar_t* e, const wchar_t* f) {
    Context* ctx = arg; ++ctx->rows;
    CHECK(a && b && c && d && e && f);
    if (!wcscmp(c, L"读取失败")) ++ctx->errors;
    if (!wcscmp(b, L"MTU")) ++ctx->adapters;
    if (!wcscmp(a, ctx->expected) && !wcscmp(c, L"LISTEN")) {
        CHECK(wcstoul(d, NULL, 10) == GetCurrentProcessId());
        CHECK(*e && !wcscmp(f, L"TCP/IPv4")); ctx->found = 1;
    }
}
static int never_stop(void* arg) { (void)arg; return 0; }
static int stop_now(void* arg) { (void)arg; return 1; }
static void test_local_info(void) {
    WSADATA wsa; CHECK(WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    Context ctx = {0};
    struct in_addr ip; struct in6_addr ip6; wchar_t endpoint[128];
    CHECK(InetPtonW(AF_INET, L"127.0.0.1", &ip) == 1);
    CHECK(local_format_endpoint(AF_INET, &ip, 0, 43210, endpoint, 128)); CHECK(!wcscmp(endpoint, L"127.0.0.1:43210"));
    CHECK(InetPtonW(AF_INET6, L"fe80::1", &ip6) == 1);
    CHECK(local_format_endpoint(AF_INET6, &ip6, 7, 443, endpoint, 128)); CHECK(!wcscmp(endpoint, L"[fe80::1%7]:443"));
    CHECK(!local_format_endpoint(AF_UNSPEC, &ip, 0, 1, endpoint, 128));
    CHECK(!wcscmp(local_tcp_state(MIB_TCP_STATE_ESTAB), L"ESTABLISHED"));
    CHECK(!wcscmp(local_tcp_state(99999), L"UNKNOWN"));
    CHECK(local_info_collect(0, collect, never_stop, &ctx)); CHECK(ctx.adapters > 0 && !ctx.errors);
    SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP); CHECK(listener != INVALID_SOCKET);
    struct sockaddr_in address = {0}; address.sin_family = AF_INET; address.sin_addr = ip;
    CHECK(bind(listener, (struct sockaddr*)&address, sizeof(address)) == 0); CHECK(listen(listener, 1) == 0);
    int length = sizeof(address); CHECK(getsockname(listener, (struct sockaddr*)&address, &length) == 0);
    CHECK(local_format_endpoint(AF_INET, &ip, 0, ntohs(address.sin_port), ctx.expected, 128));
    CHECK(local_info_collect(1, collect, never_stop, &ctx)); CHECK(ctx.found && !ctx.errors);
    closesocket(listener);
    ctx.rows = 0; CHECK(local_info_collect(0, collect, stop_now, &ctx)); CHECK(ctx.rows == 0);
    CHECK(local_info_collect(1, collect, stop_now, &ctx)); CHECK(ctx.rows == 0);
    WSACleanup();
}
static void test_settings_registry(void) {
    wchar_t path[160]; swprintf_s(path, 160, L"Software\\Limkon\\NetToolPro_Test_%lu_%llu", GetCurrentProcessId(), GetTickCount64());
    AppSettings s, loaded;
    CHECK(app_settings_load(HKEY_CURRENT_USER, path, &loaded)); CHECK(loaded.timeoutMs == 1000);
    app_settings_defaults(&s); s.timeoutMs = 4500; s.concurrency = 16; s.dnsSelection = 5;
    wcscpy_s(s.dnsServer, 64, L"192.0.2.53"); wcscpy_s(s.ports, 512, L"443,8443");
    CHECK(app_settings_save(HKEY_CURRENT_USER, path, &s));
    CHECK(app_settings_load(HKEY_CURRENT_USER, path, &loaded));
    CHECK(loaded.timeoutMs == 4500 && loaded.concurrency == 16 && loaded.dnsSelection == 5);
    CHECK(!wcscmp(loaded.ports, L"443,8443") && !wcscmp(loaded.dnsServer, L"192.0.2.53"));
    HKEY key; CHECK(RegOpenKeyExW(HKEY_CURRENT_USER, path, 0, KEY_SET_VALUE | KEY_QUERY_VALUE, &key) == ERROR_SUCCESS);
    DWORD bad = 999999; CHECK(RegSetValueExW(key, L"TimeoutMs", 0, REG_DWORD, (BYTE*)&bad, sizeof(bad)) == ERROR_SUCCESS);
    /* Missing terminators, wrong types and invalid fields must not poison other preferences. */
    wchar_t unterminated[] = {L'8', L'0'};
    CHECK(RegSetValueExW(key, L"Ports", 0, REG_SZ, (BYTE*)unterminated, sizeof(unterminated)) == ERROR_SUCCESS);
    CHECK(RegSetValueExW(key, L"IntervalMs", 0, REG_SZ, (BYTE*)L"abc", 8) == ERROR_SUCCESS);
    CHECK(app_settings_load(HKEY_CURRENT_USER, path, &loaded));
    CHECK(loaded.timeoutMs == 1000 && loaded.intervalMs == 1000 && loaded.concurrency == 16);
    CHECK(!wcscmp(loaded.ports, L"80,443,8080,1433,3306,3389"));
    bad = 99; CHECK(RegSetValueExW(key, L"Version", 0, REG_DWORD, (BYTE*)&bad, sizeof(bad)) == ERROR_SUCCESS);
    CHECK(!app_settings_load(HKEY_CURRENT_USER, path, &loaded)); CHECK(loaded.concurrency == 8);
    RegCloseKey(key); CHECK(RegDeleteKeyW(HKEY_CURRENT_USER, path) == ERROR_SUCCESS);
}
int main(void) { test_settings_registry(); test_local_info(); puts("Windows local info and settings tests passed"); return 0; }
