// Window messages between threads: posted, sent, sent back while the sender waits, to a thread without a window, and
// what wakes up a thread that waits for messages and for events. Between processes MinUser.dll has no messages, for
// it looks for windows and threads only in the process; what they know of each other's windows is the number, the
// thread and the process, if the class is one for the whole system. That goes through CoreMessaging.
// link: kernelbase.dll minuser.dll sechost.dll
#include "test.h"

typedef i64 (*Proc)(HANDLE, u32, u64, i64);
typedef struct { u32 size, style; Proc proc; i32 extra, window_extra; HANDLE instance, icon, cursor, brush; const u16 *menu, *name; HANDLE small; } Class;
typedef struct { HANDLE window; u32 message; u64 wp; i64 lp; u32 time; i32 x, y; } Message;
typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;

IMPORT u16 RegisterClassExW(const Class*);
IMPORT HANDLE CreateWindowExW(u32, const u16*, const u16*, u32, i32, i32, i32, i32, HANDLE, HANDLE, HANDLE, void*);
IMPORT int SetClassScope(const u16* name, HANDLE instance, u32 scope);  // MinUser.dll only
IMPORT i64 DefWindowProcW(HANDLE, u32, u64, i64);
IMPORT int GetMessageW(Message*, HANDLE, u32, u32);
IMPORT int PeekMessageW(Message*, HANDLE, u32, u32, u32);
IMPORT i64 DispatchMessageW(const Message*);
IMPORT int PostMessageW(HANDLE, u32, u64, i64);
IMPORT int PostThreadMessageW(u32, u32, u64, i64);
IMPORT i64 SendMessageW(HANDLE, u32, u64, i64);
IMPORT u32 GetWindowThreadProcessId(HANDLE, u32*);
IMPORT int DestroyWindow(HANDLE);
IMPORT u32 MsgWaitForMultipleObjectsEx(u32, const HANDLE*, u32, u32, u32);
IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int GetExitCodeProcess(HANDLE, u32*);
IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT u32 GetCurrentThreadId(void);
IMPORT u32 GetCurrentProcessId(void);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT int SetEvent(HANDLE);
IMPORT void Sleep(u32);
IMPORT HANDLE OpenSCManagerW(const u16*, const u16*, u32);
IMPORT HANDLE OpenServiceW(HANDLE, const u16*, u32);
IMPORT int StartServiceW(HANDLE, u32, const u16**);
IMPORT int QueryServiceStatus(HANDLE, u32*);
IMPORT void SetLastError(u32);
IMPORT HANDLE CreateFileMappingW(HANDLE, void*, u32, u32, u32, const u16*);
IMPORT void* MapViewOfFile(HANDLE, u32, u32, u32, u64);
IMPORT int DuplicateHandle(HANDLE, HANDLE, HANDLE, HANDLE*, u32, int, u32);

enum { POSTED = 0x401, DOUBLE, ASK_BACK, SEVEN, TO_THREAD, LAST, COUNT };
enum { ROUNDS = 1000, SYSTEM_WIDE = 2 };

static u32 g_main, g_count, g_done;
static i32 g_posted[2];
static HANDLE g_event;

static i64 proc(HANDLE w, u32 m, u64 wp, i64 lp) {
    switch (m) {
        case POSTED: g_posted[0] = (i32)wp; g_posted[1] = (i32)lp; return 0;
        case DOUBLE: return (i64)wp * 2;
        case ASK_BACK: return SendMessageW((HANDLE)wp, SEVEN, 0, 0) + 1;  // to the one who waits for this
        case SEVEN: return 7;
        case COUNT: ++g_count; return 0;
        case LAST: g_done = 1; return 0;
    }
    return DefWindowProcW(w, m, wp, lp);
}

static HANDLE window(void) {
    Class k = {sizeof k, 0, proc};
    k.name = L"Messages";
    if (RegisterClassExW(&k) && !SetClassScope(k.name, 0, SYSTEM_WIDE)) say("no scope: error %d\n", GetLastError());
    HANDLE w = CreateWindowExW(0, L"Messages", L"", 0, 0, 0, 10, 10, 0, 0, 0, 0);
    if (!w) say("no window: error %d\n", GetLastError());
    return w;
}

static void owner(const char* who, HANDLE w, u32 tid, u32 pid) {
    u32 p = 0, t = GetWindowThreadProcessId(w, &p);
    say("%s: the window is of the %s thread and the %s process\n", who, t == tid ? "right" : "wrong", p == pid ? "right" : "wrong");
}

// What another thread does with the first thread's window.
static void visit(HANDLE to) {
    HANDLE mine = window();
    owner("thread", to, g_main, GetCurrentProcessId());
    say("posting: %d\n", PostMessageW(to, POSTED, 5, -6));
    say("sending: %d\n", (i32)SendMessageW(to, DOUBLE, 21, 0));
    say("sending, and being asked back: %d\n", (i32)SendMessageW(to, ASK_BACK, (u64)mine, 0));
    u32 t = GetTickCount(), sum = 0;
    for (u32 i = 0; i < ROUNDS; ++i) sum += (u32)SendMessageW(to, DOUBLE, i, 0) == 2 * i;
    say("%d of %d answers right, %d ms\n", sum, ROUNDS, GetTickCount() - t);
    for (u32 i = 0; i < ROUNDS; ++i) PostMessageW(to, COUNT, 0, 0);
    PostThreadMessageW(g_main, TO_THREAD, 8, 9);
    DestroyWindow(mine);
    PostMessageW(to, LAST, 0, 0);
}

// The other process: both have a window, and each asks for the other's.
typedef struct { volatile u32 window, tid, pid, asked; } Shared;
static Shared* shared(void) {
    return MapViewOfFile(CreateFileMappingW((HANDLE)-1, 0, 4, 0, 4096, L"messages-test"), 6, 0, 0, 0);
}
static void other_process(void) {
    Shared* s = shared();
    HANDLE theirs = (HANDLE)(u64)s->window, mine = window();
    say("process: %s number\n", mine == theirs ? "the same" : "another");
    owner("process", theirs, s->tid, s->pid);
    SetLastError(0);
    int posted = PostMessageW(theirs, POSTED, 1, 1);
    say("process: posting: %d, error %d\n", posted, GetLastError());
    s->tid = GetCurrentThreadId();
    s->pid = GetCurrentProcessId();
    s->window = (u32)(u64)mine;
    for (int i = 0; i < 100 && !s->asked; ++i) Sleep(50);
    ExitProcess(3);
}

static u32 other_thread(void* to) {
    visit(to);
    return 0;
}

static u32 setter(void* event) {
    Sleep(50);
    SetEvent(event);
    Sleep(50);
    PostThreadMessageW(g_main, TO_THREAD, 1, 0);
    return 0;
}

// Until the visitor has said that it was the last one.
static void serve(void) {
    Message m, thread = {0};
    for (g_done = 0; !g_done && GetMessageW(&m, 0, 0, 0) > 0;) {
        if (m.message == TO_THREAD) thread = m;
        else DispatchMessageW(&m);
    }
    say("  to the thread: %d, %d, window %p\n", (i32)thread.wp, (i32)thread.lp, (u64)thread.window);
    say("  posted: %d, %d, and %d to count\n", g_posted[0], g_posted[1], g_count);
}

// The service that gives out the numbers of windows and ports. Without it each process counts for itself, and windows
// of others cannot be reached.
static int registrar(void) {
    HANDLE service = OpenServiceW(OpenSCManagerW(0, 0, 1), L"CoreMessagingRegistrar", 0x14);  // query, start
    StartServiceW(service, 0, 0);
    u32 status[7] = {0};
    for (int i = 0; i < 100 && status[1] != 4; ++i, Sleep(50))
        if (!QueryServiceStatus(service, status)) return 0;
    return status[1] == 4;
}

void start(void) {
    for (const u16* c = GetCommandLineW(); *c; ++c)
        if (c[0] == ' ' && c[1] == '2' && !c[2]) other_process();
    say("%s", registrar() ? "" : "CoreMessagingRegistrar does not run\n");
    g_main = GetCurrentThreadId();
    HANDLE w = window();
    if (!w) ExitProcess(1);
    CreateThread(0, 0, other_thread, w, 0, 0);
    serve();

    Shared* mem = shared();
    mem->window = (u32)(u64)w;
    mem->tid = g_main;
    mem->pid = GetCurrentProcessId();
    u16 self[260], line[270];
    STARTUP s = {sizeof s};
    STARTED p;
    DuplicateHandle((HANDLE)-1, GetStdHandle((u32)-11), (HANDLE)-1, &s.out, 0, 1, 2);
    s.x[7] = 0x100;  // the handles are here
    int n = 0;
    GetModuleFileNameW(0, self, 260);
    for (const u16* c = self; *c; ++c) line[n++] = *c;
    line[n++] = ' ';
    line[n++] = '2';
    line[n] = 0;
    if (!CreateProcessW(self, line, 0, 0, 1, 0, 0, 0, &s, &p)) {
        say("no second process: error %d\n", GetLastError());
        ExitProcess(1);
    }
    for (int i = 0; i < 100 && mem->window == (u32)(u64)w; ++i) Sleep(50);
    owner("first process", (HANDLE)(u64)mem->window, p.tid, p.pid);
    mem->asked = 1;
    u32 code = 0;
    WaitForSingleObject(p.process, 5000);
    GetExitCodeProcess(p.process, &code);
    say("the other process ended with %d\n", code);

    g_event = CreateEventW(0, 0, 0, 0);
    CreateThread(0, 0, setter, g_event, 0, 0);
    say("waiting for an event or a message: %d", MsgWaitForMultipleObjectsEx(1, &g_event, 5000, 0x4FF, 4));
    say(", then %d", MsgWaitForMultipleObjectsEx(1, &g_event, 5000, 0x4FF, 4));
    Message m;
    say(", message %d", PeekMessageW(&m, 0, 0, 0, 1) ? (i32)m.wp : -1);
    say(", then %x\n", MsgWaitForMultipleObjectsEx(1, &g_event, 100, 0x4FF, 4));
    ExitProcess(0);
}
