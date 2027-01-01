// A trace session, a provider in another process, and a reader (src/nt/trace.cpp), through Windows' own functions for it.
//   The child writes before anybody reads, then goes by what the session wants, and hears when that changes and ends.
//   Beside that, what programs say to each other over the same way: MMDevAPI.dll tells of sound devices so.
// link: kernelbase.dll sechost.dll ntdll.dll
#include "test.h"

typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;
typedef struct { u16 id; u8 version, channel, level, opcode; u16 task; u64 keyword; } Descriptor;
typedef struct { const void* at; u32 size, reserved; } Data;
typedef struct {
    u32 size, provider;
    u64 session;
    i64 time;
    GUID guid;
    u32 clock, flags;
    u32 buffer, least, most, file_size, mode, flush, enable, age, buffers, free, lost, written, log_lost, real_time_lost;
    u64 thread;
    u32 file_at, name_at;
    u16 name[64];
} Properties;
typedef struct {
    u16 size, type, flags, property;
    u32 tid, pid;
    i64 time;
    GUID provider;
    Descriptor what;
    u64 processor_time;
    GUID activity;
    u32 buffer;
    u16 extended, length;
    void *extended_data, *data, *context;
} Record;
typedef struct {
    const u16 *file, *name;
    i64 time;
    u32 buffers, mode;
    u8 event[0x58], header[0x118];
    void* on_buffer;
    u32 size, filled, lost, reserved;
    void (*on_event)(Record*);
    u32 kernel;
    void* context;
} Trace;
_Static_assert(sizeof(Properties) == 0x78 + 128 && sizeof(Record) == 0x70 && sizeof(Trace) == 0x1C0, "layouts");

IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT int SetEvent(HANDLE);
IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT u32 StartTraceW(u64*, const u16*, Properties*);
IMPORT u32 ControlTraceW(u64, const u16*, Properties*, u32);
IMPORT u32 EnableTraceEx2(u64, const GUID*, u32, u8, u64, u64, u32, void*);
IMPORT u64 OpenTraceW(Trace*);
IMPORT u32 ProcessTrace(u64*, u32, i64*, i64*);
IMPORT u32 CloseTrace(u64);
IMPORT u32 EtwEventRegister(const GUID*, void (*)(const GUID*, u32, u8, u64, u64, void*, void*), void*, u64*);
IMPORT u32 EtwEventWrite(u64, const Descriptor*, u32, const Data*);
IMPORT u32 EtwEventUnregister(u64);
IMPORT u8 EtwEventEnabled(u64, const Descriptor*);
typedef struct { u32 type, size, offset, reply, timeout, told; u64 registration; u32 to, from; GUID to_whom, by; char text[8]; } Message;
_Static_assert(sizeof(Message) == 0x50, "layout");
IMPORT u32 EtwNotificationRegister(const GUID*, u32, u32 (*)(const Message*, void*), void*, u64*);
IMPORT u32 EtwNotificationUnregister(u64, void**);
IMPORT u32 EtwSendNotification(Message*, u32, void*, u32*, u32*);

static const GUID kProvider = {0x504e5431, 1, 2, {3, 4, 5, 6, 7, 8, 9, 10}};
static const GUID kListener = {0x504e5432, 1, 2, {3, 4, 5, 6, 7, 8, 9, 10}};
static const u16 kName[] = L"PntTestSession";
static HANDLE g_step[4];  // 0: the child has written, 1: write again, 2: written again, 3: it has heard of the end
static HANDLE g_told, g_seen;

// ---- the provider --------------------------------------------------------------------------

static volatile u32 g_on;
static void enabled(const GUID* source, u32 how, u8 level, u64 any, u64 all, void* filter, void* context) {
    say("  child: told %d, level %d, keywords %x/%x\n", how, level, (u32)any, (u32)all);
    g_on = how;
    SetEvent(g_told);
}
static void write(u64 provider, u16 id, u8 level, u64 keyword, const char* text) {
    Descriptor d = {id, 0, 0, level, 0, 0, keyword};
    Data data = {text, 0, 0};
    while (text[data.size]) ++data.size;
    int wanted = EtwEventEnabled(provider, &d);
    say("  child: event %d, level %d, keyword %x: %s, %d\n", id, level, (u32)keyword, wanted ? "wanted" : "not wanted",
        EtwEventWrite(provider, &d, 1, &data));
}
static Message g_message;
static HANDLE g_heard;
static u32 heard(const Message* m, void* context) {
    g_message = *m;
    SetEvent(context);
    return 0;
}
static void child(void) {
    u64 p = 0, listener = 0;
    g_told = CreateEventW(0, 0, 0, 0);
    g_heard = CreateEventW(0, 0, 0, 0);
    say("  child: listen %d\n", EtwNotificationRegister(&kListener, 6, heard, g_heard, &listener));
    say("  child: register %d\n", EtwEventRegister(&kProvider, enabled, 0, &p));
    if (!g_on) WaitForSingleObject(g_told, 3000);
    write(p, 1, 4, 1, "one");
    write(p, 2, 5, 1, "a level too high");
    write(p, 3, 4, 2, "another keyword");
    write(p, 4, 0, 0, "four");
    WaitForSingleObject(g_told, 0);
    SetEvent(g_step[0]);
    WaitForSingleObject(g_told, 5000);
    WaitForSingleObject(g_step[1], 5000);
    if (WaitForSingleObject(g_heard, 3000)) say("  child: NO MESSAGE CAME\n");
    else say("  child: a message of type %d, %d bytes: '%s'\n", g_message.type, g_message.size, g_message.text);
    say("  child: listen no more %d\n", EtwNotificationUnregister(listener, 0));
    write(p, 5, 5, 2, "five");
    write(p, 6, 4, 1, "the first keyword");
    SetEvent(g_step[2]);
    WaitForSingleObject(g_told, 5000);
    write(p, 7, 1, 2, "after the end");
    say("  child: unregister %d\n", EtwEventUnregister(p));
    SetEvent(g_step[3]);
    ExitProcess(0);
}

// ---- the reader ----------------------------------------------------------------------------

// What it reads is said when the child is silent, so that the order is always the same.
static u32 g_child, g_said;
static volatile u32 g_events;
static struct { Descriptor what; u32 pid; char text[32]; } g_read[8];
static void on_event(Record* r) {
    char* text = g_read[g_events & 7].text;
    int n = 0;
    if (r->provider.a != kProvider.a) return;  // the first is about the session itself
    for (; n < r->length && n < 31; ++n) text[n] = ((char*)r->data)[n];
    text[n] = 0;
    g_read[g_events & 7].what = r->what;
    g_read[g_events & 7].pid = r->pid;
    ++g_events;
    SetEvent(g_seen);
}
static volatile u32 g_result = ~0u;
static u32 reader(void* trace) { return g_result = ProcessTrace((u64*)trace, 1, 0, 0); }
static void wait_for(u32 events) {
    while (g_events < events && !WaitForSingleObject(g_seen, 5000)) {}
    for (; g_said < g_events; ++g_said)
        say("read: event %d, level %d, keyword %x, '%s', from %s\n", g_read[g_said].what.id, g_read[g_said].what.level,
            (u32)g_read[g_said].what.keyword, g_read[g_said].text, g_read[g_said].pid == g_child ? "the child" : "somebody else");
    if (g_events < events) say("no more events came\n");
}
static Properties blank(void) {
    Properties p = {0};
    p.size = sizeof p, p.flags = 0x20000, p.clock = 1, p.mode = 0x100 /* real time */, p.name_at = 0x78;
    return p;
}

void start(void) {
    static u16 self[260];
    const u16* line = GetCommandLineW();
    static const u16* const names[4] = {L"PntTrace0", L"PntTrace1", L"PntTrace2", L"PntTrace3"};
    for (int i = 0; i < 4; ++i) g_step[i] = CreateEventW(0, 0, 0, names[i]);
    for (; *line; ++line)
        if (line[0] == ' ' && line[1] == 'c' && line[2] == 'h') child();

    u64 session = 0, other = 0;
    Properties p = blank(), q = blank();
    say("query before: %d\n", ControlTraceW(0, kName, &q, 0));
    say("start: %d\n", StartTraceW(&session, kName, &p));
    q = blank();
    say("start again: %d\n", StartTraceW(&other, kName, &q));
    q = blank();
    say("query: %d, ", ControlTraceW(session, 0, &q, 0));
    say("name '%S', the same session: %s\n", q.name, q.session == session ? "yes" : "no");
    say("enable: %d\n", EnableTraceEx2(session, &kProvider, 1, 4, 1, 0, 0, 0));

    STARTUP s = {sizeof s};
    STARTED c = {0};
    u16 how[] = L"trace child";
    GetModuleFileNameW(0, self, 260);
    if (!CreateProcessW(self, how, 0, 0, 1, 0, 0, 0, &s, &c)) say("CreateProcess: error %d\n", GetLastError());
    g_child = c.pid;
    WaitForSingleObject(g_step[0], 5000);

    g_seen = CreateEventW(0, 0, 0, 0);
    Trace t = {0};
    t.name = kName, t.mode = 0x10000100, t.on_event = on_event;  // real time, records
    u64 trace = OpenTraceW(&t);
    say("open: %s\n", trace == ~0ull ? "failed" : "done");
    HANDLE thread = CreateThread(0, 0, reader, &trace, 0, 0);
    wait_for(2);
    u32 e = EnableTraceEx2(session, &kProvider, 1, 5, 2, 0, 0, 0);
    Message m = {6, sizeof m, 0x48, 0, 0, 0, 0, 0, 0, kListener, {0}, "hello"}, unheard = m;
    unheard.to_whom.d[7] = 0;
    const u32 sent = EtwSendNotification(&m, 0, 0, 0, 0), alone = EtwSendNotification(&unheard, 0, 0, 0, 0);
    SetEvent(g_step[1]);
    WaitForSingleObject(g_step[2], 5000);
    say("enable for others: %d\n", e);
    say("send: %d, to %d; to nobody: %d, to %d\n", sent, m.told, alone, unheard.told);
    wait_for(3);
    p = blank();
    e = ControlTraceW(session, 0, &p, 1);
    WaitForSingleObject(g_step[3], 5000);
    WaitForSingleObject(c.process, 5000);
    say("stop: %d, events lost: %d\n", e, p.lost);
    if (WaitForSingleObject(thread, 5000)) say("ProcessTrace does not come back\n");
    say("ProcessTrace: %d\n", g_result);
    say("close: %d\n", CloseTrace(trace));
    q = blank();
    say("query after: %d\n", ControlTraceW(0, kName, &q, 0));
    ExitProcess(0);
}
