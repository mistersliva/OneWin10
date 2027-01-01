// What a wait is worth: an event that is set lets go all who wait for it at that moment, also when it is reset
// before they have run. services.exe relies on it: several of its threads wait for the same event, and each resets it.
// link: kernelbase.dll
#include "test.h"

IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT HANDLE CreateWaitableTimerW(void*, int, const u16*);
IMPORT int SetWaitableTimer(HANDLE, const i64*, i32, void*, void*, int);
IMPORT int SetEvent(HANDLE);
IMPORT int ResetEvent(HANDLE);
IMPORT int PulseEvent(HANDLE);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT u32 WaitForMultipleObjects(u32, const HANDLE*, int, u32);
IMPORT HANDLE CreateThreadpoolWait(void (*)(void*, void*, void*, u32), void*, void*);
IMPORT void SetThreadpoolWait(HANDLE, HANDLE, void*);
IMPORT void WaitForThreadpoolWaitCallbacks(HANDLE, int);
IMPORT void Sleep(u32);

enum { kThreads = 6, kTimes = 50 };
#pragma clang diagnostic ignored "-Wincompatible-pointer-types"
static HANDLE g_event, g_other;
static volatile i32 g_ready, g_released;

static u32 one(void* of_two) {
    HANDLE both[2] = {g_other, g_event};
    __atomic_add_fetch(&g_ready, 1, __ATOMIC_SEQ_CST);
    u32 r = of_two ? WaitForMultipleObjects(2, both, 0, 2000) : WaitForSingleObject(g_event, 2000);
    if (r == (of_two ? 1u : 0u)) __atomic_add_fetch(&g_released, 1, __ATOMIC_SEQ_CST);
    return 0;
}

static void on_pool(void* a, void* b, void* c, u32 result) {
    (void)a, (void)b, (void)c;
    if (result == 0) __atomic_add_fetch(&g_released, 1, __ATOMIC_SEQ_CST);
}

static void set_and_reset(void) {
    SetEvent(g_event);
    ResetEvent(g_event);
}
static void pulse(void) { PulseEvent(g_event); }

// How many of those that waited were let go.
static void threads(const char* what, void (*signal)(void)) {
    HANDLE t[kThreads];
    g_released = 0;
    for (int n = 0; n < kTimes; ++n) {
        g_ready = 0;
        for (int i = 0; i < kThreads; ++i) t[i] = CreateThread(0, 0, one, (void*)(u64)(i & 1), 0, 0);
        while (g_ready < kThreads) Sleep(0);
        Sleep(3);  // they are in the wait
        signal();
        WaitForMultipleObjects(kThreads, t, 1, 5000);
    }
    say("  %s: %d of %d\n", what, g_released, kThreads * kTimes);
}

static void pool(void) {
    HANDLE w = CreateThreadpoolWait(on_pool, 0, 0);
    g_released = 0;
    for (int n = 0; n < kTimes; ++n) {
        SetThreadpoolWait(w, g_event, 0);
        Sleep(3);
        set_and_reset();
        for (int i = 0; i < 100 && g_released <= n; ++i) Sleep(1);
        SetThreadpoolWait(w, 0, 0);
        WaitForThreadpoolWaitCallbacks(w, 1);
    }
    say("  thread pool: %d of %d\n", g_released, kTimes);
}

void start(void) {
    g_other = CreateEventW(0, 1, 0, 0);
    for (int named = 0; named < 2; ++named) {
        g_event = CreateEventW(0, 1, 0, named ? L"Local\\WaitTest" : 0);
        say(named ? "an event with a name\n" : "an event\n");
        threads("set and reset", set_and_reset);
        threads("pulse", pulse);
        pool();
        say("  afterwards: %x\n", WaitForSingleObject(g_event, 0));
        g_released = 0;
        g_ready = 0;
        SetEvent(g_event), ResetEvent(g_event);
        HANDLE late = CreateThread(0, 0, one, 0, 0, 0);
        say("  who comes later is let go: %d\n", WaitForSingleObject(late, 100) == 0);
        SetEvent(g_event);
        WaitForSingleObject(late, 1000);
    }
    ExitProcess(0);
}
