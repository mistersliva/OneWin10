// What a callback of the thread pool has left to the pool to send (TpCallbackSendAlpcMessageOnCompletion) has to be sent before
// TpWaitForAlpcCompletion is through and the server closes its port: rpcrt4 stops listening like that. Four clients ask, and
// the server closes the port as soon as the last callback has left its answer. Both ends are in this program.
typedef struct { Bytes name; HANDLE port; void* pool; HANDLE there[CLIENTS]; i32 volatile accepted, promised, over; } Server;
static Server g_server;
static HANDLE g_go[CLIENTS], g_done[CLIENTS];
static u32 volatile g_received, g_lost, g_wrong;
static i32 volatile g_first;
static const u16 g_name[] = L"\\RPC Control\\pnt-last-answers";

static void wrong(const char* what, i32 status) {
    if (g_wrong++ < 8) say("%s: %x\n", what, status);
}

static void CALLBACK called(void* instance, void* context, void* pool, void* unused) {
    (void)pool; (void)unused;
    Server* it = context;
    union { Message m; u8 room[0x200]; } in;
    Size size = sizeof in;
    i64 now = 0;
    i32 s = NtAlpcSendWaitReceivePort(it->port, 0, 0, 0, &in.m, &size, 0, &now);
    if (s) return;  // nothing there
    if ((in.m.type & 0xFF) == 10) {  // LPC_CONNECTION_REQUEST
        HANDLE there = 0;
        if ((s = NtAlpcAcceptConnectPort(&there, it->port, 0, 0, 0, 0, &in.m, 0, 1)) < 0) wrong("accept", s);
        it->there[__atomic_fetch_add(&it->accepted, 1, __ATOMIC_SEQ_CST) % CLIENTS] = there;
    } else if ((in.m.type & 0xFF) == 1) {  // LPC_REQUEST
        in.m.word += 1;
        if ((s = TpCallbackSendAlpcMessageOnCompletion(instance, it->port, SENT, &in.m))) wrong("left to the pool", s);
        __atomic_fetch_add(&it->promised, 1, __ATOMIC_SEQ_CST);
    }
}

static u32 THREAD client(void* number) {
    const u32 me = (u32)(Size)number;
    for (u32 round = 0; round < ROUNDS; ++round) {
        WaitForSingleObject(g_go[me], 0xFFFFFFFF);
        HANDLE port = 0;
        Bytes name = {sizeof g_name - 2, sizeof g_name, g_name};
        i64 soon = -50000000;
        i32 s = NtAlpcConnectPort(&port, &name, 0, 0, REQUEST, 0, 0, 0, 0, 0, &soon);
        if (s) wrong("connect", s);
        Message m = {4, sizeof m, 0};
        m.word = round * 100 + me * 10;
        union { Message m; u8 room[0x200]; } in;
        Size size = sizeof in;
        s = NtAlpcSendWaitReceivePort(port, REQUEST, &m, 0, &in.m, &size, 0, &soon);
        if (s) { if (!__atomic_fetch_add(&g_lost, 1, __ATOMIC_SEQ_CST)) g_first = s; }
        else if (in.m.word != round * 100 + me * 10 + 1) wrong("another's answer", (i32)in.m.word);
        else __atomic_fetch_add(&g_received, 1, __ATOMIC_SEQ_CST);
        while (!g_server.over) Sleep(0);  // or the server would be told that this one has gone
        NtClose(port);
        SetEvent(g_done[me]);
    }
    return 0;
}

static u32 one_round(void) {
    Server* it = &g_server;
    Bytes name = {sizeof g_name - 2, sizeof g_name, g_name};
    Object o = {sizeof o, 0, &name, 0x40};
    i32 s;
    it->accepted = it->promised = it->over = 0;
    if ((s = NtAlpcCreatePort(&it->port, &o, 0))) { wrong("create", s); return 0; }
    if ((s = TpAllocAlpcCompletionEx(&it->pool, it->port, called, it, 0))) { wrong("the pool", s); return 0; }
    for (u32 i = 0; i < CLIENTS; ++i) SetEvent(g_go[i]);
    for (u32 start = GetTickCount(); it->promised < CLIENTS;)
        if (GetTickCount() - start > 10000) { wrong("not all have asked", it->promised); break; }
    const u32 start = GetTickCount();
    TpWaitForAlpcCompletion(it->pool);
    TpReleaseAlpcCompletion(it->pool);
    for (u32 i = 0; i < CLIENTS; ++i) NtClose(it->there[i]);
    NtClose(it->port);
    const u32 took = GetTickCount() - start;
    it->over = 1;
    for (u32 i = 0; i < CLIENTS; ++i) WaitForSingleObject(g_done[i], 0xFFFFFFFF);
    return took;
}

static HANDLE g_port;
static i32 g_result;
static u32 THREAD waits(void* number) {
    u32 wanted = (u32)(Size)number, n = 9;
    g_result = NtAlpcQueryInformation(g_port, 11, &wanted, 4, &n);
    return n;
}

void start(void) {
    u32 slow = 0, none = 0, eight[2] = {0, 0}, n = 9;
    Bytes name = {sizeof g_name - 2, sizeof g_name, g_name};
    Object o = {sizeof o, 0, &name, 0x40};
    i32 s = NtAlpcCreatePort(&g_port, &o, 0);
    if (s) say("create: %x\n", s);
    s = NtAlpcQueryInformation(g_port, 11, &none, 4, &n);
    say("none promised: %x, %d bytes; another size: %x, no such class: %x\n", s, n, NtAlpcQueryInformation(g_port, 11, eight, 8, 0),
        NtAlpcQueryInformation(g_port, 99, eight, 8, 0));
    // An answer to nobody counts, too, if it is marked.
    HANDLE t = CreateThread(0, 0, waits, (void*)2, 0, 0);
    Message m = {4, sizeof m, 0};
    m.id = 0x7FFFFFF0;
    for (int i = 0; i < 3; ++i) NtAlpcSendWaitReceivePort(g_port, SENT, &m, 0, 0, 0, 0, 0);
    NtAlpcSendWaitReceivePort(g_port, SENT | MARKED, &m, 0, 0, 0, 0, 0);
    s = (i32)WaitForSingleObject(t, 300);
    NtAlpcSendWaitReceivePort(g_port, SENT | MARKED, &m, 0, 0, 0, 0, 0);
    say("two promised, one came: %x", s);
    s = (i32)WaitForSingleObject(t, 5000);
    say("; both: %x, %x\n", s, g_result);
    NtClose(g_port);
    const u16* line = GetCommandLineW();
    while (*line) ++line;
    if (line[-1] == '!') {  // by hand: what never comes. The wait has to end
        NtAlpcCreatePort(&g_port, &o, 0);
        const u32 before = GetTickCount();
        waits((void*)1);
        say("never: %x after %d s\n", g_result, (GetTickCount() - before) / 1000);
        NtClose(g_port);
    }

    for (u32 i = 0; i < CLIENTS; ++i) {
        g_go[i] = CreateEventW(0, 0, 0, 0), g_done[i] = CreateEventW(0, 0, 0, 0);
        CreateThread(0, 0, client, (void*)(Size)i, 0, 0);
    }
    for (u32 round = 0; round < ROUNDS && g_wrong < 8; ++round) slow += one_round() > 1000;
    say("%d answers promised, %d received, %d lost", ROUNDS * CLIENTS, g_received, g_lost);
    if (g_lost) say(", the first with %x", g_first);
    say("\nclosing took more than a second: %d times\n", slow);
    ExitProcess(g_wrong || g_lost || slow);
}
