#include "local_info.h"
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <stdio.h>
#include <stdlib.h>

#define LOCAL_MAX_BUFFER (16u * 1024u * 1024u)
static int stopped(LocalInfoStop stop, void* context) { return stop && stop(context); }
static void error_row(LocalInfoSink sink, void* context, const wchar_t* subject, DWORD error) {
    wchar_t message[96]; swprintf_s(message, 96, L"系统错误 %lu", error);
    sink(context, subject, L"", L"读取失败", L"", L"", message);
}
int local_format_endpoint(int family, const void* address, DWORD scope, unsigned short port, wchar_t* out, size_t count) {
    if (!out || !count || !address) return 0;
    out[0] = 0;
    wchar_t text[INET6_ADDRSTRLEN];
    if ((family != AF_INET && family != AF_INET6) || !InetNtopW(family, (void*)address, text, INET6_ADDRSTRLEN)) return 0;
    int n;
    if (family == AF_INET6 && scope) n = _snwprintf_s(out, count, _TRUNCATE, L"[%s%%%lu]:%u", text, scope, port);
    else if (family == AF_INET6) n = _snwprintf_s(out, count, _TRUNCATE, L"[%s]:%u", text, port);
    else n = _snwprintf_s(out, count, _TRUNCATE, L"%s:%u", text, port);
    return n >= 0;
}
static void socket_address(const SOCKET_ADDRESS* address, wchar_t* text, size_t count) {
    text[0] = 0;
    if (!address->lpSockaddr) return;
    int family = address->lpSockaddr->sa_family;
    if (family == AF_INET && address->iSockaddrLength >= (int)sizeof(struct sockaddr_in)) {
        InetNtopW(AF_INET, &((struct sockaddr_in*)address->lpSockaddr)->sin_addr, text, count);
    } else if (family == AF_INET6 && address->iSockaddrLength >= (int)sizeof(struct sockaddr_in6)) {
        struct sockaddr_in6* a = (struct sockaddr_in6*)address->lpSockaddr;
        wchar_t ip[INET6_ADDRSTRLEN];
        if (InetNtopW(AF_INET6, &a->sin6_addr, ip, INET6_ADDRSTRLEN)) {
            if (a->sin6_scope_id) _snwprintf_s(text, count, _TRUNCATE, L"%s%%%lu", ip, a->sin6_scope_id);
            else wcscpy_s(text, count, ip);
        }
    }
}
static const wchar_t* adapter_status(IF_OPER_STATUS status) {
    switch (status) {
    case IfOperStatusUp: return L"已连接";
    case IfOperStatusDown: return L"未连接";
    case IfOperStatusDormant: return L"休眠";
    case IfOperStatusNotPresent: return L"设备不存在";
    case IfOperStatusLowerLayerDown: return L"下层链路断开";
    case IfOperStatusTesting: return L"测试中";
    default: return L"未知";
    }
}
static int collect_adapters(LocalInfoSink sink, LocalInfoStop stop, void* context) {
    ULONG size = 15000, error = ERROR_BUFFER_OVERFLOW;
    IP_ADAPTER_ADDRESSES* list = NULL;
    for (int attempt = 0; attempt < 4 && error == ERROR_BUFFER_OVERFLOW && !stopped(stop, context); ++attempt) {
        free(list); list = NULL;
        if (!size || size > LOCAL_MAX_BUFFER) { error = ERROR_NOT_ENOUGH_MEMORY; break; }
        list = malloc(size);
        if (!list) { error = ERROR_NOT_ENOUGH_MEMORY; break; }
        error = GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_INCLUDE_PREFIX | GAA_FLAG_INCLUDE_GATEWAYS, NULL, list, &size);
    }
    if (stopped(stop, context)) { free(list); return 1; }
    if (error == ERROR_NO_DATA) { sink(context, L"本机", L"网卡", L"未找到网络适配器", L"", L"", L""); free(list); return 1; }
    if (error != NO_ERROR) { error_row(sink, context, L"网络适配器", error); free(list); return 0; }
    for (IP_ADAPTER_ADDRESSES* a = list; a && !stopped(stop, context); a = a->Next) {
        const wchar_t* name = a->FriendlyName ? a->FriendlyName : L"未命名适配器";
        const wchar_t* state = adapter_status(a->OperStatus);
        wchar_t indices[64], value[128];
        swprintf_s(indices, 64, L"v4:%lu / v6:%lu", a->IfIndex, a->Ipv6IfIndex);
        sink(context, name, L"描述", a->Description ? a->Description : L"", state, indices, L"只读快照，包含断开的适配器");
        swprintf_s(value, 128, L"%lu", a->Mtu); sink(context, name, L"MTU", value, state, indices, L"字节");
        sink(context, name, L"IPv4 DHCP", a->Flags & IP_ADAPTER_DHCP_ENABLED ? L"启用" : L"未启用", state, indices, L"不代表IPv6自动配置状态");
        if (a->PhysicalAddressLength && a->PhysicalAddressLength <= sizeof(a->PhysicalAddress)) {
            wchar_t mac[128] = L"";
            for (ULONG i = 0; i < a->PhysicalAddressLength; ++i) {
                wchar_t byte[8]; swprintf_s(byte, 8, i ? L"-%02X" : L"%02X", (unsigned)a->PhysicalAddress[i]);
                wcscat_s(mac, 128, byte);
            }
            sink(context, name, L"MAC", mac, state, indices, L"");
        }
        swprintf_s(value, 128, L"发送 %.2f / 接收 %.2f Mbps", a->TransmitLinkSpeed / 1000000.0, a->ReceiveLinkSpeed / 1000000.0);
        sink(context, name, L"链路速率", value, state, indices, L"接口报告值，不是测速结果；0可能表示未知");
        for (IP_ADAPTER_UNICAST_ADDRESS* ip = a->FirstUnicastAddress; ip && !stopped(stop, context); ip = ip->Next) {
            wchar_t address[128], prefix[32]; socket_address(&ip->Address, address, 128);
            swprintf_s(prefix, 32, L"前缀长度 /%u", (unsigned)ip->OnLinkPrefixLength);
            sink(context, name, ip->Address.lpSockaddr && ip->Address.lpSockaddr->sa_family == AF_INET6 ? L"IPv6" : L"IPv4", address, state, indices, prefix);
        }
        for (IP_ADAPTER_GATEWAY_ADDRESS* gateway = a->FirstGatewayAddress; gateway && !stopped(stop, context); gateway = gateway->Next) {
            wchar_t address[128]; socket_address(&gateway->Address, address, 128);
            sink(context, name, L"网关", address, state, indices, L"接口配置，不保证为当前流量选用的路由");
        }
        for (IP_ADAPTER_DNS_SERVER_ADDRESS* dns = a->FirstDnsServerAddress; dns && !stopped(stop, context); dns = dns->Next) {
            wchar_t address[128]; socket_address(&dns->Address, address, 128);
            sink(context, name, L"DNS服务器", address, state, indices, L"接口配置；不一定包含所有VPN/系统解析策略");
        }
    }
    free(list); return 1;
}
const wchar_t* local_tcp_state(DWORD state) {
    switch (state) {
    case MIB_TCP_STATE_CLOSED: return L"CLOSED";
    case MIB_TCP_STATE_LISTEN: return L"LISTEN";
    case MIB_TCP_STATE_SYN_SENT: return L"SYN_SENT";
    case MIB_TCP_STATE_SYN_RCVD: return L"SYN_RCVD";
    case MIB_TCP_STATE_ESTAB: return L"ESTABLISHED";
    case MIB_TCP_STATE_FIN_WAIT1: return L"FIN_WAIT1";
    case MIB_TCP_STATE_FIN_WAIT2: return L"FIN_WAIT2";
    case MIB_TCP_STATE_CLOSE_WAIT: return L"CLOSE_WAIT";
    case MIB_TCP_STATE_CLOSING: return L"CLOSING";
    case MIB_TCP_STATE_LAST_ACK: return L"LAST_ACK";
    case MIB_TCP_STATE_TIME_WAIT: return L"TIME_WAIT";
    case MIB_TCP_STATE_DELETE_TCB: return L"DELETE_TCB";
    default: return L"UNKNOWN";
    }
}
typedef struct { DWORD pid; int populated; wchar_t name[512]; } ProcessEntry;
static const wchar_t* process_name(DWORD pid, ProcessEntry* cache) {
    ProcessEntry* entry = &cache[pid % 257];
    if (entry->populated && entry->pid == pid) return entry->name;
    entry->populated = 1; entry->pid = pid;
    wcscpy_s(entry->name, 512, L"不可访问/进程已退出");
    if (!pid) { wcscpy_s(entry->name, 512, L"系统/无当前所有者"); return entry->name; }
    HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (process) {
        wchar_t path[2048]; DWORD count = 2048;
        if (QueryFullProcessImageNameW(process, 0, path, &count)) {
            const wchar_t* name = wcsrchr(path, L'\\');
            wcsncpy_s(entry->name, 512, name ? name + 1 : path, _TRUNCATE);
        }
        CloseHandle(process);
    }
    return entry->name;
}
static int collect_tcp_family(ULONG family, ProcessEntry* cache, LocalInfoSink sink, LocalInfoStop stop, void* context) {
    DWORD size = 0, error = GetExtendedTcpTable(NULL, &size, FALSE, family, TCP_TABLE_OWNER_PID_ALL, 0);
    void* table = NULL;
    for (int attempt = 0; attempt < 4 && error == ERROR_INSUFFICIENT_BUFFER && !stopped(stop, context); ++attempt) {
        free(table); table = NULL;
        if (!size || size > LOCAL_MAX_BUFFER) { error = ERROR_NOT_ENOUGH_MEMORY; break; }
        table = malloc(size);
        if (!table) { error = ERROR_NOT_ENOUGH_MEMORY; break; }
        error = GetExtendedTcpTable(table, &size, FALSE, family, TCP_TABLE_OWNER_PID_ALL, 0);
    }
    if (stopped(stop, context)) { free(table); return 1; }
    if (error != NO_ERROR || !table) { error_row(sink, context, family == AF_INET ? L"IPv4 TCP" : L"IPv6 TCP", error); free(table); return 0; }
    DWORD count = family == AF_INET ? ((MIB_TCPTABLE_OWNER_PID*)table)->dwNumEntries : ((MIB_TCP6TABLE_OWNER_PID*)table)->dwNumEntries;
    for (DWORD i = 0; i < count && !stopped(stop, context); ++i) {
        wchar_t local[128], remote[128], pidText[32]; DWORD pid, state;
        if (family == AF_INET) {
            MIB_TCPROW_OWNER_PID* row = &((MIB_TCPTABLE_OWNER_PID*)table)->table[i];
            struct in_addr a, b; a.s_addr = row->dwLocalAddr; b.s_addr = row->dwRemoteAddr;
            local_format_endpoint(AF_INET, &a, 0, ntohs((u_short)row->dwLocalPort), local, 128);
            local_format_endpoint(AF_INET, &b, 0, ntohs((u_short)row->dwRemotePort), remote, 128);
            pid = row->dwOwningPid; state = row->dwState;
        } else {
            MIB_TCP6ROW_OWNER_PID* row = &((MIB_TCP6TABLE_OWNER_PID*)table)->table[i];
            local_format_endpoint(AF_INET6, row->ucLocalAddr, row->dwLocalScopeId, ntohs((u_short)row->dwLocalPort), local, 128);
            local_format_endpoint(AF_INET6, row->ucRemoteAddr, row->dwRemoteScopeId, ntohs((u_short)row->dwRemotePort), remote, 128);
            pid = row->dwOwningPid; state = row->dwState;
        }
        if (state == MIB_TCP_STATE_LISTEN) wcscpy_s(remote, 128, L"—");
        swprintf_s(pidText, 32, L"%lu", pid);
        sink(context, local, remote, local_tcp_state(state), pidText, process_name(pid, cache), family == AF_INET ? L"TCP/IPv4" : L"TCP/IPv6");
    }
    free(table); return 1;
}
int local_info_collect(int connections, LocalInfoSink sink, LocalInfoStop stop, void* context) {
    if (!sink) return 0;
    if (!connections) return collect_adapters(sink, stop, context);
    ProcessEntry* cache = calloc(257, sizeof(*cache));
    if (!cache) { error_row(sink, context, L"TCP连接", ERROR_NOT_ENOUGH_MEMORY); return 0; }
    int v4 = collect_tcp_family(AF_INET, cache, sink, stop, context);
    int v6 = stopped(stop, context) ? 1 : collect_tcp_family(AF_INET6, cache, sink, stop, context);
    free(cache); return v4 && v6;
}
