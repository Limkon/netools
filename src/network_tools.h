#ifndef NETWORK_TOOLS_H
#define NETWORK_TOOLS_H

#include <winsock2.h>
#include <windows.h>
#include <tchar.h>

// 消息定义
#define WM_USER_LOG     (WM_USER + 100) 
#define WM_USER_RESULT  (WM_USER + 101) 
#define WM_USER_FINISH  (WM_USER + 102) 

typedef enum {
    TASK_PING = 1,
    TASK_SCAN,
    TASK_SINGLE_SCAN,
    TASK_DNS,
    TASK_TRACE,
    TASK_HTTP,
    TASK_EXTRACT,
    TASK_MONITOR,
    TASK_CERT,
    TASK_LOCAL_ADAPTERS,
    TASK_LOCAL_TCP
} TaskType;

typedef struct {
    HWND hwndNotify;
    wchar_t* targetInput;  
    wchar_t* portsInput;   
    TaskType task;
    wchar_t dnsServer[64];
    unsigned short dnsType; /* 0 = common record types */
    int intervalMs;
    int alertDays;
    int concurrency;
    int retryCount;
    int timeoutMs;
    int showLocation; 
} ThreadParams;

unsigned int __stdcall thread_local_info(void* arg);

unsigned int __stdcall thread_monitor(void* arg);

// 任务控制
int is_task_stopped(void);
void signal_stop_task(); 
void reset_stop_task();  

// 代理管理
int proxy_set_system(const wchar_t* ip, int port);
int proxy_unset_system();
void proxy_init_backup(); 

// 线程入口
unsigned int __stdcall thread_ping(void* arg);
unsigned int __stdcall thread_port_scan(void* arg);
unsigned int __stdcall thread_single_scan(void* arg);
unsigned int __stdcall thread_extract_ip(void* arg);

void free_thread_params(ThreadParams* params);

unsigned int __stdcall thread_diagnostics(void* arg);
int resolve_host(const wchar_t* host, void* addrOut);
void post_log(HWND hwnd, int progress, const wchar_t* text);
void post_finish(HWND hwnd, const wchar_t* msg);

// UI 辅助
void post_result(HWND hwnd, const wchar_t* col1, const wchar_t* col2, const wchar_t* col3, const wchar_t* col4, const wchar_t* col5, const wchar_t* col6);

#endif // NETWORK_TOOLS_H
