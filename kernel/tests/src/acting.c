// How far a thread may act as somebody else: who only may be asked about (SecurityIdentification) opens nothing by name,
// a server gets the level that the client gave with the port, a message, a security context or a pipe, a copy gives no more
// than there was, and a program without the privilege for it only gets to ask about somebody who is more trusted than itself.
// link: ntdll.dll kernelbase.dll
#include "test.h"

typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 length; HANDLE root; String* name; u32 attributes; void *sd, *qos; } ObjectAttributes;
typedef struct { u32 size, level; u8 tracking, effective; } Quality;
typedef struct { u32 flags; Quality qos; u64 max_message, bandwidth, pool, max_section, max_view, max_sections; u32 dup, pad; } PortAttributes;
typedef struct { u16 data, total, type, view; u64 pid, tid; u32 id, pad; u64 callback; u32 level, unused; } Message;
typedef struct { u32 allocated, valid, flags, pad; Quality* qos; HANDLE context; } Security;  // ALPC_MESSAGE_ATTRIBUTES with one of them

IMPORT i32 NtAlpcCreatePort(HANDLE*, ObjectAttributes*, PortAttributes*);
IMPORT i32 NtAlpcConnectPort(HANDLE*, String*, ObjectAttributes*, PortAttributes*, u32, void*, void*, u64*, void*, void*, i64*);
IMPORT i32 NtAlpcAcceptConnectPort(HANDLE*, HANDLE, u32, void*, PortAttributes*, void*, Message*, void*, u8);
IMPORT i32 NtAlpcSendWaitReceivePort(HANDLE, u32, Message*, void*, Message*, u64*, void*, i64*);
IMPORT i32 NtAlpcImpersonateClientOfPort(HANDLE, Message*, void*);
IMPORT i32 NtAlpcCreateSecurityContext(HANDLE, u32, void*);
IMPORT i32 NtOpenThreadToken(HANDLE, u32, u8, HANDLE*);
IMPORT i32 NtQueryInformationToken(HANDLE, u32, void*, u32, u32*);
IMPORT i32 NtClose(HANDLE);
IMPORT HANDLE CreateEventExW(void*, const u16*, u32, u32);
IMPORT HANDLE OpenEventW(u32, i32, const u16*);
IMPORT i32 ReadFile(HANDLE, void*, u32, u32*, void*);
IMPORT i32 OpenProcessToken(HANDLE, u32, HANDLE*);
IMPORT i32 DuplicateTokenEx(HANDLE, u32, void*, u32, u32, HANDLE*);
IMPORT i32 SetTokenInformation(HANDLE, u32, void*, u32);
IMPORT i32 SetThreadToken(HANDLE*, HANDLE);
IMPORT HANDLE CreateNamedPipeW(const u16*, u32, u32, u32, u32, u32, u32, void*);
IMPORT i32 ConnectNamedPipe(HANDLE, void*);
IMPORT i32 ImpersonateNamedPipeClient(HANDLE);
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);

enum { ALL = 0x1F0003, SYNCHRONIZE = 0x100000, MAXIMUM = 0x2000000, SECURITY = 0x80000000, SENDER_NOW = -2 };
enum { SENT = 0x10000, REQUEST = 0x20000, MAY_ACT = 0x10000 };  // flags of a message; of a port
static u16 g_name[] = L"\\RPC Control\\pnt-acting";
static HANDLE g_port;

static u32 level(void) {  // that the thread acts at now; 9: it does not
    HANDLE t;
    u32 l = 9, n;
    if (NtOpenThreadToken((HANDLE)-2, 8, 1, &t)) return 9;
    NtQueryInformationToken(t, 9, &l, 4, &n);
    NtClose(t);
    return l;
}
static void result(const char* what, HANDLE h) {
    if (h) say("  %s: yes\n", what), NtClose(h);
    else say("  %s: error %d\n", what, GetLastError());
}
static void tries(void) {
    result("an event by its name", OpenEventW(SYNCHRONIZE, 0, L"acting-there"));
    result("a new one with a name", CreateEventExW(0, L"acting-new", 1, ALL));
    result("a new one without", CreateEventExW(0, 0, 1, ALL));
}

static u32 serve(void* unused) {
    (void)unused;
    HANDLE there = 0;
    for (;;) {
        union { Message m; u8 room[0x200]; } in;
        u64 size = sizeof in;
        i32 s = NtAlpcSendWaitReceivePort(g_port, 0, 0, 0, &in.m, &size, 0, 0);
        if (s) { say("the server receives: %x\n", s); return 1; }
        if ((in.m.type & 0xFF) == 10) {  // LPC_CONNECTION_REQUEST
            if ((s = NtAlpcAcceptConnectPort(&there, g_port, 0, 0, 0, 0, &in.m, 0, 1)) < 0) say("accept: %x\n", s);
            continue;
        }
        if ((in.m.type & 0xFF) != 1) continue;  // LPC_REQUEST; else that a client has gone
        Message out = {8, sizeof out};
        out.id = in.m.id;
        if ((s = NtAlpcImpersonateClientOfPort(there, &in.m, 0)) < 0) say("the server acts as the client: %x\n", s);
        out.level = level();
        SetThreadToken(0, 0);
        if ((s = NtAlpcSendWaitReceivePort(there, SENT, &out, 0, 0, 0, 0, 0)) < 0) say("answer: %x\n", s);
    }
}

// Asks the server at which level it can act as us. port: what the connection says; message: what the message says, or 0;
// context: that it says so with a context made before.
static void ask(u32 port, u32 message, int context) {
    HANDLE h = 0;
    String name = {sizeof g_name - 2, sizeof g_name, g_name};
    PortAttributes a = {MAY_ACT, {12, port, 1, 0}, 0x200, 0, 0x10000, 1 << 26, 1 << 26, 1 << 26};
    i32 s = NtAlpcConnectPort(&h, &name, 0, &a, REQUEST, 0, 0, 0, 0, 0, 0);
    if (s) { say("connect: %x\n", s); return; }
    Quality q = {12, message, 0, 0};
    Security with = {SECURITY, SECURITY, 0, 0, &q, (HANDLE)SENDER_NOW};
    if (context && (s = NtAlpcCreateSecurityContext(h, 0, &with.flags))) say("no context: %x\n", s);
    Message m = {8, sizeof m};
    union { Message m; u8 room[0x200]; } in;
    u64 size = sizeof in;
    s = NtAlpcSendWaitReceivePort(h, REQUEST, &m, message ? &with : 0, &in.m, &size, 0, 0);
    say("  the port says %d", port);
    if (message) say(context ? ", a context %d" : ", the message %d", message);
    if (s) say(": %x\n", s);
    else say(": %d\n", in.m.level);
    NtClose(h);
}

// flags: of CreateFile, SECURITY_SQOS_PRESENT with a level or 0; as: whom the thread acts as when it opens the pipe, or 0.
static void through_pipe(const char* what, u32 flags, HANDLE as) {
    HANDLE server = CreateNamedPipeW(L"\\\\.\\pipe\\pnt-acting", 3, 0, 1, 512, 512, 0, 0);
    SetThreadToken(0, as);
    HANDLE client = CreateFileW(L"\\\\.\\pipe\\pnt-acting", 0xC0000000, 0, 0, 3, flags, 0);
    u32 error = GetLastError(), n;
    SetThreadToken(0, 0);
    ConnectNamedPipe(server, 0);
    WriteFile(client, "x", 1, &n, 0);
    char ch;
    ReadFile(server, &ch, 1, &n, 0);  // NT wants to have read something of whom it acts as
    if (client == (HANDLE)-1 || !ImpersonateNamedPipeClient(server)) say("  %s: errors %d, %d\n", what, error, GetLastError());
    else say("  %s: %d\n", what, level());
    SetThreadToken(0, 0);
    NtClose(client), NtClose(server);
}

static void copy(const char* what, HANDLE of, u32 level, u32 type) {
    HANDLE h = 0;
    if (DuplicateTokenEx(of, MAXIMUM, 0, level, type, &h)) say("  %s: yes\n", what), NtClose(h);
    else say("  %s: error %d\n", what, GetLastError());
}

void start(void) {
    HANDLE mine, act[3], there = CreateEventExW(0, L"acting-there", 1, ALL);
    if (!there || !OpenProcessToken((HANDLE)-1, MAXIMUM, &mine)) say("nothing to begin with: error %d\n", GetLastError());
    for (u32 l = 1; l <= 2; ++l) {
        if (!DuplicateTokenEx(mine, MAXIMUM, 0, l, 2, &act[l]) || !SetThreadToken(0, act[l])) say("no token: error %d\n", GetLastError());
        say("as itself, at level %d\n", level());
        tries();
        SetThreadToken(0, 0);
    }
    ObjectAttributes o = {sizeof o};
    String name = {sizeof g_name - 2, sizeof g_name, g_name};
    PortAttributes a = {0, {12, 2, 1, 0}, 0x200, 0, 0x10000, 1 << 26, 1 << 26, 1 << 26};
    o.name = &name;
    i32 s = NtAlpcCreatePort(&g_port, &o, &a);
    if (s) say("no port: %x\n", s);
    CreateThread(0, 0, serve, 0, 0, 0);
    say("the level at which a server acts\n");
    ask(1, 0, 0), ask(2, 0, 0), ask(2, 1, 0), ask(1, 2, 0), ask(2, 1, 1), ask(1, 2, 1);
    say("the same with a pipe\n");
    through_pipe("nothing said", 0, 0), through_pipe("to identify", 0x110000, 0), through_pipe("to impersonate", 0x120000, 0);
    through_pipe("to impersonate, from who may only be asked about", 0x120000, act[1]);
    say("copies\n");
    copy("of level 1 at 1", act[1], 1, 2), copy("of level 1 at 2", act[1], 2, 2), copy("of level 1 for a program", act[1], 2, 1);
    copy("of level 2 at 1", act[2], 1, 2), copy("of level 2 for a program", act[2], 2, 1);
    // From here on the program is of low integrity, and what it was before is more trusted.
    static u8 low[] = {1, 1, 0, 0, 0, 0, 0, 16, 0, 0x10, 0, 0};
    struct { const void* sid; u32 attributes; } label = {low, 0x20};
    if (!SetTokenInformation(mine, 25, &label, sizeof label)) say("not low: error %d\n", GetLastError());
    say("a program of low integrity\n");
    if (!SetThreadToken(0, act[2])) say("no token: error %d\n", GetLastError());
    say("as what it was before, at level %d\n", level());
    tries();
    SetThreadToken(0, 0);
    if (!DuplicateTokenEx(mine, MAXIMUM, 0, 2, 2, &act[1]) || !SetThreadToken(0, act[1])) say("no token: error %d\n", GetLastError());
    say("as what it is now, at level %d\n", level());
    SetThreadToken(0, 0);
    ExitProcess(0);
}
