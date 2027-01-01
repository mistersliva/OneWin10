// Job objects as the app launcher uses them: limits, the messages to a completion port, freezing, accounting, and
// what each information class refuses.
// link: kernelbase.dll ntdll.dll
#include "test.h"

typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;
typedef struct { u64 user, kernel, period_user, period_kernel; u32 faults, total, active, terminated; } ACCOUNTING;
typedef struct { u32 what; u8 freeze, swap; u16 reserved; u64 filter; } FREEZE;

IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT int TerminateProcess(HANDLE, u32);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int CloseHandle(HANDLE);
IMPORT void Sleep(u32);
IMPORT u32 ResumeThread(HANDLE);
IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT HANDLE CreateFileMappingW(HANDLE, void*, u32, u32, u32, const u16*);
IMPORT void* MapViewOfFile(HANDLE, u32, u32, u32, u64);
IMPORT HANDLE CreateIoCompletionPort(HANDLE, HANDLE, u64, u32);
IMPORT int GetQueuedCompletionStatus(HANDLE, u32*, u64*, u64*, u32);
IMPORT i32 NtCreateJobObject(HANDLE*, u32, void*);
IMPORT i32 NtAssignProcessToJobObject(HANDLE, HANDLE);
IMPORT i32 NtTerminateJobObject(HANDLE, i32);
IMPORT i32 NtIsProcessInJob(HANDLE, HANDLE);
IMPORT i32 NtQueryInformationJobObject(HANDLE, u32, void*, u32, u32*);
IMPORT i32 NtSetInformationJobObject(HANDLE, u32, void*, u32);

long _InterlockedIncrement(volatile long*);
#pragma intrinsic(_InterlockedIncrement)

static int g_failed;
static void expect(const char* what, u32 got, u32 want) {
    if (got == want) return;
    ++g_failed;
    say("FAILED %s: %x, not %x\n", what, got, want);
}
static volatile u32* counters(void) {
    HANDLE m = CreateFileMappingW((HANDLE)-1, 0, 4, 0, 4096, L"job-test");
    return MapViewOfFile(m, 6, 0, 0, 0);
}
static u32 count(void* what) {
    volatile u32* c = counters();
    for (u32 me = (u32)(u64)what;; ++c[me])
        if (me) Sleep(1);  // one in the kernel most of the time, one hardly ever
}
static int start_child(STARTED* p) {
    u16 self[260], line[300];
    STARTUP s = {sizeof s};
    int n = 0;
    GetModuleFileNameW(0, self, 260);
    for (const u16* c = self; *c; ++c) line[n++] = *c;
    for (const u16* c = L" count"; *c; ++c) line[n++] = *c;
    line[n] = 0;
    return CreateProcessW(self, line, 0, 0, 0, 4 /* suspended */, 0, 0, &s, p);
}
// Which of the two threads went on during 100 ms.
static u32 moving(void) {
    volatile u32* c = counters();
    u32 a = c[0], b = c[1];
    Sleep(100);
    return (c[0] != a) | (c[1] != b) << 1;
}
static i32 set(HANDLE j, u32 cls, const void* p, u32 n) { u8 b[0x100]; memcpy(b, p, n); return NtSetInformationJobObject(j, cls, b, n); }
static void next_message(HANDLE port, const char* what, u32 message, u32 pid) {
    u32 m = 0;
    u64 key = 0, whom = 0;
    if (!GetQueuedCompletionStatus(port, &m, &key, &whom, 2000)) m = 0xFFFF;
    expect(what, m, message);
    if (m != 0xFFFF) expect("the key", (u32)key, 0x55), expect("the process of the message", (u32)whom, pid);
}

// Jobs inside each other that tell the same port at the same moment, as those of the resource manager do when an app
// ends: each message comes, once, with its job's key. A job that gets a port tells of those already in it.
enum { JOBS = 6, MEMBERS = 8, ROUNDS = 500 };
static HANDLE g_jobs[JOBS], g_port;
static volatile u32 g_round, g_set;
static u32 connects(void* which) {
    u64 connect[2] = {0x100 + (u64)which, (u64)g_port}, none[2] = {0, 0};
    for (u32 round = 1; round <= ROUNDS; ++round) {
        while (g_round < round) Sleep(0);
        set(g_jobs[(u64)which], 7, none, 16);
        _InterlockedIncrement((volatile long*)&g_set);
        while (g_set < round * JOBS) {}
        set(g_jobs[(u64)which], 7, connect, 16);
    }
    return 0;
}
static void together(void) {
    STARTED p[MEMBERS];
    u32 wrong = 0, missing = 0, heard[JOBS] = {0};
    g_port = CreateIoCompletionPort((HANDLE)-1, 0, 0, 1);
    for (int j = 0; j < JOBS; ++j) NtCreateJobObject(&g_jobs[j], 0x1F003F, 0);
    for (int i = 0; i < MEMBERS; ++i) {
        start_child(&p[i]);
        for (int j = 0; j < JOBS; ++j) expect("a job inside another", NtAssignProcessToJobObject(g_jobs[j], p[i].process), 0);
    }
    for (int j = 0; j < JOBS; ++j) CreateThread(0, 0, connects, (void*)(u64)j, 0, 0);
    for (u32 round = 1; round <= ROUNDS && !missing; ++round) {
        g_round = round;
        for (int i = 0; i < JOBS * MEMBERS; ++i) {
            u32 m = 0;
            u64 key = 0, whom = 0;
            if (!GetQueuedCompletionStatus(g_port, &m, &key, &whom, 2000)) { ++missing; break; }
            if (m != 6 || !whom || key < 0x100 || key >= 0x100 + JOBS) ++wrong;
            else ++heard[key - 0x100];
        }
    }
    expect("messages that no job sent", wrong, 0);
    expect("messages that did not come", missing, 0);
    for (int j = 0; j < JOBS && !missing; ++j) expect("the messages of one", heard[j], ROUNDS * MEMBERS);
    for (int i = 0; i < MEMBERS; ++i) TerminateProcess(p[i].process, 0);
}

void start(void) {
    for (const u16* c = GetCommandLineW(); *c; ++c)
        if (c[0] == ' ' && c[1] == 'c' && c[2] == 'o') {
            CreateThread(0, 0, count, 0, 0, 0);
            count((void*)1);
        }
    HANDLE job = 0;
    u8 b[0x200] = {0};
    u32 n = 0, v;
    u64 q = 0;
    expect("NtCreateJobObject", NtCreateJobObject(&job, 0x1F003F, 0), 0);

    // Lengths and kinds
    expect("a length that is wrong", NtQueryInformationJobObject(job, 9, b, 0x80, &n), 0xC0000004);
    expect("a class that can only be set", NtQueryInformationJobObject(job, 7, b, 0x10, &n), 0xC0000003);
    expect("a class that can only be asked", set(job, 1, b, 0x30), 0xC0000003);
    expect("the limits", NtQueryInformationJobObject(job, 9, b, 0x90, &n), 0);
    expect("their length", n, 0x90);
    expect("the longer form of the limits", NtQueryInformationJobObject(job, 9, b, 0x98, &n), 0);
    memset(b, 0, sizeof b);
    *(u32*)(b + 0x10) = 0x2008;  // KILL_ON_JOB_CLOSE | ACTIVE_PROCESS
    *(u32*)(b + 0x28) = 1;
    expect("setting limits", set(job, 9, b, 0x90), 0);
    memset(b, 0, sizeof b);
    NtQueryInformationJobObject(job, 2, b, 0x40, &n);
    expect("the limits, read back", *(u32*)(b + 0x10), 0x2008);

    // Which messages go to the port
    expect("the first filter", NtQueryInformationJobObject(job, 16, &v, 4, &n), 0), expect("its value", v, 0x3FFE);
    v = 0x10000;
    expect("a filter for messages there are not", set(job, 16, &v, 4), 0xC000000D);
    HANDLE port = CreateIoCompletionPort((HANDLE)-1, 0, 0, 1);
    u64 connect[2] = {0x55, (u64)port};
    expect("a port", set(job, 7, connect, 16), 0);
    expect("a second one", set(job, 7, connect, 16), 0xC000000D);

    STARTED p, other;
    if (!start_child(&p) || !start_child(&other)) { say("CreateProcess: error %d\n", GetLastError()); ExitProcess(1); }
    expect("a process outside", NtIsProcessInJob(p.process, job), 0x123);
    expect("NtAssignProcessToJobObject", NtAssignProcessToJobObject(job, p.process), 0);
    expect("and inside", NtIsProcessInJob(p.process, job), 0x124);
    next_message(port, "the message for it", 6, p.pid);
    expect("one too many", NtAssignProcessToJobObject(job, other.process), 0xC0000044);
    next_message(port, "the message for that", 3, 0);
    NtQueryInformationJobObject(job, 17, &q, 8, &n);
    expect("messages so far", (u32)q, 2);

    // Freezing
    ResumeThread(p.thread);
    for (int i = 0; i < 100 && moving() != 3; ++i) {}
    expect("it runs", moving(), 3);
    FREEZE f = {1, 1};
    expect("freezing", set(job, 18, &f, 16), 0);
    expect("it stands still", moving(), 0);
    expect("freezing it again", set(job, 18, &f, 16), 0xC000000D);
    memset(&f, 0, sizeof f);
    NtQueryInformationJobObject(job, 18, &f, 16, &n);
    expect("it is frozen", f.freeze, 1);
    f.what = 0;
    expect("nothing to change", set(job, 18, &f, 16), 0xC000000D);
    f.what = 1, f.freeze = 0;
    expect("thawing", set(job, 18, &f, 16), 0);
    expect("it runs again", moving(), 3);

    // The processor
    u32 rate[2] = {0, 0};
    expect("no rate control to switch off", set(job, 15, rate, 8), 0xC000000D);
    rate[0] = 1, rate[1] = 5000;
    expect("a rate", set(job, 15, rate, 8), 0);
    rate[1] = 0;
    NtQueryInformationJobObject(job, 15, rate, 8, &n);
    expect("the rate, read back", rate[1], 5000);
    rate[1] = 20000;
    expect("more than there is", set(job, 15, rate, 8), 0xC000000D);

    ACCOUNTING a;
    expect("accounting", NtQueryInformationJobObject(job, 1, &a, sizeof a, &n), 0);
    expect("processes", a.total << 8 | a.active, 0x101);
    expect("it has used the processor", a.user + a.kernel > 0, 1);
    expect("memory", NtQueryInformationJobObject(job, 28, b, 0x28, &n), 0);
    expect("it has some", *(u64*)b > 0 && *(u64*)(b + 8) >= *(u64*)b, 1);
    struct { u32 assigned, listed; u64 ids[4]; } ids;
    expect("the list", NtQueryInformationJobObject(job, 3, &ids, sizeof ids, &n), 0);
    expect("it is in it", (u32)ids.ids[0], p.pid);

    // The end
    f.what = 1, f.freeze = 1;
    set(job, 18, &f, 16);
    expect("ending it while it is frozen", NtTerminateJobObject(job, 9), 0);
    expect("it ends", WaitForSingleObject(p.process, 5000), 0);
    next_message(port, "the message for its end", 7, p.pid);
    next_message(port, "none is left", 4, 0);
    TerminateProcess(other.process, 0);
    WaitForSingleObject(other.process, 5000);
    together();
    say(g_failed ? "%d things failed\n" : "all right\n", g_failed);
    ExitProcess(g_failed ? 1 : 0);
}
