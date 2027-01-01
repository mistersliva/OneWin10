// CoreMessaging between threads: work that one thread leaves in the message session of another. Once for a thread
// that waits in the session's own loop, and once back and forth with a thread that waits for window messages, as
// every thread with a user interface does.
//
// Not by way of its DispatcherQueue: in this build that one skips work whose object has, by chance, something else
// than 0 in a field that it never sets ("cancelled", +a0), see docs/research/08-input.md.
// link: kernelbase.dll coremessaging.dll minuser.dll
#include "test.h"

typedef struct Session { void** f; } Session;
typedef struct { HANDLE window; u32 message; u64 wp; i64 lp; u32 time; i32 x, y; } Message;

IMPORT i32 CoreUICreate(Session**);  // for the thread that calls it
IMPORT int GetMessageW(Message*, HANDLE, u32, u32);
IMPORT i64 DispatchMessageW(const Message*);
IMPORT int PostThreadMessageW(u32, u32, u64, i64);
IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT u32 GetCurrentThreadId(void);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT int SetEvent(HANDLE);
IMPORT u32 WaitForSingleObject(HANDLE, u32);

enum { ROUNDS = 1000, DONE = 0x401, PRIORITY = 3 };

static Session *g_main, *g_other;
static u32 g_main_id;
static HANDLE g_ready, g_all;
static volatile u32 g_ran, g_in_order, g_there, g_back;

static i32 leave(Session* s, i32 (*work)(void*), u64 what) {
    return ((i32 (*)(Session*, i32 (*)(void*), u64, u32))s->f[16])(s, work, what, PRIORITY);
}
static i32 run(Session* s) { return ((i32 (*)(Session*))s->f[28])(s); }

static i32 numbered(void* n) {
    if ((u32)(u64)n == g_ran && GetCurrentThreadId() != g_main_id) ++g_in_order;
    if (++g_ran == ROUNDS) SetEvent(g_all);
    return 0;
}
static i32 back(void* n);
static i32 there(void* n) {
    if (GetCurrentThreadId() != g_main_id) ++g_there;
    return leave(g_main, back, (u64)n);
}
static i32 back(void* n) {
    if (GetCurrentThreadId() == g_main_id) ++g_back;
    if ((u64)n < ROUNDS) return leave(g_other, there, (u64)n + 1);
    PostThreadMessageW(g_main_id, DONE, 0, 0);
    return 0;
}

static u32 other(void* unused) {
    (void)unused;
    i32 r = CoreUICreate(&g_other);
    if (r) say("the other thread's session: %x\n", r);
    SetEvent(g_ready);
    if (!r) say("the loop ended: %x\n", run(g_other));
    return 0;
}

void start(void) {
    g_main_id = GetCurrentThreadId();
    g_ready = CreateEventW(0, 0, 0, 0);
    g_all = CreateEventW(0, 0, 0, 0);
    CreateThread(0, 0, other, 0, 0, 0);
    WaitForSingleObject(g_ready, 0xFFFFFFFF);
    if (!g_other) ExitProcess(1);
    u32 t = GetTickCount(), taken = 0;
    for (u32 i = 0; i < ROUNDS; ++i) taken += leave(g_other, numbered, i) == 0;
    u32 waited = WaitForSingleObject(g_all, 5000);
    say("%d left, waited: %x, %d done there in order, %d ms\n", taken, waited, g_in_order, GetTickCount() - t);

    i32 r = CoreUICreate(&g_main);
    if (r) say("this thread's session: %x\n", r);
    t = GetTickCount();
    r = leave(g_other, there, 1);
    if (r) say("not taken: %x\n", r);
    for (Message m; !r && GetMessageW(&m, 0, 0, 0) > 0 && m.message != DONE;) DispatchMessageW(&m);
    say("there %d times, back %d times, %d ms\n", g_there, g_back, GetTickCount() - t);
    ExitProcess(0);
}
