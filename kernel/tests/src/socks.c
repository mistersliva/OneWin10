// Every kind of request to the socket driver that holds an address or a handle, and to the table of the network
// (src/nt/afd.cpp, src/nt/nsi.cpp). Built for ARM64 and, as arm32/socks32.c, for ARM32: both have to say the same.
// Nothing leaves the device.
// link: kernelbase.dll ws2_32.dll iphlpapi.dll
#include "sockets.h"

typedef __UINTPTR_TYPE__ Word;
typedef struct { Word internal, high; u32 offset, offset_high; HANDLE event; } Overlapped;
typedef struct { u32 length; char* data; } Buffer;
typedef struct { void* name; int name_length; Buffer* buffers; u32 count; Buffer control; u32 flags; } Message;
typedef struct { SOCKET s; i16 want, got; } Poll;
typedef struct { u32 events; int errors[10]; } Events;
typedef struct Info { int flags, family, type, protocol; Word length; u16* name; void* address; struct Info* next; } Info;

IMPORT int send(SOCKET, const char*, int, int);
IMPORT int recv(SOCKET, char*, int, int);
IMPORT int getpeername(SOCKET, void*, int*);
IMPORT int getsockopt(SOCKET, int, int, char*, int*);
IMPORT int ioctlsocket(SOCKET, u32, u32*);
IMPORT int shutdown(SOCKET, int);
IMPORT int WSASend(SOCKET, Buffer*, u32, u32*, u32, Overlapped*, void*);
IMPORT int WSARecv(SOCKET, Buffer*, u32, u32*, u32*, Overlapped*, void*);
IMPORT int WSASendTo(SOCKET, Buffer*, u32, u32*, u32, const void*, int, Overlapped*, void*);
IMPORT int WSARecvFrom(SOCKET, Buffer*, u32, u32*, u32*, void*, int*, Overlapped*, void*);
IMPORT int WSASendMsg(SOCKET, Message*, u32, u32*, Overlapped*, void*);
IMPORT int WSAPoll(Poll*, u32, int);
IMPORT int WSAEventSelect(SOCKET, HANDLE, i32);
IMPORT int WSAEnumNetworkEvents(SOCKET, HANDLE, Events*);
IMPORT int WSAGetOverlappedResult(SOCKET, Overlapped*, u32*, int, u32*);
IMPORT int GetAddrInfoW(const u16*, const u16*, const Info*, Info**);
IMPORT void FreeAddrInfoW(Info*);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT int ResetEvent(HANDLE);
IMPORT int CloseHandle(HANDLE);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT u32 SleepEx(u32, int);
IMPORT int CancelIoEx(HANDLE, Overlapped*);
IMPORT HANDLE CreateIoCompletionPort(HANDLE, HANDLE, Word, u32);
IMPORT int GetQueuedCompletionStatus(HANDLE, u32*, Word*, Overlapped**, u32);
IMPORT u32 GetAdaptersAddresses(u32, u32, void*, void*, u32*);
IMPORT u32 GetUnicastIpAddressTable(u16, u8**);
IMPORT u32 GetIfTable2(u8**);
IMPORT u32 GetBestRoute2(void*, u32, const void*, const void*, u32, void*, void*);
IMPORT u32 GetBestInterfaceEx(const void*, u32*);
IMPORT u32 GetExtendedTcpTable(void*, u32*, int, u32, int, u32);
IMPORT void FreeMibTable(void*);
IMPORT HANDLE IcmpCreateFile(void);
IMPORT u32 IcmpSendEcho(HANDLE, u32, const void*, u16, void*, void*, u32, u32);
IMPORT int IcmpCloseHandle(HANDLE);

enum { PENDING = 997, KEY = 0x1234 };
static const u32 kLocal = IP(127, 0, 0, 1);
static int error_of(int rc) { return rc ? WSAGetLastError() : 0; }
static const char* pending(int rc) { return !rc ? "done at once" : WSAGetLastError() == PENDING ? "pending" : "FAILED"; }
static HANDLE event(void) { return CreateEventW(0, 1, 0, 0); }
static Overlapped with(HANDLE e) { Overlapped o = {0}; o.event = e; return o; }

static SOCKET listener(Address* at) {
    SOCKET l = socket(V4, STREAM, 0);
    Address any = {V4, 0, kLocal};
    if (bind(l, &any, sizeof any) || listen(l, 4)) say("no listener: error %d\n", WSAGetLastError());
    *at = name_of(l);
    return l;
}
static void two(SOCKET* a, SOCKET* b) {
    Address at;
    SOCKET l = listener(&at);
    *a = socket(V4, STREAM, 0);
    if (connect(*a, &at, sizeof at)) say("no connection: error %d\n", WSAGetLastError());
    int n = sizeof at;
    *b = accept(l, &at, &n);
    say("connected: %d, from this device %d, %d bytes of address\n", *b != (SOCKET)-1, at.ip == kLocal, n);
    closesocket(l);
}

static u32 g_calls, g_error, g_bytes;
static Overlapped* g_which;
static void __stdcall routine(u32 error, u32 bytes, Overlapped* o, u32 flags) { ++g_calls, g_error = error, g_bytes = bytes, g_which = o; }

static void streams(void) {
    SOCKET a, b;
    two(&a, &b);
    Address peer = {0}, own = name_of(a);
    int n = sizeof peer;
    int rc = getpeername(b, &peer, &n);
    say("the other side's address: %d, the right port %d\n", rc, peer.port == own.port);

    char x[5] = {0}, y[32] = {0};
    say("send %d", send(a, "hello world", 11, 0));
    say(", receive %d", recv(b, y, sizeof y, 0));
    say(" \"%s\"\n", y);
    Buffer out[3] = {{3, "abc"}, {0, 0}, {6, "defghi"}}, in[2] = {{4, x}, {sizeof y - 1, y}};
    u32 done = 0, flags = 0;
    memset(y, 0, sizeof y);
    rc = WSASend(a, out, 3, &done, 0, 0, 0);
    say("three buffers: %d, %d bytes", error_of(rc), done);
    done = 0, rc = WSARecv(b, in, 2, &done, &flags, 0, 0);
    say("; into two: %d, %d bytes \"%s\" \"%s\"\n", error_of(rc), done, x, y);

    HANDLE e = event();
    Overlapped o = with(e);
    memset(x, 0, sizeof x), memset(y, 0, sizeof y), flags = 0;
    say("receive later: %s", pending(WSARecv(b, in, 2, 0, &flags, &o, 0)));
    send(a, "later on", 8, 0);
    say(", wait %x", WaitForSingleObject(e, 3000));
    rc = WSAGetOverlappedResult(b, &o, &done, 0, &flags);
    say(", %d bytes \"%s\" \"%s\", status %x\n", rc ? done : 0, x, y, (u32)o.internal);

    o = with(0), memset(x, 0, sizeof x), memset(y, 0, sizeof y), flags = 0;
    say("with a routine: %s", pending(WSARecv(b, in, 2, 0, &flags, &o, routine)));
    send(a, "routine", 7, 0);
    u32 w = SleepEx(3000, 1);
    say(", wait %x, called %d times: error %d, %d bytes, the right OVERLAPPED %d\n", w, g_calls, g_error, g_bytes, g_which == &o);

    ResetEvent(e), o = with(e), flags = 0;
    say("cancelled: %s", pending(WSARecv(b, in, 2, 0, &flags, &o, 0)));
    say(", %d", CancelIoEx((HANDLE)b, &o));
    say(", wait %x, status %x\n", WaitForSingleObject(e, 3000), (u32)o.internal);

    HANDLE port = CreateIoCompletionPort((HANDLE)b, 0, KEY, 0);
    Word key = 0;
    Overlapped* which = 0;
    o = with(0), flags = 0, done = 0;
    say("at a port: %s", pending(WSARecv(b, in, 2, 0, &flags, &o, 0)));
    send(a, "to a port", 9, 0);
    rc = GetQueuedCompletionStatus(port, &done, &key, &which, 3000);
    say(", %d, %d bytes, key %x, the right OVERLAPPED %d\n", rc, done, (u32)key, which == &o);

    shutdown(a, 1);
    say("after the end: %d bytes\n", recv(b, y, sizeof y, 0));
    closesocket(a), closesocket(b), CloseHandle(port), CloseHandle(e);
}

static void datagrams(void) {
    SOCKET a = socket(V4, DATAGRAM, 0), b = socket(V4, DATAGRAM, 0);
    Address any = {V4, 0, kLocal}, from = {0};
    bind(a, &any, sizeof any), bind(b, &any, sizeof any);
    const Address to = name_of(b), own = name_of(a);
    char x[5] = {0}, y[32] = {0};
    Buffer out[2] = {{3, "abc"}, {5, "defgh"}}, in[2] = {{4, x}, {sizeof y - 1, y}};
    u32 done = 0, got = 0, flags = 0;
    int n = sizeof from;
    int rc = WSASendTo(a, out, 2, &done, 0, &to, sizeof to, 0, 0);
    say("datagram: %d, %d bytes", error_of(rc), done);
    rc = WSARecvFrom(b, in, 2, &got, &flags, &from, &n, 0, 0);
    say("; %d, %d bytes \"%s\" \"%s\", from the right port %d, %d bytes of address\n", error_of(rc), got, x, y, from.port == own.port, n);

    HANDLE e = event();
    Overlapped o = with(e);
    memset(&from, 0, sizeof from), n = sizeof from, flags = 0, memset(y, 0, sizeof y);
    say("later: %s", pending(WSARecvFrom(b, in, 2, 0, &flags, &from, &n, &o, 0)));
    WSASendTo(a, out, 2, &done, 0, &to, sizeof to, 0, 0);
    say(", wait %x", WaitForSingleObject(e, 3000));
    say(", status %x, %d bytes, from the right port %d, %d bytes of address\n", (u32)o.internal, (u32)o.high, from.port == own.port, n);

    // with the address that it came to
    int on = 1;
    char control[64];
    static const GUID recv_msg = {0xF689D7C8, 0x6F1F, 0x436B, {0x8A, 0x53, 0xE5, 0x4F, 0xE3, 0x51, 0xC3, 0x22}};
    int (__stdcall *WSARecvMsg)(SOCKET, Message*, u32*, Overlapped*, void*) = 0;
    say("packet info: %d", setsockopt(b, 0, 19, (char*)&on, 4));
    rc = WSAIoctl(b, 0xC8000006, (void*)&recv_msg, sizeof recv_msg, &WSARecvMsg, sizeof WSARecvMsg, &done, 0, 0);
    say(", WSARecvMsg %d, %d bytes\n", error_of(rc), done == sizeof WSARecvMsg);
    Message m = {(void*)&to, sizeof to, out, 2, {0, 0}, 0};
    rc = WSASendMsg(a, &m, 0, &done, 0, 0);
    say("message: %d, %d bytes", error_of(rc), done);
    if (WSARecvMsg) {
        memset(&from, 0, sizeof from), memset(control, 0, sizeof control), memset(y, 0, sizeof y);
        Message r = {&from, sizeof from, in, 2, {sizeof control, control}, 0};
        rc = WSARecvMsg(b, &r, &got, 0, 0);
        struct { Word length; int level, type; u8 data[8]; } *h = (void*)control;
        say("; %d, %d bytes \"%s\", from the right port %d, control %d: level %d, type %d, to 127.0.0.1 %d", error_of(rc), got, y, from.port == own.port,
            r.control.length == h->length && h->length == sizeof(Word) + 16, h->level, h->type, *(u32*)h->data == kLocal);
        r = (Message){&from, sizeof from, in, 2, {4, control}, 0};
        WSASendMsg(a, &m, 0, &done, 0, 0);
        say("; without room: %d", error_of(WSARecvMsg(b, &r, &got, 0, 0)));
    }
    say("\n");
    closesocket(a), closesocket(b), CloseHandle(e);
}

static void waiting(void) {
    SOCKET a, b, c = socket(V4, DATAGRAM, 0);
    two(&a, &b);
    Address any = {V4, 0, kLocal};
    bind(c, &any, sizeof any);
    Set r = {3, {a, b, c}}, w = {2, {a, b}};
    Time t = {0, 50000};
    int n = select(0, &r, &w, 0, &t);
    say("select: %d, to read %d, to write %d", n, r.count, w.count);
    send(a, "x", 1, 0);
    r = (Set){3, {a, b, c}}, t = (Time){3, 0};
    n = select(0, &r, 0, 0, &t);
    say("; with data %d, the right one %d\n", n, r.count == 1 && r.s[0] == b);
    Poll p[3] = {{a, 0x100, 0}, {b, 0x110, 0}, {c, 0x100, 0}};  // POLLRDNORM, POLLWRNORM
    n = WSAPoll(p, 3, 3000);
    say("poll: %d, %x %x %x\n", n, p[0].got, p[1].got, p[2].got);

    HANDLE e = event();
    Events ev = {0};
    say("events: %d", WSAEventSelect(b, e, 0x21));  // FD_READ, FD_CLOSE
    say(", wait %x", WaitForSingleObject(e, 3000));
    n = WSAEnumNetworkEvents(b, e, &ev);
    say(", %d, %x, error %d, reset %d\n", n, ev.events, ev.errors[0], WaitForSingleObject(e, 0) != 0);
    char x[4];
    recv(b, x, 4, 0);
    closesocket(a);
    say("closed: wait %x", WaitForSingleObject(e, 3000));
    n = WSAEnumNetworkEvents(b, e, &ev);
    say(", %d, %x\n", n, ev.events);
    closesocket(b), closesocket(c), CloseHandle(e);
}

static void extensions(void) {
    static const GUID accept_ex = {0xB5367DF1, 0xCBAC, 0x11CF, {0x95, 0xCA, 0x00, 0x80, 0x5F, 0x48, 0xA1, 0x92}},
                      addresses = {0xB5367DF2, 0xCBAC, 0x11CF, {0x95, 0xCA, 0x00, 0x80, 0x5F, 0x48, 0xA1, 0x92}},
                      connect_ex = {0x25A207B9, 0xDDF3, 0x4660, {0x8E, 0xE9, 0x76, 0xE5, 0x8C, 0x74, 0x06, 0x3E}};
    int (__stdcall *AcceptEx)(SOCKET, SOCKET, void*, u32, u32, u32, u32*, Overlapped*) = 0;
    void (__stdcall *GetAcceptExSockaddrs)(void*, u32, u32, u32, Address**, int*, Address**, int*) = 0;
    int (__stdcall *ConnectEx)(SOCKET, const void*, int, const void*, u32, u32*, Overlapped*) = 0;
    Address at, any = {V4, 0, kLocal};
    u32 n;
    SOCKET l = listener(&at), a = socket(V4, STREAM, 0), b = socket(V4, STREAM, 0);
    WSAIoctl(l, 0xC8000006, (void*)&accept_ex, 16, &AcceptEx, sizeof AcceptEx, &n, 0, 0);
    WSAIoctl(l, 0xC8000006, (void*)&addresses, 16, &GetAcceptExSockaddrs, sizeof AcceptEx, &n, 0, 0);
    WSAIoctl(l, 0xC8000006, (void*)&connect_ex, 16, &ConnectEx, sizeof ConnectEx, &n, 0, 0);
    if (!AcceptEx || !GetAcceptExSockaddrs || !ConnectEx) return say("no functions\n");
    static char room[128];
    HANDLE e = event(), f = event();
    Overlapped o = with(e), q = with(f);
    say("AcceptEx: %s", pending(!AcceptEx(l, b, room, 32, 32, 32, &n, &o)));
    bind(a, &any, sizeof any);
    int rc = !ConnectEx(a, &at, sizeof at, "first", 5, &n, &q);
    say(", ConnectEx: %s", !rc || WSAGetLastError() == PENDING ? "goes on" : "FAILED");
    say(", wait %x", WaitForSingleObject(f, 3000)), say(" %x", WaitForSingleObject(e, 3000));
    say(", status %x %x, sent %d, received %d \"%s\"\n", (u32)q.internal, (u32)o.internal, (u32)q.high, (u32)o.high, room);
    Address *local = 0, *remote = 0;
    int m = 0, k = 0;
    GetAcceptExSockaddrs(room, 32, 32, 32, &local, &m, &remote, &k);
    const u16 own = name_of(a).port;
    say("addresses: %d %d, the right ports %d %d\n", m, k, local && local->port == at.port, remote && remote->port == own);
    say("context: %d %d", error_of(setsockopt(b, 0xFFFF, 0x700B, (char*)&l, sizeof l)), error_of(setsockopt(a, 0xFFFF, 0x7010, 0, 0)));
    char x[8] = {0};
    send(b, "back", 5, 0);
    rc = recv(a, x, 8, 0);
    say(", back %d \"%s\"\n", rc, x);

    // One that does not wait
    SOCKET c = socket(V4, STREAM, 0);
    u32 on = 1;
    say("not waiting: %d", ioctlsocket(c, 0x8004667E, &on));
    rc = connect(c, &at, sizeof at);
    say(", connect %d", rc ? WSAGetLastError() : 10035);
    Set w = {1, {c}};
    Time t = {3, 0};
    say(", select %d", select(0, 0, &w, 0, &t));
    say(", receive %d\n", error_of(recv(c, x, 8, 0)));
    closesocket(a), closesocket(b), closesocket(c), closesocket(l);

    // Who connects says nothing, and one of the two sockets closes: the request ends. Then the same before anybody connects.
    l = listener(&at);
    for (int i = 0; i < 4; ++i) {
        if (i == 2) l = listener(&at);
        a = socket(V4, STREAM, 0), b = socket(V4, STREAM, 0), o = with(e);
        rc = !AcceptEx(l, b, room, 32, 32, 32, &n, &o);
        say("nothing is sent: %s", pending(rc));
        if (i < 2) say(", connect %d", connect(a, &at, sizeof at));
        say(", wait %x", WaitForSingleObject(e, 300));
        closesocket(i % 2 ? l : b);
        say(", %s closes: wait %x", i % 2 ? "the listener" : "the accepted one", WaitForSingleObject(e, 3000));
        say(", status %x\n", (u32)o.internal);
        closesocket(a);
        if (i % 2) closesocket(b);
    }
    CloseHandle(e), CloseHandle(f);
}

static void options(void) {
    SOCKET s = socket(V4, STREAM, 0);
    int v = 1, n = 4;
    say("no delay: %d", setsockopt(s, 6, 1, (char*)&v, 4)), v = 0;
    say(" %d", getsockopt(s, 6, 1, (char*)&v, &n)), say(" %d", v);
    n = 4, v = 0, say(", type %d", getsockopt(s, 0xFFFF, 0x1008, (char*)&v, &n)), say(" %d", v);
    v = 0x8000, say(", buffer %d", setsockopt(s, 0xFFFF, 0x1002, (char*)&v, 4)), v = 0, n = 4;
    say(" %d", getsockopt(s, 0xFFFF, 0x1002, (char*)&v, &n)), say(" %x\n", v);
    u32 done = 0;
    v = 1;
    say("the owner of the channels that wake the device: %d\n", WSAIoctl(s, 0x98000012, &v, 4, 0, 0, &done, 0, 0));  // NcbService's
    closesocket(s);
    Info want = {4 | 8, V4, STREAM}, *got = 0;  // numbers only
    int rc = GetAddrInfoW(L"127.0.0.1", L"80", &want, &got);
    const Address* a = got ? got->address : 0;
    say("GetAddrInfoW: %d, right %d\n", rc, a && a->family == V4 && a->port == swap(80) && a->ip == kLocal);
    if (got) FreeAddrInfoW(got);
}

typedef struct Unicast { u32 length, flags; struct Unicast* next; const Address* address; int address_length; } Unicast;
typedef struct Adapter { u32 length, index; struct Adapter* next; char* name; Unicast* unicast; void *any, *multi, *dns; u16 *suffix, *description, *friendly;
                         u8 physical[8]; u32 physical_length, flags, mtu, type, status; } Adapter;
static void tables(void) {
    static _Alignas(8) u8 room[65536], row[256], best[32];
    u32 size = 8;
    u32 rc = GetAdaptersAddresses(0, 0, 0, room, &size);
    say("adapters: %d", rc);
    size = sizeof room, rc = GetAdaptersAddresses(0, 0, 0, room, &size);
    int local = 0, names = 0, types = 0, all = 0;
    for (Adapter* a = (Adapter*)room; !rc && a; a = a->next) {
        ++all, names += a->name && a->name[0] == '{' && a->friendly && a->friendly[0], types += a->type == 24;
        for (Unicast* u = a->unicast; u; u = u->next) local += u->address->family == V4 && u->address->ip == kLocal;
    }
    say(" %d, some %d, all with names %d, loopback %d with 127.0.0.1 %d\n", rc, all > 0, names == all, types, local);

    u8* t = 0;
    rc = GetUnicastIpAddressTable(V4, &t);
    local = 0;
    for (u32 i = 0; !rc && t && i < *(u32*)t; ++i) local += *(u32*)(t + 8 + 80 * i + 4) == kLocal;
    say("addresses: %d, 127.0.0.1 %d", rc, local);
    if (t) FreeMibTable(t);
    t = 0, rc = GetIfTable2(&t);
    say("; interfaces: %d, some %d", rc, t && *(u32*)t > 0);
    if (t) FreeMibTable(t);
    Address to = {V4, 0, kLocal};
    rc = GetBestRoute2(0, 0, 0, &to, 0, row, best);
    say("; the way to 127.0.0.1: %d, from it %d\n", rc, ((Address*)best)->ip == kLocal);
    Address6 to6 = {V6}, *best6 = (void*)best;
    to6.ip[15] = 1;
    u32 index = 0, index6 = 0, a = GetBestInterfaceEx(&to, &index), b = GetBestInterfaceEx(&to6, &index6);
    say("its interface: %d %d, the same %d, as in the row %d\n", a, b, index && index == index6, ((u32*)row)[2] == index);
    rc = GetBestRoute2(0, 0, 0, &to6, 0, row, best);
    say("the way to ::1: %d, from it %d, by the same interface %d\n", rc, best6->family == V6 && best6->ip[15] == 1, ((u32*)row)[2] == index);

    size = sizeof room, rc = GetExtendedTcpTable(room, &size, 0, V4, 3, 0);  // who listens
    say("the list of who listens: %d, %d entries (Android shows it to no app)\n", rc, *(u32*)room);

    HANDLE h = IcmpCreateFile();
    memset(room, 0, 256);
    u32 n = IcmpSendEcho(h, kLocal, "echo", 4, 0, room, 256, 2000);
    struct { u32 address, status, time; u16 size, zero; char* data; } *r = (void*)room;
    say("echo: %d, status %d, from 127.0.0.1 %d, %d bytes \"%s\"\n", n, n ? r->status : GetLastError(), r->address == kLocal, r->size, n && r->data ? r->data : "");
    IcmpCloseHandle(h);
}

void start(void) {
    static u8 data[1024];
    say("WSAStartup: %d\n", WSAStartup(0x202, data));
    streams();
    datagrams();
    waiting();
    extensions();
    options();
    tables();
    say("end\n");
    ExitProcess(0);
}
