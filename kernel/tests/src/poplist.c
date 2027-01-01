// Entries of a lock-free list (SLIST) whose memory is given back at once by the thread that took them, while other threads
// take from the same list. Taking reads an entry that may be gone already; Windows begins again then (trap.cpp, pop_again).
// link: kernelbase.dll ntdll.dll
#include "test.h"

IMPORT void* VirtualAlloc(void*, u64, u32, u32);
IMPORT int VirtualFree(void*, u64, u32);
IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int GetExitCodeThread(HANDLE, u32*);
typedef struct Entry { struct Entry* next; u64 pad; } Entry;
typedef struct __declspec(align(16)) { u64 a, b; } List;
IMPORT void RtlInitializeSListHead(List*);
IMPORT Entry* RtlInterlockedPushEntrySList(List*, Entry*);
IMPORT Entry* RtlInterlockedPopEntrySList(List*);

static List list, bad;
static volatile u32 stop;
static u8* arena;  // each page is used once, then given back: what was taken stays gone
static volatile long next_page;
enum { THREADS = 16, PAGES = 1 << 20 };
static Entry* fresh(void) {
    long i = __atomic_fetch_add(&next_page, 1, __ATOMIC_RELAXED);
    return i < PAGES ? VirtualAlloc(arena + i * 4096ull, 4096, 0x1000, 4) : 0;
}
// More threads than processors, so that one is interrupted now and then between finding an entry and reading it.
static u32 worker(void* what) {
    u32 taken = 0;
    while (!stop) {
        Entry* e = RtlInterlockedPopEntrySList(&list);
        if (!e) continue;
        if (++taken % 8 == 0) {
            VirtualFree(e, 4096, 0x4000);
            if (!(e = fresh())) break;
        }
        RtlInterlockedPushEntrySList(&list, e);
    }
    return taken;
}

void start(void) {
    HANDLE t[THREADS];
    u32 n = 0, all = 0;
    arena = VirtualAlloc(0, PAGES * 4096ull, 0x2000, 4);
    RtlInitializeSListHead(&list);
    for (int i = 0; i < 4; ++i) RtlInterlockedPushEntrySList(&list, fresh());
    for (int i = 0; i < THREADS; ++i) t[i] = CreateThread(0, 0, worker, 0, 0, 0);
    WaitForSingleObject(t[0], 8000);
    stop = 1;
    for (int i = 0; i < THREADS; ++i) {
        WaitForSingleObject(t[i], 10000);
        GetExitCodeThread(t[i], &n);
        all += n;
    }
    say("sixteen threads: %s\n", all > 10000 ? "more than 10000 taken" : "TOO FEW");
    // An entry that never was there is no race, but an error: the program gets the exception, and nobody catches it.
    RtlInitializeSListHead(&bad);
    RtlInterlockedPushEntrySList(&bad, VirtualAlloc(0, 4096, 0x3000, 4));
    VirtualFree((void*)(bad.b & ~15ull), 0, 0x8000);
    say("an entry that is not there:\n");
    RtlInterlockedPopEntrySList(&bad);
    say("was taken\n");
    ExitProcess(0);
}
