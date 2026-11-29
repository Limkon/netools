#ifndef LOCAL_INFO_H
#define LOCAL_INFO_H
#include <winsock2.h>
#include <windows.h>
typedef void (*LocalInfoSink)(void* context, const wchar_t* a, const wchar_t* b, const wchar_t* c,
                              const wchar_t* d, const wchar_t* e, const wchar_t* f);
typedef int (*LocalInfoStop)(void* context);
/* Read-only point-in-time snapshots. Neither collection starts connections nor changes network settings. */
int local_info_collect(int connections, LocalInfoSink sink, LocalInfoStop stop, void* context);
const wchar_t* local_tcp_state(DWORD state);
int local_format_endpoint(int family, const void* address, DWORD scope, unsigned short port, wchar_t* out, size_t count);
#endif
