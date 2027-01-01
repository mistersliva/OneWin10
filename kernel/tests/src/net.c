// Who gets through to a socket (src/nt/netguard.cpp). A datagram to a group that another socket sends comes back in from
// the network's interface, not from the loopback one: to the kernel it is one from outside. For connections, one to the
// device's own address in the network does it. At the end the order in which to try addresses (src/nt/addrsort.cpp).
// link: kernelbase.dll ws2_32.dll
#include "sockets.h"

#define GROUP IP(224, 0, 0, 252)

// A socket for datagrams at a port (0: any), in the group if asked for.
static SOCKET datagrams(u16 port, int member) {
    SOCKET s = socket(V4, DATAGRAM, 0);
    int on = 1;
    Address a = {V4, swap(port), 0};
    setsockopt(s, 0xFFFF, 4, (char*)&on, 4);  // SO_REUSEADDR
    if (bind(s, &a, sizeof a) != 0) say("bind to port %d: error %d\n", port, WSAGetLastError());
    u32 group[2] = {GROUP, 0};
    if (member && setsockopt(s, 0, 12, (char*)group, sizeof group) != 0) say("no member of the group: %d\n", WSAGetLastError());
    return s;
}
static void send_to(SOCKET s, u32 ip, u16 port, const char* what, int n) {
    Address a = {V4, port, ip};
    if (sendto(s, what, n, 0, &a, sizeof a) != n) say("  sendto: error %d\n", WSAGetLastError());
}
static void arrives(const char* what, SOCKET s) {
    char b[64];
    int n = 0;
    while (readable(s, 300)) ++n, recvfrom(s, b, sizeof b, 0, 0, 0);
    say("  %s: %s\n", what, n == 0 ? "nothing arrives" : n == 1 ? "arrives" : "arrives more than once");
}

static void connections(u32 own) {
    say("a listening socket\n");
    SOCKET l = socket(V4, STREAM, 0);
    Address any = {V4};
    bind(l, &any, sizeof any);
    if (listen(l, 4) != 0) say("  listen: error %d\n", WSAGetLastError());
    Address at = name_of(l);
    say("  its address: %s, with a port: %s\n", at.ip == 0 ? "0.0.0.0" : "another", at.port ? "yes" : "no");
    // Refused like from outside: the host takes a connection to the device's address for one from the network.
    u32 to[2] = {IP(127, 0, 0, 1), own};
    for (int i = 0; i < 2; ++i) {
        SOCKET s = socket(V4, STREAM, 0), t;
        Address a = {V4, at.port, to[i]};
        int rc = connect(s, &a, sizeof a);
        t = rc == 0 && readable(l, 1000) ? accept(l, 0, 0) : (SOCKET)-1;
        say("  a connection to %s: %s\n", i ? "the device's address in the network" : "127.0.0.1", t != (SOCKET)-1 ? "accepted" : "refused");
        closesocket(s), closesocket(t);
    }
    closesocket(l);

    SOCKET l6 = socket(V6, STREAM, 0), s6 = socket(V6, STREAM, 0);
    Address6 a6 = {V6};
    int n = sizeof a6;
    bind(l6, &a6, sizeof a6);
    listen(l6, 4);
    getsockname(l6, &a6, &n);
    a6.ip[15] = 1;
    say("  a connection to ::1: %s\n", connect(s6, &a6, sizeof a6) == 0 && readable(l6, 1000) ? "accepted" : "refused");
    closesocket(s6), closesocket(l6);
}

static void strangers(u32 own) {
    say("datagrams from outside\n");
    SOCKET r = datagrams(0, 1), a = datagrams(0, 0), b = datagrams(0, 0);
    u16 port = name_of(r).port;
    send_to(a, IP(127, 0, 0, 1), port, "local", 5);
    arrives("from this device", r);
    send_to(a, own, port, "local", 5);
    arrives("from this device, to its address in the network", r);
    send_to(a, GROUP, port, "hello", 5);
    arrives("from one it has sent nothing to", r);
    send_to(r, own, name_of(a).port, "question", 8);
    send_to(a, GROUP, port, "answer", 6);
    arrives("from the same after it has sent it something", r);
    send_to(b, GROUP, port, "hello", 5);
    arrives("from another port", r);
    for (int i = 0; i < 70; ++i) send_to(r, own, swap((u16)(40000 + i)), "question", 8);
    send_to(a, GROUP, port, "late", 4);
    arrives("from the first, after 70 others", r);
    send_to(r, own, name_of(b).port, "question", 8);
    send_to(b, GROUP, port, "answer", 6);
    arrives("from the last", r);
    closesocket(r), closesocket(a), closesocket(b);
}

// Names asked for in a group, as Dnscache does: everybody has the same port, and an answer has the top bit of byte 2.
static void names(void) {
    static const char question[12] = {0, 1, 0, 0, 0, 1}, answer[12] = {0, 1, (char)0x80, 0, 0, 0, 0, 1};
    say("a name asked for in a group\n");
    SOCKET asks = datagrams(5355, 1), other = datagrams(5355, 1);
    send_to(other, GROUP, swap(5355), answer, sizeof answer);
    arrives("an answer before the question", asks);
    send_to(asks, GROUP, swap(5355), question, sizeof question);
    send_to(other, GROUP, swap(5355), answer, sizeof answer);
    arrives("the answer", asks);
    send_to(other, GROUP, swap(5355), question, sizeof question);
    arrives("a question of another", asks);
    closesocket(asks), closesocket(other);
}

// As WinHTTP and getaddrinfo have a list of addresses sorted. The nearest comes first.
static void order(u32 own) {
    Address v4[2] = {{V4, 0, own}, {V4, 0, IP(127, 0, 0, 1)}};
    Address6 v6[2] = {{V6}, {V6}};
    v6[0].ip[15] = 1;
    v6[1].ip[10] = v6[1].ip[11] = 0xFF, *(u32*)(v6[1].ip + 12) = own;
    struct { u32 count; struct { const void* address; i32 length; } a[4]; } in = {4, {{&v4[0], 16}, {&v6[1], 28}, {&v4[1], 16}, {&v6[0], 28}}}, out;
    SOCKET s = socket(V6, DATAGRAM, 0);
    u32 n = 0;
    say("a list sorted\n");
    int r = WSAIoctl(s, 0xC8000019, &in, sizeof in, &out, 8, &n, 0, 0);
    say("  no room: %d, error %d\n", r, WSAGetLastError());
    r = WSAIoctl(s, 0xC8000019, &in, sizeof in, &out, sizeof out, &n, 0, 0);
    say("  %d, %d bytes, %d addresses:", r, n, out.count);
    for (u32 i = 0; r == 0 && i < 4; ++i) {
        const void* a = out.a[i].address;
        say(" %s", a == &v6[0] ? "::1" : a == &v4[1] ? "127.0.0.1" : a == &v4[0] ? "own" : a == &v6[1] ? "own mapped" : "?");
    }
    r = WSAIoctl(s, 0xC8000019, &in, sizeof in, &in, sizeof in, &n, 0, 0);
    say("\n  in place: %d, first %s\n", r, in.a[0].address == &v6[0] ? "::1" : "another");
    closesocket(s);
}

void start(void) {
    static u8 data[1024];
    say("WSAStartup: %d\n", WSAStartup(0x202, data));
    // The address that this device has in the network: that of a socket that would send there. Nothing is sent.
    SOCKET s = socket(V4, DATAGRAM, 0);
    Address far = {V4, swap(9), GROUP};
    connect(s, &far, sizeof far);
    u32 own = name_of(s).ip;
    closesocket(s);
    if (!own || (own & 0xFF) == 127) {
        say("skipped: the device is in no network\n");
        ExitProcess(0);
    }
    connections(own);
    strangers(own);
    names();
    order(own);
    ExitProcess(0);
}
