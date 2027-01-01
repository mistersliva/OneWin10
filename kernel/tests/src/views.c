// Memory that goes along with ALPC messages (data views), between two processes: rpcrt4 sends every call that way that is
// too large for a message. Built for ARM64 and, as arm32/views32.c, for ARM32; both ask a server of either kind. The
// kernel has the views above 4 GB, and wow64.dll hands a 32-bit program the lower half of an address.
// The receiver takes address and size for true, also when it is lsass.exe: what is wrong with them has to end here.
// link: kernelbase.dll ntdll.dll
#include "test.h"
typedef __UINTPTR_TYPE__ uptr;
typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 length; HANDLE root; String* name; u32 attributes; void *sd, *qos; } ObjectAttributes;
typedef struct { u32 flags, qos[3]; uptr max_message, bandwidth, pool, max_section, max_view, max_sections; u32 dup, pad; } PortAttributes;
typedef struct { u16 data, total, type, info; uptr pid, tid; u32 id; uptr callback; u32 kind, n; u64 at; } Message;
typedef struct { u32 allocated, valid, flags; HANDLE section; u8* base; uptr size; } View;  // ALPC_MESSAGE_ATTRIBUTES with one of them
typedef struct { u32 size; u16 *reserved, *desktop, *title; u32 x[8]; u16 show, cb; void* r2; HANDLE in, out, err; } Startup;
typedef struct { HANDLE process, thread; u32 pid, tid; } ProcessInfo;
typedef struct { u32 size; uptr commit, limit, peak, physical, available, cache, kernel, paged, nonpaged, page; u32 handles, processes, threads; } Memory;
IMPORT i32 NtAlpcCreatePort(HANDLE*, ObjectAttributes*, PortAttributes*);
IMPORT i32 NtAlpcConnectPort(HANDLE*, String*, ObjectAttributes*, PortAttributes*, u32, void*, void*, uptr*, void*, void*, i64*);
IMPORT i32 NtAlpcAcceptConnectPort(HANDLE*, HANDLE, u32, void*, PortAttributes*, void*, Message*, void*, u32);
IMPORT i32 NtAlpcSendWaitReceivePort(HANDLE, u32, Message*, void*, Message*, uptr*, void*, i64*);
IMPORT i32 NtAlpcCreatePortSection(HANDLE, u32, HANDLE, uptr, HANDLE*, uptr*);
IMPORT i32 NtAlpcCreateSectionView(HANDLE, u32, void*);
IMPORT i32 NtAlpcDeleteSectionView(HANDLE, u32, void*);
IMPORT i32 NtClose(HANDLE);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, Startup*, ProcessInfo*);
IMPORT int TerminateProcess(HANDLE, u32);
IMPORT int ReadProcessMemory(HANDLE, const void*, void*, uptr, uptr*);
IMPORT int K32GetPerformanceInfo(Memory*, u32);
IMPORT u16* GetCommandLineW(void);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT void* VirtualAlloc(void*, uptr, u32, u32);
IMPORT void* CreateEventW(void*, int, int, const u16*);
IMPORT int SetEvent(HANDLE);
IMPORT void Sleep(u32);

enum { VIEW = 0x40000000, PAGE = 4096, MB = 1 << 20, ROUNDS = 10000 };
enum { SENT = 0x10000, REQUEST = 0x20000 };               // no answer will come; one is waited for
enum { DONE_WITH_YOURS = 0x10000, MINE_GOES = 0x20000 };  // in a view's flags
enum { CHECK, QUICK, BACK, OWN, COUNT, YOURS, END };      // what the server is asked
enum { RIGHT, NO_VIEW, NOTHING_THERE, OTHER_DATA };       // and says
static const char* const words[] = {"the right data", "no view", "an address where nothing is", "other data"};
static u16 g_name[] = L"\\RPC Control\\pnt-views-0";
static HANDLE g_port, g_section;

static Message message(u32 kind, u32 n) {
    Message m = {sizeof m - __builtin_offsetof(Message, kind), sizeof m};
    m.kind = kind, m.n = n;
    return m;
}
static u8 at(uptr i, u32 n) { return (u8)(i * 7 + (i >> 12) + n); }
static void fill(u8* p, uptr size, u32 n) { for (uptr i = 0; i < size; ++i) p[i] = at(i, n); }

static u32 look(const View* v, u32 n) {
    static u8 page[PAGE];
    if (!(v->valid & VIEW)) return NO_VIEW;
    for (uptr i = 0; i < v->size; i += PAGE) {
        const u8* p = v->base + i;
        uptr got = 0;
        // ReadProcessMemory does not fault. It does not know the kernel's own memory, which is above 4 GB.
        if (ReadProcessMemory((HANDLE)-1, p, page, PAGE, &got)) p = page;
        else if (!((u64)(uptr)p >> 32)) return NOTHING_THERE;
        for (u32 k = 0; k < PAGE; ++k) if (p[k] != at(i + k, n)) return OTHER_DATA;
    }
    return RIGHT;
}
static View make(HANDLE port, uptr size, i32* status) {
    View v = {VIEW, VIEW, 0, g_section, 0, size};
    *status = NtAlpcCreateSectionView(port, 0, &v.flags);
    return v;
}
static void section(HANDLE port) {
    uptr real = 0;
    NtAlpcCreatePortSection(port, 0, 0, 64 * MB, &g_section, &real);
}

static void serve(void) {
    String name = {sizeof g_name - 2, sizeof g_name, g_name};
    ObjectAttributes oa = {sizeof oa, 0, &name, 0x40};
    PortAttributes pa = {0, {12, 2, 1}, 0x200, 0, 0x100000, 64 * MB, 64 * MB, 0x7FFFFFFF};
    i32 s = NtAlpcCreatePort(&g_port, &oa, &pa);
    if (s) say("the server's port: %x\n", s);
    u32 requests = 0;
    HANDLE there = 0;
    for (;;) {
        union { Message m; u8 room[0x200]; } in;
        uptr room = sizeof in;
        View got = {VIEW, 0};
        if ((s = NtAlpcSendWaitReceivePort(g_port, 0, 0, 0, &in.m, &room, &got, 0))) { say("the server receives: %x\n", s); ExitProcess(1); }
        const u32 type = in.m.type & 0xFF;
        if (type == 10) {
            HANDLE other;  // the client that is killed asks nothing
            NtAlpcAcceptConnectPort(there ? &other : &there, g_port, 0, 0, 0, 0, &in.m, 0, 1);
            if (!g_section) section(there);
            continue;
        }
        if (type != 1) continue;  // somebody has gone
        Message out = message(RIGHT, 0);
        View back = {VIEW, 0};
        out.id = in.m.id;
        const u32 n = in.m.n;
        ++requests;
        switch (in.m.kind) {
            case CHECK: out.kind = look(&got, n); break;
            case QUICK: out.kind = !(got.valid & VIEW) ? NO_VIEW : got.base[0] == (u8)n && got.base[got.size - 1] == (u8)~n ? RIGHT : OTHER_DATA; break;
            case BACK:
                out.kind = look(&got, n);
                if (out.kind != RIGHT) break;
                fill(got.base, got.size, n + 1);
                back = got, back.valid = VIEW, back.flags = DONE_WITH_YOURS;
                break;
            case OWN:
                back = make(there, n, &s);
                if (s) { back.valid = 0, out.kind = NO_VIEW, out.n = (u32)s; break; }
                fill(back.base, back.size, n), back.flags = MINE_GOES;
                break;
            case COUNT: out.n = --requests, requests = 0; break;
            case YOURS:  // the address of one that is not sent
                back = make(there, MB, &s), out.at = (u64)(uptr)back.base, back.valid = 0;
                break;
        }
        if (got.valid & VIEW && back.base != got.base) NtAlpcDeleteSectionView(there, 0, got.base);
        s = NtAlpcSendWaitReceivePort(there, SENT, &out, back.valid ? &back : 0, 0, 0, 0, 0);
        if (s) say("the server answers: %x\n", s);
        if (in.m.kind == END) ExitProcess(0);
    }
}

static HANDLE run(const u16* program, const u16* what) {
    static u16 line[64];
    u32 n = 0;
    for (const u16* p = program; *p;) line[n++] = *p++;
    line[n++] = ' ';
    for (const u16* p = what; *p;) line[n++] = *p++;
    line[n++] = ' ', line[n++] = g_name[sizeof g_name / 2 - 2], line[n] = 0;
    Startup su = {sizeof su};
    ProcessInfo pi = {0};
    if (!CreateProcessW(0, line, 0, 0, 1, 0, 0, 0, &su, &pi)) say("%S does not start: %d\n", program, GetLastError());
    return pi.process;
}
static HANDLE connect(void) {
    String name = {sizeof g_name - 2, sizeof g_name, g_name};
    PortAttributes pa = {0, {12, 2, 1}, 0x200, 0, 0x100000, 64 * MB, 64 * MB, 0x7FFFFFFF};
    HANDLE port = 0;
    i32 s = 0;
    for (int i = 0; i < 100; ++i, Sleep(50))
        if (!(s = NtAlpcConnectPort(&port, &name, 0, &pa, REQUEST, 0, 0, 0, 0, 0, 0))) return port;
    say("no connection: %x\n", s);
    ExitProcess(1);
    return 0;
}
static i32 ask(HANDLE port, Message* m, View* with, View* back) {
    union { Message m; u8 room[0x200]; } in;
    uptr room = sizeof in;
    View none = {VIEW, 0};
    i32 s = NtAlpcSendWaitReceivePort(port, REQUEST, m, with, &in.m, &room, back ? back : &none, 0);
    if (!s) *m = in.m;
    return s;
}

static i64 paged(void) {  // what the kernel uses of its memory, in KB
    Memory m = {sizeof m};
    K32GetPerformanceInfo(&m, sizeof m);
    return (i64)m.paged * 4;
}
static void compare(const char* what, i64 before) {
    i64 more = 0;
    for (int i = 0; i < 30 && (more = paged() - before) > 64; ++i) Sleep(100);
    if (!before) say("%s: the kernel does not say how much memory it uses\n", what);
    else if (more > 64) say("%s: %d KB MORE IN USE\n", what, (i32)more);
    else say("%s: the memory is back\n", what);
}

static void one(HANDLE port, uptr size) {
    i32 s;
    View v = make(port, size, &s);
    u8 c;
    uptr got;
    const int there = ReadProcessMemory((HANDLE)-1, v.base, &c, 1, &got) || (u64)(uptr)v.base >> 32;
    say("a view of %d KB: %x, memory is there: %d\n", (u32)(size >> 10), s, there);
    // What a program can have at a cut address: memory of its own. It fills that and sends it, and all looks well to it.
    for (int i = 0; !there && i < 3; ++i) make(port, 16 * MB, &s);  // further up, where the program has room
    for (int i = 0; !there && i < 60; ++i, v = make(port, size, &s))
        if (VirtualAlloc((void*)((uptr)v.base & ~(uptr)0xFFFF), v.size + 0x10000, 0x3000, 4)) { say("own memory at its address\n"); break; }
    fill(v.base, v.size, 1);
    Message m = message(CHECK, 1);
    s = ask(port, &m, &v, 0);
    say("the server gets: %x, %s\n", s, s ? "nothing" : words[m.kind]);
    if (s || m.kind != RIGHT) return;
    View back = {VIEW, 0};
    m = message(BACK, 1), s = ask(port, &m, &v, &back);
    say("the same one back: %x, %s", s, s ? "nothing" : words[look(&back, 2)]);
    say(", ours too: %s", words[look(&v, 2)]);
    const i32 first = NtAlpcDeleteSectionView(port, 0, back.base), second = NtAlpcDeleteSectionView(port, 0, v.base);
    say(", deleted twice: %x %x, a third time: %x\n", first, second, NtAlpcDeleteSectionView(port, 0, v.base));
    m = message(OWN, (u32)size), s = ask(port, &m, 0, &back);
    say("one of the server's: %x, %s\n", s, s ? "nothing" : words[look(&back, (u32)size)]);
    NtAlpcDeleteSectionView(port, 0, back.base);
}

static void forged(HANDLE port) {
    i32 s;
    View v = make(port, 256 << 10, &s), f = v;
    Message m = message(COUNT, 0);
    ask(port, &m, 0, 0);
    m = message(YOURS, 0), ask(port, &m, 0, 0);
    const u64 other = m.at;
#define TRY(what, ...) f = v; __VA_ARGS__; m = message(QUICK, 0); say("  %s: %x\n", what, ask(port, &m, &f, 0))
    say("what is not sent:\n");
    TRY("an address inside the view", f.base += 0x10000, f.size -= 0x10000);
    TRY("nothing there", f.base = (u8*)0x7770000);
    TRY("memory of the program", f.base = VirtualAlloc(0, f.size, 0x3000, 4));
    TRY("a view of the server", f.base = (u8*)(uptr)other);
    TRY("a page too much", f.size += PAGE);
    TRY("nearly 4 GB", f.size = 0xFFFFF000);
    TRY("a view that is deleted", f = make(port, 64 << 10, &s), NtAlpcDeleteSectionView(port, 0, f.base));
    m = message(QUICK, 0), m.data = 0x180;
    say("  more data than message: %x\n", ask(port, &m, 0, 0));
    m = message(COUNT, 0), ask(port, &m, 0, 0);
    say("the server got %d of them, one of them the question for its view\n", m.n);
    NtAlpcDeleteSectionView(port, 0, v.base);
}

static u32 rounds(HANDLE port, u32 count) {
    u32 wrong = 0;
    for (u32 i = 0; i < count; ++i) {
        i32 s;
        View v = make(port, 256 << 10, &s);
        if (s) { if (++wrong <= 3) say("round %d: no view: %x\n", i, s); continue; }
        v.base[0] = (u8)i, v.base[v.size - 1] = (u8)~i;
        if (i & 1) v.flags = MINE_GOES;
        Message m = message(QUICK, i);
        s = ask(port, &m, &v, 0);
        if ((s || m.kind != RIGHT) && ++wrong <= 3) say("round %d: %x, %s\n", i, s, words[m.kind & 3]);
        if (!(i & 1)) NtAlpcDeleteSectionView(port, 0, v.base);
    }
    return wrong;
}

static HANDLE event(void) { return CreateEventW(0, 0, 0, L"pnt-views"); }
static void hold(void) {  // until it is ended
    HANDLE port = connect();
    section(port);
    i32 s;
    for (int i = 0; i < 32; ++i) make(port, MB, &s)  .base[0] = 1;
    SetEvent(event());
    Sleep(60000);
}

static void too_many(HANDLE port) {
    static u8* all[256];
    i32 s = 0;
    u32 n = 0;
    while (n < 256) {
        View v = make(port, 16 * MB, &s);
        if (s) break;
        all[n++] = v.base;
    }
    say("views of 16 MB until %x: %s\n", s, n ? "some" : "none");
    Message m = message(OWN, 128 << 10);
    View back = {VIEW, 0};
    s = ask(port, &m, 0, &back);
    say("the server can still make one: %x, %s\n", s, s ? "nothing" : words[look(&back, 128 << 10)]);
    if (back.valid & VIEW) NtAlpcDeleteSectionView(port, 0, back.base);
    while (n) NtAlpcDeleteSectionView(port, 0, all[--n]);
    say("then %d of 100 calls went wrong\n", rounds(port, 100));
}

static void with(const u16* program, const u16* self) {
    say("--- with %S\n", program);
    ++g_name[sizeof g_name / 2 - 2];
    HANDLE server = run(program, L"serve"), port = connect();
    section(port);
    one(port, 68 << 10);
    one(port, 2 * MB);
    forged(port);
    rounds(port, 10);
    i64 before = paged();
    say("%d calls: %d went wrong\n", ROUNDS, rounds(port, ROUNDS));
    compare("after them", before);
    HANDLE ready = event(), other = run(self, L"hold");
    if (WaitForSingleObject(ready, 20000)) say("the other client does not come\n");
    say("another client has 32 views: %d", paged() - before >= 32 << 10);
    TerminateProcess(other, 5), WaitForSingleObject(other, 10000);
    compare(", after its end", before);
    too_many(port);
    Message m = message(END, 0);
    ask(port, &m, 0, 0);
    say("the server ends: %x\n", WaitForSingleObject(server, 10000));
}

void start(void) {
    const u16* line = GetCommandLineW();
    const u16* what = 0;
    for (; *line; ++line) if (*line == ' ' && line[1] && line[1] != ' ' && !what) what = line + 1;
    if (what && (*what == 's' || *what == 'h')) {
        g_name[sizeof g_name / 2 - 2] = line[-1];
        if (*what == 's') serve();
        hold();
    }
    if (sizeof(void*) == 4) g_name[sizeof g_name / 2 - 2] = '5';
    const u16* self = sizeof(void*) == 4 ? L"C:\\t\\views32.exe" : L"C:\\t\\views.exe";
    with(L"C:\\t\\views.exe", self);
    with(L"C:\\t\\views32.exe", self);
    ExitProcess(0);
}
