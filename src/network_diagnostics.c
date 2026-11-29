#include "network_tools.h"
#include "target_parser.h"
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include <wininet.h>
#include <windns.h>
#include <wincrypt.h>
#include <stdio.h>
#include <stdlib.h>

static void report_error(HWND hwnd, const wchar_t* target, const wchar_t* kind, DWORD error) {
    wchar_t code[512];
    const wchar_t* reason = L"网络或系统错误";
    switch (error) {
    case ERROR_INTERNET_SEC_CERT_DATE_INVALID: reason = L"证书已过期或尚未生效"; break;
    case ERROR_INTERNET_SEC_CERT_CN_INVALID: reason = L"证书域名不匹配"; break;
    case ERROR_INTERNET_INVALID_CA: reason = L"不受信任的证书颁发机构"; break;
    case ERROR_INTERNET_SEC_CERT_REV_FAILED: reason = L"无法完成证书吊销检查"; break;
    case ERROR_INTERNET_SEC_CERT_REVOKED: reason = L"证书已被吊销"; break;
    case ERROR_INTERNET_SEC_CERT_ERRORS: reason = L"证书校验失败（可能有多项错误）"; break;
    case ERROR_INTERNET_TIMEOUT: reason = L"网络超时"; break;
    case ERROR_INTERNET_NAME_NOT_RESOLVED: reason = L"域名解析失败"; break;
    }
    swprintf_s(code, 512, L"%s；错误代码 %lu", reason, error);
    post_result(hwnd, target, kind, L"失败", code, L"", L"");
}

typedef struct { wchar_t values[512][512]; unsigned count; int failed; } DnsAnswers;
static int dns_answer_compare(const void* a, const void* b) { return wcscmp(a, b); }
static const wchar_t* dns_type_name(WORD type) {
    switch (type) {
    case DNS_TYPE_A: return L"A";
    case DNS_TYPE_AAAA: return L"AAAA";
    case DNS_TYPE_MX: return L"MX";
    case DNS_TYPE_TEXT: return L"TXT";
    case DNS_TYPE_CNAME: return L"CNAME";
    case DNS_TYPE_NS: return L"NS";
    case DNS_TYPE_SOA: return L"SOA";
    default: return L"其他";
    }
}
static int dns_record_text(const DNS_RECORDW* r, wchar_t* text) {
    text[0] = 0;
    switch (r->wType) {
    case DNS_TYPE_A: {
        struct in_addr a; a.s_addr = r->Data.A.IpAddress;
        InetNtopW(AF_INET, &a, text, 512); break;
    }
    case DNS_TYPE_AAAA: InetNtopW(AF_INET6, (void*)&r->Data.AAAA.Ip6Address, text, 512); break;
    case DNS_TYPE_MX: _snwprintf_s(text, 512, _TRUNCATE, L"%u %s", r->Data.MX.wPreference, r->Data.MX.pNameExchange); break;
    case DNS_TYPE_CNAME: case DNS_TYPE_NS:
        _snwprintf_s(text, 512, _TRUNCATE, L"%s", r->Data.PTR.pNameHost); break;
    case DNS_TYPE_SOA:
        _snwprintf_s(text, 512, _TRUNCATE, L"%s %s serial=%lu refresh=%lu retry=%lu expire=%lu minimum=%lu",
            r->Data.SOA.pNamePrimaryServer, r->Data.SOA.pNameAdministrator, r->Data.SOA.dwSerialNo,
            r->Data.SOA.dwRefresh, r->Data.SOA.dwRetry, r->Data.SOA.dwExpire, r->Data.SOA.dwDefaultTtl); break;
    case DNS_TYPE_TEXT:
        for (DWORD i = 0; i < r->Data.TXT.dwStringCount; ++i) {
            if (i) wcsncat_s(text, 512, L" ", _TRUNCATE);
            wcsncat_s(text, 512, r->Data.TXT.pStringArray[i], _TRUNCATE);
        }
        break;
    default: return 0;
    }
    return 1;
}
static void dns_query_set(ThreadParams* p, const wchar_t* target, IP4_ARRAY* server, DnsAnswers* answers) {
    const WORD types[] = {DNS_TYPE_A, DNS_TYPE_AAAA, DNS_TYPE_CNAME, DNS_TYPE_MX, DNS_TYPE_TEXT, DNS_TYPE_NS, DNS_TYPE_SOA};
    const wchar_t* source = server ? p->dnsServer : L"系统DNS";
    for (unsigned t = 0; t < sizeof(types) / sizeof(types[0]) && !is_task_stopped(); ++t) {
        WORD type = types[t];
        if (p->dnsType && type != p->dnsType) continue;
        PDNS_RECORDW records = NULL;
        DNS_STATUS error = DnsQuery_W(target, type, DNS_QUERY_BYPASS_CACHE | DNS_QUERY_NO_HOSTS_FILE |
            DNS_QUERY_TREAT_AS_FQDN, server, &records, NULL);
        if (error && error != DNS_INFO_NO_RECORDS) {
            wchar_t message[80]; swprintf_s(message, 80, L"DNS错误 %ld", error);
            post_result(p->hwndNotify, target, dns_type_name(type), message, source, L"", L"查询失败；不参与一致性判断");
            answers->failed = 1;
        } else {
            int found = 0;
            for (PDNS_RECORDW r = records; r && !is_task_stopped(); r = r->pNext) {
                if (r->Flags.S.Section != DnsSectionAnswer) continue;
                wchar_t text[512], ttl[32];
                if (!dns_record_text(r, text)) continue;
                swprintf_s(ttl, 32, L"%lu", r->dwTtl);
                post_result(p->hwndNotify, target, dns_type_name(r->wType), text, source, ttl, r->pName);
                ++found;
                if (answers->count < 512) {
                    if (_snwprintf_s(answers->values[answers->count++], 512, _TRUNCATE, L"%s:%s:%s", r->pName, dns_type_name(r->wType), text) < 0) answers->failed = 1;
                } else answers->failed = 1;
                /* Truncated values cannot establish full answer equality. */
                if (wcslen(text) >= 511) answers->failed = 1;
            }
            if (!found && !is_task_stopped()) post_result(p->hwndNotify, target, dns_type_name(type), L"无记录", source, L"", L"");
        }
        if (records) DnsRecordListFree((PDNS_RECORD)records, DnsFreeRecordList);
    }
    qsort(answers->values, answers->count, sizeof(answers->values[0]), dns_answer_compare);
    /* Collapse exact duplicate answers; preserve TXT and other record case. */
    unsigned n = 0;
    for (unsigned i = 0; i < answers->count; ++i)
        if (!n || wcscmp(answers->values[n - 1], answers->values[i])) {
            if (n != i) wcscpy_s(answers->values[n], 512, answers->values[i]);
            ++n;
        }
    answers->count = n;
}
static void diagnose_dns(ThreadParams* p, const wchar_t* target) {
    DnsAnswers* system = calloc(1, sizeof(*system));
    DnsAnswers* custom = calloc(1, sizeof(*custom));
    if (!system || !custom) { free(system); free(custom); report_error(p->hwndNotify, target, L"DNS", ERROR_NOT_ENOUGH_MEMORY); return; }
    dns_query_set(p, target, NULL, system);
    if (*p->dnsServer && !is_task_stopped()) {
        IP4_ARRAY server = {0};
        server.AddrCount = 1;
        if (InetPtonW(AF_INET, p->dnsServer, &server.AddrArray[0]) != 1) {
            report_error(p->hwndNotify, target, L"DNS服务器", ERROR_INVALID_PARAMETER);
        } else {
            dns_query_set(p, target, &server, custom);
            if (!is_task_stopped()) {
                int equal = system->count == custom->count;
                for (unsigned i = 0; equal && i < system->count; ++i) equal = !wcscmp(system->values[i], custom->values[i]);
                post_result(p->hwndNotify, target, L"对比", system->failed || custom->failed ? L"无法完整比较" : equal ? L"答案一致" : L"答案不同",
                    p->dnsServer, L"", L"系统DNS vs 指定DNS；忽略TTL与返回顺序，区分文本大小写");
            }
        }
    }
    free(system); free(custom);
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

static void report_certificate(ThreadParams* p, HINTERNET request, const wchar_t* input);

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
        else if (!is_task_stopped() && p->task != TASK_CERT) {
            wchar_t code[16], elapsed[32];
            swprintf_s(code, 16, L"%lu", status);
            swprintf_s(elapsed, 32, L"%llu ms", GetTickCount64() - start);
            post_result(p->hwndNotify, input, code, elapsed,
                parts.nScheme == INTERNET_SCHEME_HTTPS ? L"HTTPS（系统证书校验）" : L"HTTP（未加密）", L"响应头耗时；不跟随重定向", L"");
        }
        if (p->task == TASK_CERT && parts.nScheme == INTERNET_SCHEME_HTTPS && !is_task_stopped()) report_certificate(p, request, input);
        else if (p->task == TASK_CERT) post_result(p->hwndNotify, input, L"证书", L"不适用", L"HTTP未加密", L"", L"");
        InternetCloseHandle(request);
    }
    InternetCloseHandle(session);
}

static void cert_field(ThreadParams* p, const wchar_t* target, const wchar_t* name, const wchar_t* value, const wchar_t* status) {
    post_result(p->hwndNotify, target, name, value, status, L"", L"");
}
static void cert_date(const FILETIME* time, wchar_t* out, size_t size) {
    SYSTEMTIME utc;
    if (FileTimeToSystemTime(time, &utc)) swprintf_s(out, size, L"%04u-%02u-%02u %02u:%02u:%02u UTC", utc.wYear, utc.wMonth, utc.wDay, utc.wHour, utc.wMinute, utc.wSecond);
    else wcscpy_s(out, size, L"无法读取");
}
static void report_certificate(ThreadParams* p, HINTERNET request, const wchar_t* input) {
    PCCERT_CHAIN_CONTEXT chain = NULL;
    DWORD length = sizeof(chain);
    if (!InternetQueryOptionW(request, INTERNET_OPTION_SERVER_CERT_CHAIN_CONTEXT, &chain, &length)) {
        report_error(p->hwndNotify, input, L"证书", GetLastError()); return;
    }
    if (!chain || !chain->cChain || !chain->rgpChain[0]->cElement) {
        if (chain) CertFreeCertificateChain(chain);
        report_error(p->hwndNotify, input, L"证书", ERROR_INVALID_DATA); return;
    }
    PCCERT_CONTEXT cert = chain->rgpChain[0]->rgpElement[0]->pCertContext;
    wchar_t text[512];
    CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, 0, NULL, text, 512);
    cert_field(p, input, L"主体", text, L"系统TLS校验已通过");
    CertGetNameStringW(cert, CERT_NAME_SIMPLE_DISPLAY_TYPE, CERT_NAME_ISSUER_FLAG, NULL, text, 512);
    cert_field(p, input, L"颁发者", text, L"");
    cert_date(&cert->pCertInfo->NotBefore, text, 512);
    cert_field(p, input, L"生效时间", text, L"");
    cert_date(&cert->pCertInfo->NotAfter, text, 512);
    cert_field(p, input, L"到期时间", text, L"");
    FILETIME now; GetSystemTimeAsFileTime(&now);
    ULARGE_INTEGER expiry, current;
    expiry.LowPart = cert->pCertInfo->NotAfter.dwLowDateTime; expiry.HighPart = cert->pCertInfo->NotAfter.dwHighDateTime;
    current.LowPart = now.dwLowDateTime; current.HighPart = now.dwHighDateTime;
    LONGLONG difference = (LONGLONG)expiry.QuadPart - (LONGLONG)current.QuadPart;
    double days = (double)difference / 864000000000.0;
    swprintf_s(text, 512, L"%.2f 天", days);
    cert_field(p, input, L"剩余有效期", text, days < 0 ? L"已过期" : days <= p->alertDays ? L"即将到期" : L"正常");
    PCERT_EXTENSION extension = CertFindExtension(szOID_SUBJECT_ALT_NAME2, cert->pCertInfo->cExtension, cert->pCertInfo->rgExtension);
    CERT_ALT_NAME_INFO* names = NULL;
    DWORD bytes = 0; unsigned shown = 0;
    if (extension && CryptDecodeObjectEx(X509_ASN_ENCODING, X509_ALTERNATE_NAME, extension->Value.pbData,
            extension->Value.cbData, CRYPT_DECODE_ALLOC_FLAG, NULL, &names, &bytes)) {
        for (DWORD i = 0; i < names->cAltEntry && !is_task_stopped(); ++i) {
            CERT_ALT_NAME_ENTRY* name = &names->rgAltEntry[i];
            if (name->dwAltNameChoice == CERT_ALT_NAME_DNS_NAME) {
                cert_field(p, input, L"证书域名 SAN", name->pwszDNSName, L""); ++shown;
            } else if (name->dwAltNameChoice == CERT_ALT_NAME_IP_ADDRESS) {
                DWORD n = name->IPAddress.cbData;
                if ((n == 4 || n == 16) && InetNtopW(n == 4 ? AF_INET : AF_INET6, name->IPAddress.pbData, text, 512)) {
                    cert_field(p, input, L"证书IP SAN", text, L""); ++shown;
                }
            }
        }
        LocalFree(names);
    }
    if (!shown) {
        CertGetNameStringW(cert, CERT_NAME_DNS_TYPE, 0, NULL, text, 512);
        cert_field(p, input, L"证书域名", text, L"未读取到SAN，显示名称回退值");
    }
    CertFreeCertificateChain(chain);
}

unsigned int __stdcall thread_diagnostics(void* arg) {
    ThreadParams* p = arg;
    HWND hwnd = p->hwndNotify;
    int count = 0;
    wchar_t** targets = NULL;
    /* URL paths must not be interpreted as CIDR or lowercased. HTTP uses one URL per task. */
    if (p->task == TASK_HTTP || p->task == TASK_CERT) {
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
