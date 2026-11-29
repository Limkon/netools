#include "history.h"
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#define HISTORY_MAX_BYTES (64u * 1024u * 1024u)
#define HISTORY_DESCRIPTION_LIMIT (4u * 1024u * 1024u)

void history_free(History* h) {
    if (!h) return;
    free(h->description);
    for (unsigned i = 0; i < HISTORY_COLUMNS; ++i) free(h->headers[i]);
    if (h->cells) for (size_t i = 0; i < (size_t)h->count * HISTORY_COLUMNS; ++i) free(h->cells[i]);
    free(h->cells);
    memset(h, 0, sizeof(*h));
}
static int write_number(FILE* f, uint32_t n) {
    unsigned char b[4] = {(unsigned char)n, (unsigned char)(n >> 8), (unsigned char)(n >> 16), (unsigned char)(n >> 24)};
    return fwrite(b, 1, 4, f) == 4;
}
static int read_number(FILE* f, uint32_t* n, uint32_t* remaining) {
    unsigned char b[4];
    if (*remaining < 4 || fread(b, 1, 4, f) != 4) return 0;
    *remaining -= 4;
    *n = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    return 1;
}
static int write_text(FILE* f, const wchar_t* text, size_t limit, size_t* used) {
    if (!text) text = L"";
    size_t n = wcslen(text);
    if (n > limit || n * 4 + 4 > HISTORY_MAX_BYTES - *used) return 0;
    *used += n * 4 + 4;
    if (!write_number(f, (uint32_t)n)) return 0;
    for (size_t i = 0; i < n; ++i) if ((uint32_t)text[i] > 0xffff || !write_number(f, (uint32_t)text[i])) return 0;
    return 1;
}
static int read_text(FILE* f, wchar_t** text, uint32_t limit, uint32_t* remaining) {
    uint32_t n;
    if (!read_number(f, &n, remaining) || n > limit || n > *remaining / 4) return 0;
    wchar_t* s = calloc((size_t)n + 1, sizeof(wchar_t));
    if (!s) return 0;
    *text = s;
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t c;
        if (!read_number(f, &c, remaining) || !c || c > 0xffff) return 0;
        s[i] = (wchar_t)c;
    }
    return 1;
}
int history_write(FILE* f, const History* h) {
    if (!f || !h || !h->columns || h->columns > HISTORY_COLUMNS || h->count > HISTORY_MAX_ROWS || (h->count && !h->cells)) return 0;
    size_t used = 24;
    if (fwrite("NTH2", 1, 4, f) != 4 || !write_number(f, h->task) || !write_number(f, h->complete) ||
        !write_number(f, h->columns) || !write_number(f, h->count) || !write_number(f, 0)) return 0;
    if (!write_text(f, h->description, HISTORY_DESCRIPTION_LIMIT, &used)) return 0;
    for (unsigned i = 0; i < HISTORY_COLUMNS; ++i) if (!write_text(f, h->headers[i], HISTORY_CELL_LIMIT, &used)) return 0;
    for (size_t i = 0; i < (size_t)h->count * HISTORY_COLUMNS; ++i)
        if (!write_text(f, h->cells[i], HISTORY_CELL_LIMIT, &used)) return 0;
    return !ferror(f);
}
int history_read(FILE* f, History* out) {
    History h = {0};
    char magic[4]; uint32_t remaining = HISTORY_MAX_BYTES, reserved;
    if (!f || fread(magic, 1, 4, f) != 4 || memcmp(magic, "NTH2", 4)) return 0;
    remaining -= 4;
    if (!read_number(f, &h.task, &remaining) || !read_number(f, &h.complete, &remaining) ||
        !read_number(f, &h.columns, &remaining) || !read_number(f, &h.count, &remaining) ||
        !read_number(f, &reserved, &remaining) || reserved || h.complete > 1 || h.task < 1 || h.task > 11 ||
        !h.columns || h.columns > HISTORY_COLUMNS || h.count > HISTORY_MAX_ROWS) return 0;
    h.cells = calloc((size_t)h.count * HISTORY_COLUMNS + 1, sizeof(*h.cells));
    if (!h.cells || !read_text(f, &h.description, HISTORY_DESCRIPTION_LIMIT, &remaining)) goto error;
    for (unsigned i = 0; i < HISTORY_COLUMNS; ++i) if (!read_text(f, &h.headers[i], HISTORY_CELL_LIMIT, &remaining)) goto error;
    for (size_t i = 0; i < (size_t)h.count * HISTORY_COLUMNS; ++i)
        if (!read_text(f, &h.cells[i], HISTORY_CELL_LIMIT, &remaining)) goto error;
    if (fgetc(f) != EOF || ferror(f)) goto error;
    *out = h;
    return 1;
error:
    history_free(&h);
    return 0;
}
/* Sort complete rows, not UI order; duplicate rows are treated as a multiset. */
static int compare_rows(const void* aa, const void* bb) {
    const wchar_t* const* a = *(const wchar_t* const* const*)aa;
    const wchar_t* const* b = *(const wchar_t* const* const*)bb;
    for (unsigned i = 0; i < HISTORY_COLUMNS; ++i) {
        int c = wcscmp(a[i] ? a[i] : L"", b[i] ? b[i] : L"");
        if (c) return c;
    }
    return 0;
}
static int key_compare(const wchar_t* const* a, const wchar_t* const* b, unsigned keys) {
    for (unsigned i = 0; i < keys; ++i) {
        int c = wcscmp(a[i] ? a[i] : L"", b[i] ? b[i] : L"");
        if (c) return c;
    }
    return 0;
}
int history_compare(const History* a, const History* b, unsigned keys, HistoryDifference callback, void* context) {
    if (!a || !b || a->task != b->task || a->columns != b->columns || !keys || keys > HISTORY_COLUMNS || !callback) return 0;
    const wchar_t*** left = malloc(((size_t)a->count + 1) * sizeof(*left));
    const wchar_t*** right = malloc(((size_t)b->count + 1) * sizeof(*right));
    if (!left || !right) { free(left); free(right); return 0; }
    for (unsigned i = 0; i < a->count; ++i) left[i] = (const wchar_t**)(a->cells + (size_t)i * HISTORY_COLUMNS);
    for (unsigned i = 0; i < b->count; ++i) right[i] = (const wchar_t**)(b->cells + (size_t)i * HISTORY_COLUMNS);
    qsort(left, a->count, sizeof(*left), compare_rows);
    qsort(right, b->count, sizeof(*right), compare_rows);
    unsigned i = 0, j = 0;
    while (i < a->count || j < b->count) {
        int c = i == a->count ? 1 : j == b->count ? -1 : key_compare(left[i], right[j], keys);
        if (c < 0) callback(context, L"移除", left[i++], NULL);
        else if (c > 0) callback(context, L"新增", NULL, right[j++]);
        else {
            /* DNS TTL changes alone are not answer changes. */
            unsigned compared = keys == 4 ? 4 : HISTORY_COLUMNS;
            if (key_compare(left[i], right[j], compared)) callback(context, L"变化", left[i], right[j]);
            ++i; ++j;
        }
    }
    free(left); free(right);
    return 1;
}
