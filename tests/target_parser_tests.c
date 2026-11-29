#include "target_parser.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static void hosts(const wchar_t* input, int expected) {
    int n;
    wchar_t** list = split_hosts(input, &n);
    CHECK(n == expected);
    if (n > 0) CHECK(list != NULL);
    free_string_list(list, n > 0 ? n : 0);
}
static void ports(const wchar_t* input, int expected) {
    int n;
    int* list = parse_ports(input, &n);
    CHECK(n == expected);
    free(list);
}
int main(void) {
    hosts(L"", 0);
    hosts(NULL, -1);
    hosts(L"\xfeff EXAMPLE.com, example.COM;::1\n127.0.0.1", 3);
    hosts(L"192.168.1.0/24", 254);
    hosts(L"10.0.0.1/32", 1);
    hosts(L"10.0.0.0/31", 2);
    hosts(L"10.0.0.1-10.0.0.3,10.0.0.2", 3);
    hosts(L"255.255.255.254-255.255.255.255", 2);
    hosts(L"10.0.0.3-10.0.0.1", -1);
    hosts(L"10.0.0.0/0", -1);
    hosts(L"10.0.0.0/33", -1);
    hosts(L"10.0.0.0/24junk", -1);
    hosts(L"256.0.0.0/24", -1);
    hosts(L"10.0.0.0-10.0.16.0", -1);
    hosts(L"my-host.example.com", 1);
    hosts(L"3com-router.example.com", 1);
    hosts(L"10.0.0.0/20", 4094);
    ports(L"80,443,80, 100-102", 5);
    ports(L"1-65535,1-65535", 65535);
    ports(L"0", -1);
    ports(L"65536", -1);
    ports(L"80junk", -1);
    ports(L"3-1", -1);
    ports(L"1-99999999999999999999999", -1);
    ports(L"-1", -1);
    ports(L"", 0);
    puts("target parser tests passed");
    return 0;
}
