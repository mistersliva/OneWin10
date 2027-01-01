// What Windows cannot do without (ProcessBreakOnTermination, ThreadBreakOnTermination): when it ends, the session ends
// and starts again. run.sh looks at the log and at whether this program came to its last line.
//   critical HOW: a process of its own does HOW: "process", "thread" or "asked" end something critical, "undone" was
//   critical before, "shutdown" is critical while Windows shuts down in an orderly way.
// link: kernelbase.dll ntdll.dll
#include "test.h"

typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;
IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT int TerminateProcess(HANDLE, u32);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT void Sleep(u32);
IMPORT i32 NtSetInformationProcess(HANDLE, u32, void*, u32);
IMPORT i32 NtQueryInformationProcess(HANDLE, u32, void*, u32, u32*);
IMPORT i32 NtSetInformationThread(HANDLE, u32, void*, u32);
IMPORT i32 RtlAdjustPrivilege(u32, int, int, u8*);
IMPORT i32 NtShutdownSystem(u32);

#define SELF ((HANDLE)-1)
enum { PROCESS_CLASS = 0x1D, THREAD_CLASS = 0x12, DEBUG = 20 };

static int has(const u16* s, const char* w) {
    for (; *s; ++s) {
        int i = 0;
        while (w[i] && s[i] == (u8)w[i]) ++i;
        if (!w[i]) return 1;
    }
    return 0;
}
static i32 critical(u32 on) { return NtSetInformationProcess(SELF, PROCESS_CLASS, &on, 4); }

static u32 short_thread(void* unused) {
    u32 on = 1;
    say("critical thread: %x\n", NtSetInformationThread((HANDLE)-2, THREAD_CLASS, &on, 4));
    return 5;
}

static void child(const u16* line) {
    u8 was;
    u32 value = 7;
    if (has(line, " undone")) {
        RtlAdjustPrivilege(DEBUG, 0, 0, &was);
        say("critical without the privilege: %x\n", critical(1));
    }
    say("the privilege: %x\n", RtlAdjustPrivilege(DEBUG, 1, 0, &was));
    if (has(line, " thread")) {
        WaitForSingleObject(CreateThread(0, 0, short_thread, 0, 0, 0), 5000);
        Sleep(3000);
        ExitProcess(0);
    }
    say("critical: %x\n", critical(1));
    NtQueryInformationProcess(SELF, PROCESS_CLASS, &value, 4, 0);
    say("critical is %d\n", value);
    if (has(line, " undone")) say("critical no more: %x\n", critical(0));
    if (has(line, " asked")) Sleep(10000);
    if (has(line, " shutdown")) NtShutdownSystem(0);
    ExitProcess(3);
}

void start(void) {
    static u16 self[260], line[600];
    const u16* mine = GetCommandLineW();
    if (has(mine, " child")) child(mine);
    GetModuleFileNameW(0, self, 260);
    STARTUP s = {sizeof s};
    STARTED p;
    int n = 0;
    for (const u16* c = mine; *c; ++c) line[n++] = *c;
    for (const u16* c = L" child"; *c; ++c) line[n++] = *c;
    if (!CreateProcessW(self, line, 0, 0, 1, 0, 0, 0, &s, &p)) say("CreateProcess: error %d\n", GetLastError());
    if (has(mine, " asked")) Sleep(1000), TerminateProcess(p.process, 9);
    WaitForSingleObject(p.process, 5000);
    Sleep(2000);
    say("the session goes on\n");
    ExitProcess(0);
}
