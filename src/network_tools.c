#include "network_tools.h"
#include "network_modules.h" // 引入拆分后的模块定义
#include <wininet.h>
#include "target_parser.h"
#include "local_info.h"
#include <stdio.h>
#include <stdlib.h>
#include <process.h>
#include <string.h> 
#include <ws2tcpip.h> // for GetAddrInfoW

#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")
#pragma comment(lib, "wininet.lib")

// --- 全局变量 ---
static DWORD g_originalProxyEnable = 0;
static wchar_t g_originalProxyServer[256] = {0};
static int g_hasBackup = 0;
static volatile LONG g_stopSignal = 0; // 全局停止信号

// --- 任务控制信号 ---
void signal_stop_task() {
    InterlockedExchange(&g_stopSignal, 1);
}

void reset_stop_task() {
    InterlockedExchange(&g_stopSignal, 0);
}

int is_task_stopped() {
    return InterlockedCompareExchange(&g_stopSignal, 0, 0);
}

// --- 字符串转换辅助 ---
char* wide_to_ansi(const wchar_t* wstr) {
    if (!wstr) return NULL;
    int len = WideCharToMultiByte(CP_ACP, 0, wstr, -1, NULL, 0, NULL, NULL);
    char* str = (char*)malloc(len);
    if(str) WideCharToMultiByte(CP_ACP, 0, wstr, -1, str, len, NULL, NULL);
    return str;
}

// GBK 转 Unicode (主要用于模块内部调用)
void gbk_to_wide(const char* gbk, wchar_t* buf, int bufLen) {
    if (!gbk || !buf) return;
    MultiByteToWideChar(CP_ACP, 0, gbk, -1, buf, bufLen);
}

// --- 地址解析辅助 (支持 IPv4/IPv6/域名) ---
// 返回值: 0=失败, 4=IPv4, 6=IPv6
// 结果存入 addrOut (需分配足够的空间，如 sizeof(struct sockaddr_in6))
int resolve_host(const wchar_t* host, void* addrOut) {
    struct addrinfoW hints = {0};
    hints.ai_family = AF_UNSPEC; // 允许 v4 和 v6
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    
    struct addrinfoW* result = NULL;
    if (GetAddrInfoW(host, NULL, &hints, &result) != 0) return 0;

    int type = 0;
    // 策略：如果有 IPv4，优先使用 IPv4 (保持旧版兼容性)，否则使用 IPv6
    struct addrinfoW* ptr = result;
    struct addrinfoW* v6Res = NULL;

    while (ptr != NULL) {
        if (ptr->ai_family == AF_INET) {
            memcpy(addrOut, ptr->ai_addr, sizeof(struct sockaddr_in));
            type = 4;
            break; 
        } else if (ptr->ai_family == AF_INET6) {
            if (!v6Res) v6Res = ptr; // 记录第一个 v6 结果备用
        }
        ptr = ptr->ai_next;
    }

    // 如果没有找到 v4 但找到了 v6，则使用 v6
    if (type == 0 && v6Res) {
        memcpy(addrOut, v6Res->ai_addr, sizeof(struct sockaddr_in6));
        type = 6;
    }

    if (result) FreeAddrInfoW(result);
    return type;
}

// --- UI 消息辅助 ---
void post_result(HWND hwnd, const wchar_t* col1, const wchar_t* col2, const wchar_t* col3, const wchar_t* col4, const wchar_t* col5, const wchar_t* col6) {
    wchar_t buffer[3100];
    const wchar_t* cells[] = {col1, col2, col3, col4, col5, col6};
    size_t at = 0;
    for (int col = 0; col < 6; ++col) {
        const wchar_t* text = cells[col] ? cells[col] : L"";
        for (int i = 0; text[i] && i < 512; ++i)
            buffer[at++] = text[i] == L'|' || text[i] == L'\r' || text[i] == L'\n' ? L' ' : text[i];
        if (col < 5) buffer[at++] = L'|';
    }
    buffer[at] = 0;
    wchar_t* msg = _wcsdup(buffer);
    if (msg && !PostMessageW(hwnd, WM_USER_RESULT, 0, (LPARAM)msg)) free(msg);
}

void post_log(HWND hwnd, int progress, const wchar_t* text) {
    wchar_t* msg = _wcsdup(text);
    if (msg && !PostMessageW(hwnd, WM_USER_LOG, (WPARAM)progress, (LPARAM)msg)) free(msg);
}

void post_finish(HWND hwnd, const wchar_t* msg) {
    wchar_t* copy = _wcsdup(msg);
    if (copy && !PostMessageW(hwnd, WM_USER_FINISH, 0, (LPARAM)copy)) free(copy);
}

// --- 任务线程逻辑 ---

typedef union { struct sockaddr_in v4; struct sockaddr_in6 v6; } HostAddress;

typedef struct {
    HostAddress* addresses;
    int* types;
    ThreadParams* params;
    wchar_t** hosts;
    int* ports;
    int portCount;
    int total;
    int ping;
    volatile LONG next;
    LONG completed;
    CRITICAL_SECTION reportLock;
} Batch;

static unsigned int __stdcall batch_worker(void* arg) {
    Batch* b = arg;
    ThreadParams* p = b->params;
    while (!is_task_stopped()) {
        LONG job = InterlockedIncrement(&b->next) - 1;
        if (job >= b->total) break;
        int host = b->ping ? job : job / b->portCount;
        HostAddress addr = b->addresses[host];
        int type = b->types[host];
        wchar_t location[256] = L"", ip[64];
        if (type == 4 && p->showLocation) {
            char text[INET_ADDRSTRLEN];
            InetNtopA(AF_INET, &addr.v4.sin_addr, text, sizeof(text));
            ipv4_get_location(text, location, 256);
        } else if (type == 6) wcscpy_s(location, 256, L"IPv6地址");
        if (b->ping) {
            int received = 0, sent = 0, ttl = 0;
            long totalRtt = 0;
            for (int i = 0; type && i < p->retryCount && !is_task_stopped(); ++i) {
                long rtt = 0;
                ++sent;
                int ok = type == 4
                    ? ipv4_ping_host(addr.v4.sin_addr.s_addr, 1, p->timeoutMs, &rtt, &ttl)
                    : ipv6_ping_host(&addr.v6, 1, p->timeoutMs, &rtt, &ttl);
                if (ok) { ++received; totalRtt += rtt; }
            }
            if (!is_task_stopped()) {
                wchar_t rtt[32] = L"N/A", loss[32] = L"100", hop[32] = L"N/A";
                if (sent) swprintf_s(loss, 32, L"%.1f", 100.0 * (sent - received) / sent);
                if (received) {
                    swprintf_s(rtt, 32, L"%ld", totalRtt / received);
                    if (type == 4) swprintf_s(hop, 32, L"%d", ttl);
                }
                post_result(p->hwndNotify, b->hosts[host], !type ? L"无效地址" : received ? L"在线" : L"超时", rtt, loss, hop, location);
            }
        } else if (type) {
            int port = b->ports[job % b->portCount];
            int open = type == 4 ? ipv4_tcp_scan(addr.v4.sin_addr.s_addr, port, p->timeoutMs)
                                : ipv6_tcp_scan(&addr.v6, port, p->timeoutMs);
            if (open && !is_task_stopped()) {
                swprintf_s(ip, 64, L"%d", port);
                post_result(p->hwndNotify, b->hosts[host], ip, L"开放 (Open)", location, L"", L"");
            }
        } else if (job % b->portCount == 0) {
            post_result(p->hwndNotify, b->hosts[host], L"-", L"解析失败", L"", L"", L"");
        }
        EnterCriticalSection(&b->reportLock);
        ++b->completed;
        wchar_t progress[128];
        swprintf_s(progress, 128, L"%s：%ld/%d (%ld%%)", b->ping ? L"Ping" : L"扫描", b->completed, b->total, b->completed * 100 / b->total);
        int stride = b->total / 100;
        if (stride < 1) stride = 1;
        if (b->completed % stride == 0 || b->completed == b->total)
            post_log(p->hwndNotify, b->completed * 100 / b->total, progress);
        LeaveCriticalSection(&b->reportLock);
    }
    return 0;
}

static unsigned int run_batch(ThreadParams* p, int ping) {
    HWND hwnd = p->hwndNotify;
    Batch b = {0};
    int hostCount = 0;
    b.params = p;
    b.ping = ping;
    b.hosts = split_hosts(p->targetInput, &hostCount);
    if (!ping) b.ports = parse_ports(p->portsInput, &b.portCount);
    const wchar_t* finish = L"批量任务完成。";
    if (hostCount <= 0 || (!ping && b.portCount <= 0)) {
        finish = L"输入无效：目标最多4096项；端口范围必须为1-65535。";
        goto cleanup;
    }
    b.total = hostCount * (ping ? 1 : b.portCount);
    if (b.total > 1000000) { finish = L"任务过大：每次最多100万个检测项，请缩小范围。"; goto cleanup; }
    b.addresses = calloc(hostCount, sizeof(*b.addresses));
    b.types = calloc(hostCount, sizeof(*b.types));
    if (!b.addresses || !b.types) { finish = L"内存不足。"; goto cleanup; }
    post_log(hwnd, 0, L"正在解析目标（每个目标仅解析一次）…");
    for (int i = 0; i < hostCount && !is_task_stopped(); ++i)
        b.types[i] = resolve_host(b.hosts[i], &b.addresses[i]);
    if (p->showLocation) ipv4_init_qqwry();
    InitializeCriticalSection(&b.reportLock);
    HANDLE workers[32];
    int n = 0;
    int concurrency = p->concurrency;
    if (concurrency < 1) concurrency = 1;
    if (concurrency > 32) concurrency = 32;
    for (int i = 0; i < concurrency && i < b.total; ++i) {
        uintptr_t h = _beginthreadex(NULL, 0, batch_worker, &b, 0, NULL);
        if (h) workers[n++] = (HANDLE)h;
    }
    if (n) {
        WaitForMultipleObjects(n, workers, TRUE, INFINITE);
        for (int i = 0; i < n; ++i) CloseHandle(workers[i]);
    } else finish = L"无法创建工作线程。";
    DeleteCriticalSection(&b.reportLock);
    if (p->showLocation) ipv4_cleanup_qqwry();
cleanup:
    free(b.addresses);
    free(b.types);
    free_string_list(b.hosts, hostCount > 0 ? hostCount : 0);
    free(b.ports);
    free_thread_params(p);
    post_finish(hwnd, is_task_stopped() ? L"任务已由用户中止。" : finish);
    return 0;
}

unsigned int __stdcall thread_ping(void* arg) { return run_batch(arg, 1); }
unsigned int __stdcall thread_port_scan(void* arg) { return run_batch(arg, 0); }

unsigned int __stdcall thread_extract_ip(void* arg) {
    ThreadParams* p = (ThreadParams*)arg;
    HWND hwnd = p->hwndNotify;
    
    // 初始化 IP 库 (用于 IPv4 提取时的归属地)
    if (p->showLocation) ipv4_init_qqwry();

    post_log(hwnd, 0, L"正在分析文本 (IPv4 / IPv6 / 域名)...");
    
    // 1. 提取 IPv4
    ipv4_extract_search(p->targetInput, hwnd, p->showLocation);
    if (is_task_stopped()) goto cleanup;

    // 2. 提取 IPv6
    ipv6_extract_search(p->targetInput, hwnd);
    if (is_task_stopped()) goto cleanup;

    // 3. 提取 域名
    domain_extract_search(p->targetInput, hwnd);

cleanup:
    if (p->showLocation) ipv4_cleanup_qqwry();
    free_thread_params(p);
    
    if (is_task_stopped()) post_finish(hwnd, L"任务已由用户中止。");
    else post_finish(hwnd, L"提取任务完成。");
    return 0;
}

unsigned int __stdcall thread_single_scan(void* arg) {
    // 单个扫描复用端口扫描逻辑
    return thread_port_scan(arg); 
}

void free_thread_params(ThreadParams* params) {
    if (params) {
        if (params->targetInput) free(params->targetInput);
        if (params->portsInput) free(params->portsInput);
        free(params);
    }
}

// --- 代理设置相关 (保持原样) ---

HKEY open_internet_settings(REGSAM access) {
    HKEY hKey;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings", 0, access, &hKey) == ERROR_SUCCESS) {
        return hKey;
    }
    return NULL;
}

void refresh_internet_settings() {
    HMODULE hWininet = LoadLibraryW(L"wininet.dll");
    if (hWininet) {
        typedef BOOL (WINAPI *ISO)(HINTERNET, DWORD, LPVOID, DWORD);
        ISO pInternetSetOption = (ISO)GetProcAddress(hWininet, "InternetSetOptionW");
        if (pInternetSetOption) {
            pInternetSetOption(NULL, 39, NULL, 0); 
            pInternetSetOption(NULL, 37, NULL, 0); 
        }
        FreeLibrary(hWininet);
    }
}

void proxy_init_backup() {
    if (g_hasBackup) return;
    HKEY hKey = open_internet_settings(KEY_READ);
    if (hKey) {
        DWORD size = sizeof(DWORD);
        RegQueryValueExW(hKey, L"ProxyEnable", NULL, NULL, (LPBYTE)&g_originalProxyEnable, &size);
        size = sizeof(g_originalProxyServer);
        RegQueryValueExW(hKey, L"ProxyServer", NULL, NULL, (LPBYTE)g_originalProxyServer, &size);
        g_hasBackup = 1;
        RegCloseKey(hKey);
    }
}

int proxy_set_system(const wchar_t* ip, int port) {
    proxy_init_backup();
    HKEY hKey = open_internet_settings(KEY_WRITE);
    if (!hKey) return 0;

    DWORD enable = 1;
    wchar_t server[128];
    swprintf_s(server, 128, L"%s:%d", ip, port);

    RegSetValueExW(hKey, L"ProxyEnable", 0, REG_DWORD, (BYTE*)&enable, sizeof(enable));
    RegSetValueExW(hKey, L"ProxyServer", 0, REG_SZ, (BYTE*)server, (wcslen(server) + 1) * sizeof(wchar_t));
    
    RegCloseKey(hKey);
    refresh_internet_settings();
    return 1;
}

int proxy_unset_system() {
    if (!g_hasBackup) return 1;
    HKEY hKey = open_internet_settings(KEY_WRITE);
    if (!hKey) return 0;

    RegSetValueExW(hKey, L"ProxyEnable", 0, REG_DWORD, (BYTE*)&g_originalProxyEnable, sizeof(DWORD));
    RegSetValueExW(hKey, L"ProxyServer", 0, REG_SZ, (BYTE*)g_originalProxyServer, (wcslen(g_originalProxyServer) + 1) * sizeof(wchar_t));

    RegCloseKey(hKey);
    refresh_internet_settings();
    g_hasBackup = 0;
    return 1;
}


static void local_result(void* context, const wchar_t* a, const wchar_t* b, const wchar_t* c,
                         const wchar_t* d, const wchar_t* e, const wchar_t* f) {
    ThreadParams* p = context;
    if (!is_task_stopped()) post_result(p->hwndNotify, a, b, c, d, e, f);
}
static int local_stopped(void* context) { (void)context; return is_task_stopped(); }
unsigned int __stdcall thread_local_info(void* arg) {
    ThreadParams* p = arg;
    HWND hwnd = p->hwndNotify;
    post_log(hwnd, 0, L"正在读取本机网络信息（只读，不发起网络检测）…");
    int ok = local_info_collect(p->task == TASK_LOCAL_TCP, local_result, local_stopped, p);
    free_thread_params(p);
    post_finish(hwnd, is_task_stopped() ? L"本机信息读取已中止。" : ok ? L"本机网络快照完成；再次点击按钮可刷新。" : L"本机信息读取部分失败，请查看错误行。");
    return 0;
}
