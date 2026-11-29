#include "history.h"
#include "monitor_stats.h"
#include <stdlib.h>
#include <string.h>
#include <math.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static unsigned added, removed, changed;
static void difference(void* context, const wchar_t* kind, const wchar_t* const* before, const wchar_t* const* after) {
    (void)context;
    if (!wcscmp(kind, L"新增")) { ++added; CHECK(!before && after); }
    if (!wcscmp(kind, L"移除")) { ++removed; CHECK(before && !after); }
    if (!wcscmp(kind, L"变化")) { ++changed; CHECK(before && after); }
}
static void test_stats(void) {
    MonitorWindow w = {0}; MonitorStats s = monitor_stats(&w);
    CHECK(!s.sent && !s.received && !s.loss);
    monitor_add(&w, 10); monitor_add(&w, 20); monitor_add(&w, -1); monitor_add(&w, 40);
    s = monitor_stats(&w);
    CHECK(s.sent == 4 && s.received == 3 && s.minimum == 10 && s.maximum == 40);
    CHECK(s.loss == 25 && s.jitter == 10 && fabs(s.average - 70.0 / 3) < 0.001);
    for (unsigned i = 0; i < MONITOR_WINDOW; ++i) monitor_add(&w, 0);
    s = monitor_stats(&w);
    CHECK(s.sent == 120 && s.received == 120 && !s.minimum && !s.maximum && !s.loss && !s.jitter);
    for (unsigned i = 0; i < MONITOR_WINDOW; ++i) monitor_add(&w, -1);
    s = monitor_stats(&w); CHECK(!s.received && s.loss == 100);
}
static void test_history(void) {
    wchar_t* cells[] = {L"设备.example", L"在线", L"10", L"0", L"64", L"中文,\"|值\n"};
    History original = {0}, read = {0};
    original.task = 1; original.complete = 1; original.columns = 6; original.count = 1;
    original.description = L"任务配置\n超时1000"; original.cells = cells;
    for (unsigned i = 0; i < 6; ++i) original.headers[i] = L"字段";
    FILE* file = tmpfile(); CHECK(file);
    CHECK(history_write(file, &original)); rewind(file);
    CHECK(history_read(file, &read));
    CHECK(read.task == 1 && read.complete && read.columns == 6 && read.count == 1);
    CHECK(!wcscmp(read.description, original.description));
    for (unsigned i = 0; i < 6; ++i) CHECK(!wcscmp(read.cells[i], cells[i]));
    CHECK(history_compare(&original, &read, 1, difference, NULL));
    CHECK(!added && !removed && !changed);
    read.cells[2][0] = L'2';
    CHECK(history_compare(&original, &read, 1, difference, NULL)); CHECK(changed == 1);
    read.cells[0][0] = L'X';
    CHECK(history_compare(&original, &read, 1, difference, NULL)); CHECK(added == 1 && removed == 1);
    history_free(&read); fclose(file);
    file = tmpfile(); CHECK(file); fputs("bad", file); rewind(file);
    CHECK(!history_read(file, &read)); fclose(file);
    /* Every truncated prefix must be rejected without leaking allocations. */
    file = tmpfile(); CHECK(file); CHECK(history_write(file, &original));
    long size = ftell(file); CHECK(size > 24); rewind(file);
    unsigned char* bytes = malloc((size_t)size); CHECK(bytes && fread(bytes, 1, (size_t)size, file) == (size_t)size); fclose(file);
    for (long n = 0; n < size; ++n) {
        FILE* partial = tmpfile(); CHECK(partial);
        CHECK(fwrite(bytes, 1, (size_t)n, partial) == (size_t)n); rewind(partial);
        CHECK(!history_read(partial, &read)); history_free(&read); fclose(partial);
    }
    /* Reject excessive row counts, unknown versions and trailing garbage. */
    bytes[16] = 255; bytes[17] = 255; bytes[18] = 255; bytes[19] = 127;
    file = tmpfile(); CHECK(file); fwrite(bytes, 1, (size_t)size, file); rewind(file);
    CHECK(!history_read(file, &read)); fclose(file); free(bytes);
    file = tmpfile(); CHECK(file); CHECK(history_write(file, &original)); fputc(1, file); rewind(file);
    CHECK(!history_read(file, &read)); fclose(file);
    History empty = original; empty.count = 0; empty.cells = NULL;
    file = tmpfile(); CHECK(file); CHECK(history_write(file, &empty)); rewind(file);
    CHECK(history_read(file, &read)); CHECK(read.count == 0); history_free(&read); fclose(file);
}
static void test_unordered_history(void) {
    wchar_t* a[] = {L"b",L"80",L"Open",L"",L"",L"", L"a",L"443",L"Open",L"",L"",L""};
    wchar_t* b[] = {L"a",L"443",L"Open",L"",L"",L"", L"b",L"80",L"Open",L"",L"",L""};
    History x = {0}, y = {0}; x.task = y.task = 2; x.columns = y.columns = 3;
    x.count = y.count = 2; x.cells = a; y.cells = b;
    added = removed = changed = 0;
    CHECK(history_compare(&x, &y, 2, difference, NULL)); CHECK(!added && !removed && !changed);
    b[1] = L"444";
    CHECK(history_compare(&x, &y, 2, difference, NULL)); CHECK(added == 1 && removed == 1);
    y.task = 1; CHECK(!history_compare(&x, &y, 2, difference, NULL));
}
static void test_dns_compare(void) {
    wchar_t* a[] = {L"example.com",L"A",L"1.2.3.4",L"系统DNS",L"123",L"example.com"};
    wchar_t* b[] = {L"example.com",L"A",L"1.2.3.4",L"系统DNS",L"122",L"example.com"};
    History x = {0}, y = {0}; x.task = y.task = 4; x.columns = y.columns = 6; x.count = y.count = 1; x.cells = a; y.cells = b;
    added = removed = changed = 0;
    CHECK(history_compare(&x, &y, 4, difference, NULL)); CHECK(!added && !removed && !changed);
    b[2] = L"1.2.3.5";
    CHECK(history_compare(&x, &y, 4, difference, NULL)); CHECK(added == 1 && removed == 1);
}
int main(void) { test_stats(); test_history(); test_unordered_history(); test_dns_compare(); puts("inspection tests passed"); return 0; }
