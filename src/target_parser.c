#include "target_parser.h"
#include <stdlib.h>
#include <stdint.h>
#include <wctype.h>

static wchar_t* duplicate(const wchar_t* s) {
    size_t n = (wcslen(s) + 1) * sizeof(wchar_t);
    wchar_t* p = malloc(n);
    if (p) wmemcpy(p, s, n / sizeof(wchar_t));
    return p;
}

void free_string_list(wchar_t** list, int count) {
    for (int i = 0; i < count; ++i) free(list[i]);
    free(list);
}

static int ipv4(const wchar_t* s, uint32_t* value) {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
        unsigned n = 0, digits = 0;
        while (*s >= L'0' && *s <= L'9') {
            n = n * 10 + (unsigned)(*s++ - L'0');
            if (++digits > 3 || n > 255) return 0;
        }
        if (!digits) return 0;
        v = (v << 8) | n;
        if (i < 3 && *s++ != L'.') return 0;
    }
    if (*s) return 0;
    *value = v;
    return 1;
}

static int add(wchar_t** list, int* n, const wchar_t* s) {
    if (*n == MAX_TARGETS) return 0;
    list[*n] = duplicate(s);
    if (!list[*n]) return 0;
    ++*n;
    return 1;
}

static int compare(const void* a, const void* b) {
    return wcscmp(*(wchar_t* const*)a, *(wchar_t* const*)b);
}

wchar_t** split_hosts(const wchar_t* input, int* count) {
    int n = 0;
    *count = 0;
    wchar_t** list = calloc(MAX_TARGETS, sizeof(*list));
    wchar_t* copy = input ? duplicate(input) : NULL;
    if (!list || !copy) goto error;
    wchar_t* s = copy;
    while (*s) {
        while (*s && (iswspace(*s) || *s == L',' || *s == L';' || *s == 0xfeff)) ++s;
        if (!*s) break;
        wchar_t* token = s;
        while (*s && !iswspace(*s) && *s != L',' && *s != L';') ++s;
        if (*s) *s++ = 0;
        if (wcslen(token) > 512) goto error;
        wchar_t* slash = wcschr(token, L'/');
        wchar_t* dash = wcschr(token, L'-');
        uint32_t first, last;
        int range = 0;
        if (slash) {
            *slash++ = 0;
            wchar_t* end;
            long bits = wcstol(slash, &end, 10);
            if (!*slash || *end || bits < 0 || bits > 32 || !ipv4(token, &first)) goto error;
            uint32_t mask = bits == 0 ? 0 : UINT32_MAX << (32 - bits);
            first &= mask;
            last = first | ~mask;
            /* /31 and /32 retain all addresses; other subnets omit network/broadcast. */
            if (bits < 31) { ++first; --last; }
            range = 1;
        } else if (dash) {
            *dash = 0;
            if (ipv4(token, &first) && ipv4(dash + 1, &last)) range = 1;
            *dash = L'-';
            /* Hyphenated DNS names are ordinary targets. Numeric-looking ranges must be valid. */
            if (!range && wcsspn(token, L"0123456789.-") == wcslen(token)) goto error;
        }
        if (range) {
            if (last < first || (uint64_t)last - first + 1 > (unsigned)(MAX_TARGETS - n)) goto error;
            for (uint64_t v = first; v <= last; ++v) {
                wchar_t address[16];
                swprintf(address, 16, L"%u.%u.%u.%u", (unsigned)(v >> 24), (unsigned)((v >> 16) & 255), (unsigned)((v >> 8) & 255), (unsigned)(v & 255));
                if (!add(list, &n, address)) goto error;
            }
        } else {
            for (wchar_t* p = token; *p; ++p) *p = towlower(*p);
            if (!add(list, &n, token)) goto error;
        }
    }
    free(copy);
    qsort(list, n, sizeof(*list), compare);
    int unique = 0;
    for (int i = 0; i < n; ++i) {
        if (unique && !wcscmp(list[unique - 1], list[i])) free(list[i]);
        else list[unique++] = list[i];
    }
    *count = unique;
    return list;
error:
    free(copy);
    free_string_list(list, n);
    *count = -1;
    return NULL;
}

int* parse_ports(const wchar_t* input, int* count) {
    unsigned char seen[65536] = {0};
    int* ports = malloc(65535 * sizeof(int));
    int n = 0;
    *count = -1;
    if (!input || !ports) { free(ports); return NULL; }
    const wchar_t* s = input;
    while (*s) {
        while (iswspace(*s) || *s == L',') ++s;
        if (!*s) break;
        if (*s < L'0' || *s > L'9') goto error;
        wchar_t* end;
        long first = wcstol(s, &end, 10), last = first;
        s = end;
        while (iswspace(*s)) ++s;
        if (*s == L'-') {
            ++s;
            while (iswspace(*s)) ++s;
            if (*s < L'0' || *s > L'9') goto error;
            last = wcstol(s, &end, 10);
            s = end;
        }
        if (first < 1 || last > 65535 || last < first) goto error;
        for (long p = first; p <= last; ++p) if (!seen[p]) { seen[p] = 1; ports[n++] = (int)p; }
        while (iswspace(*s)) ++s;
        if (*s && *s != L',') goto error;
    }
    *count = n;
    return ports;
error:
    free(ports);
    return NULL;
}
