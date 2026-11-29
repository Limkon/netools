#include "network_tools.h"
#include "target_parser.h"
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <wininet.h>
#include <stdio.h>
#include <stdlib.h>

static void report_error(HWND hwnd, const wchar_t* target, const wchar_t* kind, DWORD error) {
    wchar_t code[64];
    swprintf_s(code, 64, L"错误代码 %lu", error);
    post_result(hwnd, target, kind, L"失败", code, L"", L"");
}

/* Use the configured system resolver. Return every IPv4/IPv6 answer. */
static void diagnose_dns(ThreadParams* p, const wchar_t* target) {
    ADDRINFOW hints = {0}, *answers = NULL;
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    int error = GetAddrInfoW(target, NULL, &hints, &answers);
    if (error) { report_error(p->hwndNotify, target, L"DNS", error); return; }
    for (ADDRINFOW* a = answers; a && !is_task_stopped(); a = a->ai_next) {
        wchar_t address[64];
        void* bytes = a->ai_family == AF_INET ? (void*)&((struct sockaddr_in*)a->ai_addr)->sin_addr
                                            : (void*)&((struct sockaddr_in6*)a->ai_addr)->sin6_addr;
        if (InetNtopW(a->ai_family, bytes, address, 64))
            post_result(p->hwndNotify, target, a->ai_family == AF_INET ? L"A" : L"AAAA", address, L"系统解析器", L"", L"");
    }
    FreeAddrInfoW(answers);
}

static void diagnose_trace(ThreadParams* p, const wchar_t* target) {
    union { struct sockaddr_in v4; struct sockaddr_in6 v6; } address;
    int family = resolve_host(target, &address);
    if (family != 4) {
        post_result(p->hwndNotify, target, L"Trace", L"未执行", family == 6 ? L"此版本路由追踪仅支持IPv4" : L"解析失败", L"", L"");
        return;
    }
    HANDLE icmp = IcmpCreateFile();
    if (icmp == INVALID_HANDLE_VALUE) { report_error(p->hwndNotify, target, L"Trace", GetLastError()); return; }
    char payload[] = "NetToolTrace";
    DWORD size = sizeof(ICMP_ECHO_REPLY) + sizeof(payload) + 64;
    void* buffer = malloc(size);
    if (!buffer) { IcmpCloseHandle(icmp); return; }
    for (int hop = 1; hop <= 30 && !is_task_stopped(); ++hop) {
        IP_OPTION_INFORMATION options = {0};
        options.Ttl = (UCHAR)hop;
        DWORD replies = IcmpSendEcho(icmp, address.v4.sin_addr.s_addr, payload, sizeof(payload), &options, buffer, size, p->timeoutMs);
        wchar_t number[16], router[64] = L"*", time[32] = L"超时", status[64] = L"未响应";
        swprintf_s(number, 16, L"%d", hop);
        DWORD replyStatus = replies ? ((PICMP_ECHO_REPLY)buffer)->Status : GetLastError();
        if (replies) {
            PICMP_ECHO_REPLY reply = buffer;
            struct in_addr ip; ip.s_addr = reply->Address;
            InetNtopW(AF_INET, &ip, router, 64);
            swprintf_s(time, 32, L"%lu ms", reply->RoundTripTime);
        }
        if (replyStatus == IP_SUCCESS) wcscpy_s(status, 64, L"已到达");
        else if (replyStatus == IP_TTL_EXPIRED_TRANSIT) wcscpy_s(status, 64, L"中间节点");
        else swprintf_s(status, 64, L"状态 %lu", replyStatus);
        if (!is_task_stopped()) post_result(p->hwndNotify, target, number, router, time, status, L"");
        if (replyStatus == IP_SUCCESS || (replyStatus != IP_TTL_EXPIRED_TRANSIT && replyStatus != IP_REQ_TIMED_OUT)) break;
    }
    free(buffer);
    IcmpCloseHandle(icmp);
}

static void diagnose_http(ThreadParams* p, const wchar_t* input) {
    wchar_t url[600];
    if (wcslen(input) > 512) { report_error(p->hwndNotify, input, L"HTTP", ERROR_INVALID_PARAMETER); return; }
    if (wcsstr(input, L"://")) wcscpy_s(url, 600, input);
    else swprintf_s(url, 600, L"https://%s", input);
    URL_COMPONENTSW parts = {0};
    parts.dwStructSize = sizeof(parts);
    if (!InternetCrackUrlW(url, 0, 0, &parts) || (parts.nScheme != INTERNET_SCHEME_HTTP && parts.nScheme != INTERNET_SCHEME_HTTPS)) {
        report_error(p->hwndNotify, input, L"HTTP", ERROR_INVALID_PARAMETER); return;
    }
    HINTERNET session = InternetOpenW(L"NetToolPro/3.8", INTERNET_OPEN_TYPE_PRECONFIG, NULL, NULL, 0);
    if (!session) { report_error(p->hwndNotify, input, L"HTTP", GetLastError()); return; }
    DWORD timeout = p->timeoutMs;
    InternetSetOptionW(session, INTERNET_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
    InternetSetOptionW(session, INTERNET_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));
    InternetSetOptionW(session, INTERNET_OPTION_SEND_TIMEOUT, &timeout, sizeof(timeout));
    ULONGLONG start = GetTickCount64();
    /* Keep certificate validation enabled; do not follow redirects to hide the original status. */
    HINTERNET request = InternetOpenUrlW(session, url, NULL, 0,
        INTERNET_FLAG_RELOAD | INTERNET_FLAG_NO_CACHE_WRITE | INTERNET_FLAG_NO_AUTO_REDIRECT |
        INTERNET_FLAG_NO_UI | INTERNET_FLAG_NO_COOKIES, 0);
    if (!request) {
        if (!is_task_stopped()) report_error(p->hwndNotify, input, L"HTTP/TLS", GetLastError());
    } else {
        DWORD status = 0, length = sizeof(status);
        if (!HttpQueryInfoW(request, HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER, &status, &length, NULL))
            report_error(p->hwndNotify, input, L"HTTP", GetLastError());
        else if (!is_task_stopped()) {
            wchar_t code[16], elapsed[32];
            swprintf_s(code, 16, L"%lu", status);
            swprintf_s(elapsed, 32, L"%llu ms", GetTickCount64() - start);
            post_result(p->hwndNotify, input, code, elapsed,
                parts.nScheme == INTERNET_SCHEME_HTTPS ? L"HTTPS（系统证书校验）" : L"HTTP（未加密）", L"响应头耗时；不跟随重定向", L"");
        }
        InternetCloseHandle(request);
    }
    InternetCloseHandle(session);
}

unsigned int __stdcall thread_diagnostics(void* arg) {
    ThreadParams* p = arg;
    HWND hwnd = p->hwndNotify;
    int count = 0;
    wchar_t** targets = NULL;
    /* URL paths must not be interpreted as CIDR or lowercased. HTTP uses one URL per task. */
    if (p->task == TASK_HTTP) {
        diagnose_http(p, p->targetInput);
    } else {
        targets = split_hosts(p->targetInput, &count);
        for (int i = 0; i < count && !is_task_stopped(); ++i) {
            post_log(hwnd, i * 100 / count, L"正在诊断…（系统解析期间可能需要等待）");
            if (p->task == TASK_DNS) diagnose_dns(p, targets[i]);
            else diagnose_trace(p, targets[i]);
        }
    }
    free_string_list(targets, count > 0 ? count : 0);
    free_thread_params(p);
    post_finish(hwnd, is_task_stopped() ? L"诊断已中止。" : count < 0 ? L"目标输入无效或超过4096项。" : L"诊断完成。");
    return 0;
}
