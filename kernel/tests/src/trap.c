// What the kernel delivers to a program by itself: exceptions of the processor, breakpoints, guard pages and
// asynchronous procedure calls, and the frame that a callback from the kernel leaves. The frame it puts on the stack for ntdll differs between builds.
// link: kernelbase.dll ntdll.dll
#include "test.h"

typedef struct { u32 code, flags; void* next; u64 address; u32 count, pad; u64 info[15]; } Record;
typedef struct { u32 flags, cpsr; u64 x[31], sp, pc; } Registers;  // the start of a CONTEXT
typedef struct { Record* record; Registers* registers; } Pointers;
typedef struct { u64 internal, high; u32 offset, offset_high; HANDLE event; } Overlapped;

IMPORT void* AddVectoredExceptionHandler(u32, i32 (*)(Pointers*));
IMPORT u32 RemoveVectoredExceptionHandler(void*);
IMPORT void* VirtualAlloc(void*, u64, u32, u32);
IMPORT u32 QueueUserAPC(void (*)(u64), HANDLE, u64);
IMPORT HANDLE GetCurrentThread(void);
IMPORT u32 SleepEx(u32, int);
IMPORT HANDLE CreateWaitableTimerW(void*, int, const u16*);
IMPORT int SetWaitableTimer(HANDLE, const i64*, i32, void (*)(void*, u32, u32), void*, int);
IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT int ReadFileEx(HANDLE, void*, u32, Overlapped*, void (*)(u32, u32, Overlapped*));

IMPORT u32 DbgPrint(const char*, ...);
IMPORT void KiUserCallbackDispatcher(void);
IMPORT void* RtlLookupFunctionEntry(u64, u64*, void*);
IMPORT void* RtlVirtualUnwind(u32, u64, u64, void*, void*, void**, u64*, void*);

static volatile i32 calls, last, fired, read;

static void user_apc(u64 argument) { last = (i32)argument; ++calls; }
static void timer_apc(void* argument, u32 low, u32 high) { ++*(volatile i32*)argument; }
static void read_apc(u32 error, u32 bytes, Overlapped* o) { read = (i32)bytes; }

static i32 handler(Pointers* p) {
    Record* r = p->record;
    say("  %x at the instruction: %s\n", r->code, r->address == p->registers->pc ? "yes" : "NO");
    if (r->code != 0x80000001) p->registers->pc += 4;  // but for a guard page, go on after the instruction
    return -1;  // EXCEPTION_CONTINUE_EXECUTION
}

// The stack as the kernel leaves it for KiUserCallbackDispatcher (user_callback in trap.cpp), and where ntdll
// finds the caller from it: that is how exceptions and stack traces get past a callback.
static void callback_frame(void) {
    static u64 stack[8] __attribute__((aligned(16)));
    u64 pc = (u64)KiUserCallbackDispatcher + 0x20, base = 0, establisher = 0;  // it has made its call
    stack[3] = 0x3333;                       // the link register of who was called back
    stack[4] = 0x22220, stack[5] = 0x11110;  // its stack pointer and program counter
    static u8 context[0x390] __attribute__((aligned(16)));
    Registers* c = (Registers*)context;
    c->flags = 0x400007;
    c->sp = (u64)stack;
    c->pc = pc;
    void* handler_data = 0;
    void* entry = RtlLookupFunctionEntry(pc, &base, 0);
    RtlVirtualUnwind(0, base, pc, entry, c, &handler_data, &establisher, 0);
    say("behind a callback: pc %p, sp %p, lr %p\n", c->pc, c->sp, c->x[30]);
}

void start(void) {
    callback_frame();
    void* added = AddVectoredExceptionHandler(1, handler);
    say("access violation\n");
    __asm__ volatile("str wzr, [%0]" ::"r"(16ull));
    say("breakpoint\n");
    __asm__ volatile("brk #0xf000");
    say("assertion\n");
    __asm__ volatile("brk #0xf001");
    say("guard page\n");
    volatile u8* page = VirtualAlloc(0, 4096, 0x3000, 0x104);  // PAGE_READWRITE | PAGE_GUARD
    *page = 7;
    say("written: %d\n", *page);
    RemoveVectoredExceptionHandler(added);
    say("debug print: %x\n", DbgPrint("a message from %s\n", "trap.exe"));  // it is in the kernel's log

    QueueUserAPC(user_apc, GetCurrentThread(), 42);
    QueueUserAPC(user_apc, GetCurrentThread(), 43);
    register u64 kept __asm__("x25") = 0x1234567890abcdef;
    __asm__ volatile("" : "+r"(kept));
    u32 woken = SleepEx(1000, 1);
    __asm__ volatile("" : "+r"(kept));
    say("apcs: %d, the last with %d, sleep %x, registers %s\n", calls, last, woken, kept == 0x1234567890abcdef ? "kept" : "LOST");

    HANDLE timer = CreateWaitableTimerW(0, 0, 0);
    i64 due = -100000;  // 10 ms
    SetWaitableTimer(timer, &due, 0, timer_apc, (void*)&fired, 0);
    woken = SleepEx(1000, 1);
    say("timer: %d, sleep %x\n", fired, woken);

    char data[64];
    Overlapped o = {0};
    HANDLE file = CreateFileW((const u16*)L"C:\\Windows\\System32\\ntdll.dll", 0x80000000, 1, 0, 3, 0x40000000, 0);
    int ok = ReadFileEx(file, data, sizeof data, &o, read_apc);
    woken = SleepEx(1000, 1);
    say("read: %d, %d bytes, sleep %x\n", ok, read, woken);
    ExitProcess(0);
}
