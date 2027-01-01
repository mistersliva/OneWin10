// The sockets of ws2_32.dll, as far as the tests use them.
#pragma once
#include "test.h"

typedef __UINTPTR_TYPE__ SOCKET;
typedef struct { u16 family, port; u32 ip; u8 zero[8]; } Address;
typedef struct { u16 family, port; u32 flow; u8 ip[16]; u32 scope; } Address6;
typedef struct { u32 count; SOCKET s[64]; } Set;
typedef struct { i32 seconds, us; } Time;
IMPORT int WSAStartup(u16, void*);
IMPORT int WSAGetLastError(void);
IMPORT SOCKET socket(int, int, int);
IMPORT int bind(SOCKET, const void*, int);
IMPORT int listen(SOCKET, int);
IMPORT SOCKET accept(SOCKET, void*, int*);
IMPORT int connect(SOCKET, const void*, int);
IMPORT int getsockname(SOCKET, void*, int*);
IMPORT int sendto(SOCKET, const char*, int, int, const void*, int);
IMPORT int recvfrom(SOCKET, char*, int, int, void*, int*);
IMPORT int setsockopt(SOCKET, int, int, const char*, int);
IMPORT int select(int, Set*, Set*, Set*, const Time*);
IMPORT int closesocket(SOCKET);
IMPORT int WSAIoctl(SOCKET, u32, void*, u32, void*, u32, u32*, void*, void*);

enum { STREAM = 1, DATAGRAM = 2, V4 = 2, V6 = 23 };
#define IP(a, b, c, d) ((u32)(a) | (u32)(b) << 8 | (u32)(c) << 16 | (u32)(d) << 24)
static u16 swap(u16 v) { return (u16)(v << 8 | v >> 8); }

static Address name_of(SOCKET s) {
    Address a = {0};
    int n = sizeof a;
    getsockname(s, &a, &n);
    return a;
}
static int readable(SOCKET s, int ms) {
    Set r = {1, {s}};
    Time t = {0, ms * 1000};
    return select(0, &r, 0, 0, &t) == 1;
}
