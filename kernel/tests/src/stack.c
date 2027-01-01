// A stack that grows by its guard page: a fiber's, which starts with one page. Touched by the program, by a service
// that writes to a buffer nobody has touched, and used up.
// link: kernelbase.dll ntdll.dll
#include "test.h"

IMPORT void* ConvertThreadToFiber(void*);
IMPORT void* CreateFiberEx(u64 commit, u64 reserve, u32 flags, void (*)(void*), void*);
IMPORT void SwitchToFiber(void*);
IMPORT void* AddVectoredExceptionHandler(u32, i32 (*)(void**));
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int ReadFile(HANDLE, void*, u32, u32*, void*);
IMPORT u32 SetFilePointer(HANDLE, i32, i32*, u32);
IMPORT i32 NtQueryVirtualMemory(HANDLE, const void*, u32, void*, u64, u64*);

static void* g_thread;
static HANDLE g_file;
static u32 g_faults;

static u64 teb(u32 offset) {
    u64 v;
    __asm__ volatile("ldr %0, [x18, %1]" : "=r"(v) : "r"((u64)offset));
    return v;
}
static i32 count(void** pointers) {
    u32 code = *(u32*)pointers[0];
    if (code == 0xC00000FD) {
        say("used up: %x, %d KB of it\n", code, (i32)((teb(8) - teb(0x10)) >> 10));
        ExitProcess(g_faults);
    }
    say("exception %x\n", code);
    ++g_faults;
    return 0;
}

// One page further down with each call; the array stays whole because of KEEP, and nothing touches it before.
#define KEEP(a) __asm__("" : : "r"(a) : "memory")
__declspec(noinline) static u32 walk(u32 n) {
    u8 a[4000];
    KEEP(a);
    a[0] = (u8)n;
    KEEP(a);
    return n ? walk(n - 1) + a[0] : 0;
}
__declspec(noinline) static u32 read(u32 n) {
    u8 a[4000];
    u32 done = 0;
    SetFilePointer(g_file, 0, 0, 0);
    int ok = ReadFile(g_file, a, 4000, &done, 0) && done == 4000 && a[0] == 'M' && a[1] == 'Z';
    return (n ? read(n - 1) : 0) + (u32)ok;
}
__declspec(noinline) static u32 query(u32 n) {
    u64 a[500];
    KEEP(a);
    int ok = NtQueryVirtualMemory((HANDLE)-1, (void*)walk, 0, a, 48, 0) == 0;
    return (n ? query(n - 1) : 0) + (u32)ok;
}
#pragma clang diagnostic ignored "-Winfinite-recursion"
__declspec(noinline) static u32 forever(u32 n) {
    u8 a[4000];
    a[n % 4000] = 1;
    KEEP(a);
    return forever(n + 1) + a[0];
}

static void on_fiber(void* what) {
    u32 before = (u32)((teb(8) - teb(0x10)) >> 10);
    say("starts with %d KB; ", before);
    switch ((u64)what) {
        case 0: say("50 pages down: %d", walk(50)); break;
        case 1: say("read into 50 of 50 untouched pages: %d", read(49)); break;
        case 2: say("a question answered into 50 of 50: %d", query(49)); break;
        case 3: say("\n"); forever(0);
    }
    say("; now at least 196 KB: %d\n", ((teb(8) - teb(0x10)) >> 10) >= 196);
    SwitchToFiber(g_thread);
}

void start(void) {
    AddVectoredExceptionHandler(1, count);
    g_file = CreateFileW(L"C:\\Windows\\System32\\ntdll.dll", 0x80000000, 1, 0, 3, 0, 0);
    g_thread = ConvertThreadToFiber(0);
    for (u64 i = 0; i < 4; ++i) SwitchToFiber(CreateFiberEx(0x1000, 0x80000, 0, on_fiber, (void*)i));
    ExitProcess(100);
}
