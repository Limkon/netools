#include "monitor_stats.h"
#include <stdlib.h>
void monitor_add(MonitorWindow* w, long rtt) {
    w->samples[w->next] = rtt;
    w->next = (w->next + 1) % MONITOR_WINDOW;
    if (w->count < MONITOR_WINDOW) ++w->count;
}
MonitorStats monitor_stats(const MonitorWindow* w) {
    MonitorStats s = {0};
    long previous = -1;
    unsigned pairs = 0;
    unsigned start = w->count == MONITOR_WINDOW ? w->next : 0;
    s.sent = w->count;
    for (unsigned i = 0; i < w->count; ++i) {
        long rtt = w->samples[(start + i) % MONITOR_WINDOW];
        if (rtt >= 0) {
            if (!s.received || rtt < s.minimum) s.minimum = rtt;
            if (!s.received || rtt > s.maximum) s.maximum = rtt;
            s.average += rtt;
            ++s.received;
            if (previous >= 0) { s.jitter += labs(rtt - previous); ++pairs; }
        }
        /* Do not calculate jitter across a lost reply. */
        previous = rtt;
    }
    if (s.received) s.average /= s.received;
    if (pairs) s.jitter /= pairs;
    if (s.sent) s.loss = 100.0 * (s.sent - s.received) / s.sent;
    return s;
}
