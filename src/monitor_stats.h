#ifndef MONITOR_STATS_H
#define MONITOR_STATS_H
#define MONITOR_WINDOW 120
/* Negative samples mean no successful reply. All statistics use the same rolling window. */
typedef struct { long samples[MONITOR_WINDOW]; unsigned count, next; } MonitorWindow;
typedef struct { unsigned sent, received; double average, loss, jitter; long minimum, maximum; } MonitorStats;
void monitor_add(MonitorWindow* window, long rtt);
MonitorStats monitor_stats(const MonitorWindow* window);
#endif
