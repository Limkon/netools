#ifndef TARGET_PARSER_H
#define TARGET_PARSER_H
#include <wchar.h>
#define MAX_TARGETS 4096
/* Strict, all-or-nothing parsing. Caller frees via free_string_list. */
wchar_t** split_hosts(const wchar_t* input, int* count);
void free_string_list(wchar_t** list, int count);
int* parse_ports(const wchar_t* input, int* count);
#endif
