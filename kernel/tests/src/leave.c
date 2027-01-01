// Programs that end by themselves while others keep changing an event that they have open: at the very end of a
// process its helper thread is woken again and again, and it takes a lock of the session each time. The lock must not
// stay behind with the process, for then Windows starts again. "leave N": N programs, 100 without it.
// link: kernelbase.dll ntdll.dll
#include "test.h"

typedef struct { u32 cb; void *r, *desktop, *title; u32 x[8]; u16 show, cb2; void* r2; HANDLE in, out, err; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;

IMPORT const u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT int GetExitCodeProcess(HANDLE, u32*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int CloseHandle(HANDLE);
IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT HANDLE OpenEventW(u32, int, const u16*);
IMPORT int SetEvent(HANDLE);
IMPORT int ResetEvent(HANDLE);

enum { kAtOnce = 8, kSetters = 4 };
static const u16 kName[] = L"leave-event";
static volatile u32 g_done;

static u32 set(void* event) {
    while (!g_done) SetEvent(event), ResetEvent(event);
    return 0;
}

void start(void) {
    const u16* line = GetCommandLineW();
    while (*line && *line != ' ') ++line;
    while (*line == ' ') ++line;
    if (*line == '-') ExitProcess(OpenEventW(0x1F0003, 0, kName) ? 7 : 8);  // the handle is left open
    u32 n = 0;
    while (*line >= '0' && *line <= '9') n = n * 10 + *line++ - '0';
    if (!n) n = 100;

    static u16 self[260];
    GetModuleFileNameW(0, self, 260);
    HANDLE event = CreateEventW(0, 1, 0, kName), setter[kSetters], child[kAtOnce] = {0};
    for (int i = 0; i < kSetters; ++i) setter[i] = CreateThread(0, 0, set, event, 0, 0);
    u32 well = 0, badly = 0;
    for (u32 i = 0; i < n + kAtOnce; ++i) {
        HANDLE* c = &child[i % kAtOnce];
        if (*c) {
            u32 code = 0;
            if (WaitForSingleObject(*c, 60000) == 0 && GetExitCodeProcess(*c, &code) && code == 7) ++well;
            else ++badly;
            CloseHandle(*c);
            *c = 0;
        }
        if (i >= n) continue;
        STARTUP s = {.cb = sizeof s};
        STARTED p;
        u16 args[] = L"leave -";
        if (!CreateProcessW(self, args, 0, 0, 0, 0, 0, 0, &s, &p)) { ++badly; continue; }
        CloseHandle(p.thread);
        *c = p.process;
    }
    g_done = 1;
    for (int i = 0; i < kSetters; ++i) WaitForSingleObject(setter[i], 10000);
    say("%d have ended well, %d have not\n", well, badly);
    ExitProcess(0);
}
