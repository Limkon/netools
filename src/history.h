#ifndef NETOOLS_HISTORY_H
#define NETOOLS_HISTORY_H
#include <stdio.h>
#include <stdint.h>
#include <wchar.h>
#define HISTORY_COLUMNS 6
#define HISTORY_MAX_ROWS 100000
#define HISTORY_CELL_LIMIT 512
/* Versioned snapshots, independent of locale and sizeof(wchar_t). Files are plaintext-equivalent and may contain sensitive user input. */
typedef struct {
    uint32_t task, complete, columns, count;
    wchar_t* description;
    wchar_t* headers[HISTORY_COLUMNS];
    wchar_t** cells;
} History;
void history_free(History* h);
int history_write(FILE* file, const History* h);
int history_read(FILE* file, History* h);
typedef void (*HistoryDifference)(void* context, const wchar_t* kind, const wchar_t* const* before, const wchar_t* const* after);
/* keyColumns: 1 for Ping; 2 for ports; 4 for DNS (including value and resolver). */
int history_compare(const History* before, const History* after, unsigned keyColumns, HistoryDifference callback, void* context);
#endif
