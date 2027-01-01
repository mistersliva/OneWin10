// What a function has to find again after every call: x19 to x29, sp and d8 to d15; in 32-bit code (arm32/saved32.c, which
// is this file once more) r4 to r11, sp and d8 to d15. They get known values around each kind of way into the kernel and
// back: a service, one that waits, the first window call of a thread, one from which the kernel calls the program, and
// again from there, an APC, an exception, a longer stack, and another thread that stops this one anywhere.
// link: kernelbase.dll ntdll.dll minuser.dll win32u.dll
#include "test.h"
typedef __SIZE_TYPE__ word;

#ifdef __aarch64__
enum { COUNT = 11, FIRST = 19, PC_STEP = 4 };
static const char kLetter = 'x';
typedef struct { u32 flags, cpsr; u64 x[31], sp, pc; u8 rest[0x390 - 0x110]; } __attribute__((aligned(16))) Registers;
enum { ALL_REGISTERS = 0x400007 };
#else
enum { COUNT = 8, FIRST = 4, PC_STEP = 2 };
static const char kLetter = 'r';
typedef struct { u32 flags, r[13], sp, lr, pc, cpsr, fpscr, pad; u64 d[32]; u32 debug[20]; } __attribute__((aligned(8))) Registers;
enum { ALL_REGISTERS = 0x200007 };
#endif
typedef struct { u32 code, flags; void* next; word address; u32 count; word info[15]; } Record;
typedef struct { Record* record; Registers* registers; } Pointers;
typedef struct { word fn, args[12], result, sp[2], want[COUNT], got[COUNT]; u64 dwant[8], dgot[8]; } Guard;
void guarded(Guard*);  // calls fn(args...) with want and dwant in the registers, and writes down what is there afterwards
word spin(word n);     // counts to nothing: nowhere near the kernel
word stop(void);       // a breakpoint
void clobber(void);    // from the kernel: leaves nothing in any register, and goes back there

#ifdef __aarch64__
_Static_assert(__builtin_offsetof(Guard, want) == 0x80 && __builtin_offsetof(Guard, got) == 0xD8 && __builtin_offsetof(Guard, dwant) == 0x130 &&
               __builtin_offsetof(Guard, dgot) == 0x170, "guarded");
__asm__(
    ".text\n.p2align 2\n.globl guarded\nguarded:\n"
    "sub sp, sp, #0xE0\n stp x29, x30, [sp, #0xD0]\n stp x19, x20, [sp, #0x40]\n stp x21, x22, [sp, #0x50]\n stp x23, x24, [sp, #0x60]\n"
    "stp x25, x26, [sp, #0x70]\n stp x27, x28, [sp, #0x80]\n stp d8, d9, [sp, #0x90]\n stp d10, d11, [sp, #0xA0]\n stp d12, d13, [sp, #0xB0]\n"
    "stp d14, d15, [sp, #0xC0]\n str x0, [sp, #0x30]\n mov x9, sp\n str x9, [x0, #0x70]\n"
    "ldp x10, x11, [x0, #0x48]\n stp x10, x11, [sp]\n ldp x10, x11, [x0, #0x58]\n stp x10, x11, [sp, #0x10]\n mov x16, x0\n"
    "ldp x19, x20, [x16, #0x80]\n ldp x21, x22, [x16, #0x90]\n ldp x23, x24, [x16, #0xA0]\n ldp x25, x26, [x16, #0xB0]\n ldp x27, x28, [x16, #0xC0]\n"
    "ldr x29, [x16, #0xD0]\n ldr d8, [x16, #0x130]\n ldr d9, [x16, #0x138]\n ldr d10, [x16, #0x140]\n ldr d11, [x16, #0x148]\n ldr d12, [x16, #0x150]\n"
    "ldr d13, [x16, #0x158]\n ldr d14, [x16, #0x160]\n ldr d15, [x16, #0x168]\n"
    "ldp x0, x1, [x16, #8]\n ldp x2, x3, [x16, #0x18]\n ldp x4, x5, [x16, #0x28]\n ldp x6, x7, [x16, #0x38]\n ldr x17, [x16]\n blr x17\n"
    "ldr x16, [sp, #0x30]\n str x0, [x16, #0x68]\n mov x9, sp\n str x9, [x16, #0x78]\n"
    "stp x19, x20, [x16, #0xD8]\n stp x21, x22, [x16, #0xE8]\n stp x23, x24, [x16, #0xF8]\n stp x25, x26, [x16, #0x108]\n stp x27, x28, [x16, #0x118]\n"
    "str x29, [x16, #0x128]\n str d8, [x16, #0x170]\n str d9, [x16, #0x178]\n str d10, [x16, #0x180]\n str d11, [x16, #0x188]\n str d12, [x16, #0x190]\n"
    "str d13, [x16, #0x198]\n str d14, [x16, #0x1A0]\n str d15, [x16, #0x1A8]\n"
    "ldp d14, d15, [sp, #0xC0]\n ldp d12, d13, [sp, #0xB0]\n ldp d10, d11, [sp, #0xA0]\n ldp d8, d9, [sp, #0x90]\n ldp x27, x28, [sp, #0x80]\n"
    "ldp x25, x26, [sp, #0x70]\n ldp x23, x24, [sp, #0x60]\n ldp x21, x22, [sp, #0x50]\n ldp x19, x20, [sp, #0x40]\n ldp x29, x30, [sp, #0xD0]\n"
    "add sp, sp, #0xE0\n ret\n"
    ".globl spin\nspin:\n subs x0, x0, #1\n b.ne spin\n ret\n"
    ".globl stop\nstop:\n brk #0xF000\n mov x0, #7\n ret\n"
    ".globl clobber\nclobber:\n mov x19, #-1\n mov x20, x19\n mov x21, x19\n mov x22, x19\n mov x23, x19\n mov x24, x19\n mov x25, x19\n mov x26, x19\n"
    "mov x27, x19\n mov x28, x19\n mov x29, x19\n fmov d8, x19\n fmov d9, x19\n fmov d10, x19\n fmov d11, x19\n fmov d12, x19\n fmov d13, x19\n"
    "fmov d14, x19\n fmov d15, x19\n mov x0, #0\n mov x1, #0\n mov x2, #0\n adrp x9, __imp_NtCallbackReturn\n"
    "ldr x9, [x9, :lo12:__imp_NtCallbackReturn]\n blr x9\n brk #1\n");
#else
_Static_assert(__builtin_offsetof(Guard, want) == 0x40 && __builtin_offsetof(Guard, got) == 0x60 && __builtin_offsetof(Guard, dwant) == 0x80 &&
               __builtin_offsetof(Guard, dgot) == 0xC0, "guarded");
__asm__(
    ".syntax unified\n.text\n.thumb\n.p2align 2\n.globl guarded\n.thumb_func\nguarded:\n"
    "push {r4-r11, lr}\n vpush {d8-d15}\n sub sp, sp, #0x2C\n str r0, [sp, #0x28]\n mov r1, sp\n str r1, [r0, #0x38]\n"
    "add r1, r0, #0x14\n ldm r1, {r4-r11}\n mov r1, sp\n stm r1, {r4-r11}\n add r1, r0, #0x80\n vldm r1, {d8-d15}\n mov r12, r0\n"
    "add r1, r0, #0x40\n ldm r1, {r4-r11}\n ldrd r0, r1, [r12, #4]\n ldrd r2, r3, [r12, #0xC]\n ldr lr, [r12]\n blx lr\n"
    "ldr r12, [sp, #0x28]\n str r0, [r12, #0x34]\n mov r1, sp\n str r1, [r12, #0x3C]\n add r1, r12, #0x60\n stm r1, {r4-r11}\n"
    "add r1, r12, #0xC0\n vstm r1, {d8-d15}\n add sp, sp, #0x2C\n vpop {d8-d15}\n pop {r4-r11, pc}\n"
    ".globl spin\n.thumb_func\nspin:\n subs r0, r0, #1\n bne spin\n bx lr\n"
    ".globl stop\n.thumb_func\nstop:\n udf #0xFE\n movs r0, #7\n bx lr\n");
#endif

typedef word (*Proc)(HANDLE, u32, word, word);
typedef struct { u32 size, style; Proc proc; i32 extra, window_extra; HANDLE instance, icon, cursor, brush; const u16 *menu, *name; HANDLE small; } Class;
typedef struct { HANDLE window; u32 message; word wp, lp; u32 time; i32 x, y; u32 more[2]; } Message;
IMPORT u16 RegisterClassExW(const Class*);
IMPORT HANDLE CreateWindowExW(u32, const u16*, const u16*, u32, i32, i32, i32, i32, HANDLE, HANDLE, HANDLE, void*);
IMPORT word DefWindowProcW(HANDLE, u32, word, word);
IMPORT int GetMessageW(Message*, HANDLE, u32, u32);
IMPORT int PeekMessageW(Message*, HANDLE, u32, u32, u32);
IMPORT word DispatchMessageW(const Message*);
IMPORT word SendMessageW(HANDLE, u32, word, word);
IMPORT int PostMessageW(HANDLE, u32, word, word);
IMPORT int EnumDisplayMonitors(HANDLE, const void*, int (*)(HANDLE, HANDLE, i32*, word), word);
IMPORT HANDLE CreateThread(void*, word, u32 (*)(void*), void*, u32, u32*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int CloseHandle(HANDLE);
IMPORT u32 SleepEx(u32, int);
IMPORT u32 QueueUserAPC(void (*)(word), HANDLE, word);
IMPORT u32 SuspendThread(HANDLE);
IMPORT u32 ResumeThread(HANDLE);
IMPORT int GetThreadContext(HANDLE, Registers*);
IMPORT int SetThreadContext(HANDLE, const Registers*);
IMPORT int DuplicateHandle(HANDLE, HANDLE, HANDLE, HANDLE*, u32, int, u32);
IMPORT void* AddVectoredExceptionHandler(u32, i32 (*)(Pointers*));
IMPORT void RaiseException(u32, u32, u32, const word*);
IMPORT u32 NtQueryInformationProcess(HANDLE, u32, void*, u32, u32*);
IMPORT u32 NtDelayExecution(u8, const i64*);
IMPORT u32 NtYieldExecution(void);
IMPORT u32 NtCallbackReturn(void*, u32, u32);
IMPORT u32 NtUserEnumDisplayMonitors(HANDLE, const void*, void*, word);

#define SELF ((HANDLE)(word)-1)
#define MY_THREAD ((HANDLE)(word)-2)

// Calls fn and returns which registers were wrong afterwards: a bit each, sp above the others, d8 to d15 above that.
static u32 call(word* result, const void* fn, int n, const word* args) {
    static volatile u32 g_seed;
    Guard g;
    memset(&g, 0, sizeof g);
    const u32 seed = __atomic_add_fetch(&g_seed, 1, __ATOMIC_RELAXED) * 0x9E3779B1u;
    g.fn = (word)fn;
    for (int i = 0; i < n; ++i) g.args[i] = args[i];
    for (int i = 0; i < COUNT; ++i) g.want[i] = (word)(((u64)(seed ^ (u32)i * 0x01010101u) << 32) | (seed + (u32)i * 0x11111111u));
    for (int i = 0; i < 8; ++i) g.dwant[i] = (u64)(seed + (u32)i) << 32 | (seed ^ (u32)i);
    guarded(&g);
    u32 wrong = g.sp[0] != g.sp[1] ? 1u << COUNT : 0;
    for (int i = 0; i < COUNT; ++i) wrong |= (u32)(g.got[i] != g.want[i]) << i;
    for (int i = 0; i < 8; ++i) wrong |= (u32)(g.dgot[i] != g.dwant[i]) << (COUNT + 1 + i);
    *result = g.result;
    return wrong;
}
#define CALL(result, fn, ...) call(result, (const void*)(fn), sizeof((word[]){__VA_ARGS__}) / sizeof(word), (const word[]){__VA_ARGS__})

static u32 g_bad;
static void tell(const char* what, u32 wrong, int right) {
    say("%s: ", what);
    if (!wrong) say("kept");
    else say("LOST");
    for (int i = 0; i < COUNT + 9; ++i) {
        if (!(wrong >> i & 1)) continue;
        if (i == COUNT) say(" sp");
        else {
            const char t[3] = {' ', i < COUNT ? kLetter : 'd', 0};
            say("%s%d", t, i < COUNT ? FIRST + i : 8 + i - COUNT - 1);
        }
    }
    say(right ? "\n" : ", and the result is WRONG\n");
    if (wrong || !right) ++g_bad;
}

static HANDLE g_window;
static u32 g_wrong;  // inside of something else
static word proc(HANDLE w, u32 m, word wp, word lp) {
    if (m == 0x401) return wp * 2;
    if (m == 0x402) {  // itself again, down to nothing
        word r = 0;
        if (wp) g_wrong |= CALL(&r, SendMessageW, (word)w, 0x402, wp - 1, 0);
        return r + 1;
    }
    return DefWindowProcW(w, m, wp, lp);
}
static u32 g_monitors;
static int monitor(HANDLE m, HANDLE dc, i32* rect, word depth) {
    word r = 1;
    ++g_monitors;
    if (depth) g_wrong |= CALL(&r, EnumDisplayMonitors, 0, 0, (word)monitor, depth - 1);
    return (int)r;
}
static u32 g_routines;
static void routine(word depth) {
    word r;
    ++g_routines;
    if (!depth) return;
    QueueUserAPC(routine, MY_THREAD, depth - 1);
    g_wrong |= CALL(&r, SleepEx, 0, 1);  // an APC inside an APC
}
static u32 g_exceptions;
static i32 handler(Pointers* p) {
    ++g_exceptions;
    if (p->record->code == 0x80000003) p->registers->pc += PC_STEP;
    else if (p->record->code != 0xE0000001) return 0;
    return -1;
}
static __attribute__((noinline)) word deep(word n) {
    volatile char b[3000];
    b[n] = (char)n;
    return n ? deep(n - 1) + 1 + (word)(b[n] != (char)n) : 0;
}

// Each is the first of its kind that a new thread does.
static u32 thread(void* which) {
    word r = 0;
    Message m;
    i64 ms = -10000;
    u32 wrong = 0;
    g_wrong = 0;
    switch ((int)(word)which) {
        case 0: wrong = CALL(&r, PeekMessageW, (word)&m, 0, 0, 0, 0); return tell("first window call, a question", wrong, r == 0), 0;
        case 1: wrong = CALL(&r, CreateWindowExW, 0, (word)L"Saved", (word)L"", 0, 0, 0, 10, 10, 0, 0, 0, 0); return tell("first window call, a window", wrong, r != 0), 0;
        case 2: wrong = CALL(&r, SendMessageW, (word)g_window, 0x401, 21, 0); return tell("first window call, a message to another thread", wrong, r == 42), 0;
        case 3:
            g_monitors = 0;
            wrong = CALL(&r, EnumDisplayMonitors, 0, 0, (word)monitor, 0);
            return tell("first window call, with a callback", wrong, r && g_monitors == 1), 0;
        case 4:
            g_monitors = 0;
            wrong = CALL(&r, EnumDisplayMonitors, 0, 0, (word)monitor, 5);
            return tell("callbacks inside callbacks", wrong | g_wrong, r && g_monitors == 6), 0;
        case 5: wrong = CALL(&r, deep, 200); return tell("a stack that gets longer", wrong, r == 200), 0;
        case 6:
            for (int i = 0; i < 20; ++i) wrong |= CALL(&r, NtDelayExecution, 0, (word)&ms), wrong |= CALL(&r, NtYieldExecution, 0);
            return tell("services that wait", wrong, 1), 0;
#ifdef __aarch64__
        case 7: {  // in place of MinUser.dll's
            word teb;
            __asm__("mov %0, x18" : "=r"(teb));
            word* peb = *(word**)(teb + 0x60);
            static word table[128];
            memcpy(table, (void*)peb[0x58 / 8], sizeof table);
            word old = peb[0x58 / 8];
            table[1] = (word)clobber;
            peb[0x58 / 8] = (word)table;
            wrong = CALL(&r, NtUserEnumDisplayMonitors, 0, 0, 1, 0);
            peb[0x58 / 8] = old;
            return tell("a callback that leaves nothing in any register", wrong, 1), 0;
        }
#endif
    }
    return 0;
}

static volatile u32 g_go, g_rounds, g_wrong_result;
static u32 victim(void* which) {
    u32 wrong = 0;
    word r;
    u32 pid[12];
    i64 ms = -1000;  // 0.1 ms
    while (g_go) {
        switch ((int)(word)which) {
            case 0: wrong |= CALL(&r, spin, 100000); g_wrong_result |= r != 0; break;
            case 1: wrong |= CALL(&r, NtQueryInformationProcess, (word)SELF, 0, (word)pid, sizeof(word) * 6, 0); g_wrong_result |= r != 0; break;
            case 2: wrong |= CALL(&r, NtDelayExecution, 0, (word)&ms); g_wrong_result |= r != 0; break;
            case 3: wrong |= CALL(&r, EnumDisplayMonitors, 0, 0, (word)monitor, 1); g_wrong_result |= r != 1; break;
        }
        ++g_rounds;
    }
    return wrong;
}
IMPORT int GetExitCodeThread(HANDLE, u32*);
static void stopped(const char* what, int which, int set) {
    static Registers now;
    g_go = 1, g_rounds = 0, g_wrong_result = 0, g_wrong = 0;
    HANDLE t = CreateThread(0, 0, victim, (void*)(word)which, 0, 0);
    int bad = 0;
    while (!g_rounds) SleepEx(1, 0);
    for (int i = 0; i < 300; ++i) {
        if (SuspendThread(t) == ~0u) ++bad;
        if (i & 1) {
            memset(&now, 0, sizeof now);
            now.flags = ALL_REGISTERS;
            if (!GetThreadContext(t, &now)) ++bad;
            if (set && !SetThreadContext(t, &now)) ++bad;
        }
        ResumeThread(t);
        if (!(i & 15)) SleepEx(1, 0);
    }
    g_go = 0;
    u32 wrong = 0;
    if (WaitForSingleObject(t, 5000)) say("it does not end, "), ++bad;
    GetExitCodeThread(t, &wrong);
    CloseHandle(t);
    tell(what, wrong | g_wrong, !bad && !g_wrong_result);
}

static u32 rest(void* none) {
    word r;
    u32 wrong;
    static const int kinds = sizeof(word) == 8 ? 8 : 7;
    for (int i = 0; i < kinds; ++i) {
        HANDLE t = CreateThread(0, 0, thread, (void*)(word)i, 0, 0);
        if (WaitForSingleObject(t, 5000)) say("%d does not end\n", i);
        CloseHandle(t);
    }
    g_wrong = g_routines = 0;
    QueueUserAPC(routine, MY_THREAD, 0);
    wrong = CALL(&r, SleepEx, 1000, 1);
    tell("an APC", wrong, r == 0xC0 && g_routines == 1);
    g_wrong = g_routines = 0;
    QueueUserAPC(routine, MY_THREAD, 4);
    wrong = CALL(&r, SleepEx, 1000, 1);
    tell("APCs inside APCs", wrong | g_wrong, r == 0xC0 && g_routines == 5);
    AddVectoredExceptionHandler(1, handler);
    wrong = CALL(&r, RaiseException, 0xE0000001, 0, 0, 0);
    tell("an exception", wrong, g_exceptions == 1);
    wrong = CALL(&r, stop, 0);
    tell("a breakpoint", wrong, g_exceptions == 2 && r == 7);
    stopped("suspended in its own code", 0, 0);
    stopped("suspended in services", 1, 0);
    stopped("suspended in a wait", 2, 0);
    stopped("suspended in callbacks", 3, 0);
    stopped("registers read and written in its own code", 0, 1);
    stopped("registers read and written in services", 1, 1);
    stopped("registers read and written in a wait", 2, 1);
    stopped("registers read and written in callbacks", 3, 1);
    PostMessageW(g_window, 0x12, 0, 0);
    return 0;
}

void start(void) {
    word r;
    u32 info[12], wrong = CALL(&r, NtQueryInformationProcess, (word)SELF, 0, (word)info, sizeof(word) * 6, 0);
    tell("a service", wrong, r == 0);
    Class k = {sizeof k, 0, proc};
    k.name = L"Saved";
    RegisterClassExW(&k);
    g_window = CreateWindowExW(0, k.name, L"", 0, 0, 0, 10, 10, 0, 0, 0, 0);
    wrong = CALL(&r, SendMessageW, (word)g_window, 0x401, 21, 0);
    tell("a message to itself", wrong, r == 42);
    g_wrong = 0;
    wrong = CALL(&r, SendMessageW, (word)g_window, 0x402, 10, 0);
    tell("messages inside messages", wrong | g_wrong, r == 11);
    HANDLE t = CreateThread(0, 0, rest, 0, 0, 0);
    Message m;
    wrong = 0;
    for (;;) {
        wrong |= CALL(&r, GetMessageW, (word)&m, 0, 0, 0);
        if ((int)r <= 0) break;
        DispatchMessageW(&m);
    }
    WaitForSingleObject(t, 5000);
    tell("waiting for messages", wrong, (int)r == 0);
    say("%d wrong\n", g_bad);
    ExitProcess(g_bad != 0);
}
