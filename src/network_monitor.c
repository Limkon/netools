#include "network_tools.h"
#include "network_modules.h"
#include "monitor_stats.h"
#include <stdio.h>

unsigned int __stdcall thread_monitor(void* arg) {
    ThreadParams* p = arg;
    HWND hwnd = p->hwndNotify;
    union { struct sockaddr_in v4; struct sockaddr_in6 v6; } address;
    int type = resolve_host(p->targetInput, &address);
    if (!type) { post_finish(hwnd, L"持续 Ping：目标解析失败。"); free_thread_params(p); return 0; }
    MonitorWindow window = {0};
    while (!is_task_stopped()) {
        ULONGLONG started = GetTickCount64();
        long rtt = 0; int ttl = 0;
        int ok = type == 4 ? ipv4_ping_host(address.v4.sin_addr.s_addr, 1, p->timeoutMs, &rtt, &ttl)
                           : ipv6_ping_host(&address.v6, 1, p->timeoutMs, &rtt, &ttl);
        if (is_task_stopped()) break;
        monitor_add(&window, ok ? rtt : -1);
        MonitorStats stats = monitor_stats(&window);
        SYSTEMTIME now; GetLocalTime(&now);
        wchar_t time[32], delay[32], ranges[80], loss[32], jitter[32], status[256];
        swprintf_s(time, 32, L"%02u:%02u:%02u", now.wHour, now.wMinute, now.wSecond);
        if (ok) swprintf_s(delay, 32, L"%ld", rtt); else wcscpy_s(delay, 32, L"超时/失败");
        if (stats.received) swprintf_s(ranges, 80, L"%ld / %.1f / %ld", stats.minimum, stats.average, stats.maximum);
        else wcscpy_s(ranges, 80, L"N/A");
        swprintf_s(loss, 32, L"%.1f%%", stats.loss);
        swprintf_s(jitter, 32, L"%.1f", stats.jitter);
        post_result(hwnd, p->targetInput, time, delay, ranges, loss, jitter);
        swprintf_s(status, 256, L"持续 Ping：最近 %u 次，成功 %u 次，丢包 %.1f%%；最小/平均/最大 %s ms；抖动 %s ms", stats.sent, stats.received, stats.loss, ranges, jitter);
        post_log(hwnd, 0, status);
        /* Interval is measured between request starts, not an additional timeout. */
        while (!is_task_stopped() && GetTickCount64() - started < (ULONGLONG)p->intervalMs) Sleep(50);
    }
    free_thread_params(p);
    post_finish(hwnd, L"持续 Ping 已停止；统计窗口120次，列表保留最近300次。日志可含超时或本机ICMP错误。");
    return 0;
}
