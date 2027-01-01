// Named objects that come and go: threads of two processes open and close the same few, all the time. An object goes with
// its last handle, and that moment is when another thread makes or opens it again.
// link: ntdll.dll kernelbase.dll
#include "test.h"

typedef struct { u32 size; u16 *reserved, *desktop, *title; u32 x[8]; u16 show, cb; void* r2; HANDLE in, out, err; } Startup;
typedef struct { HANDLE process, thread; u32 pid, tid; } ProcessInfo;
IMPORT HANDLE CreateThread(void*, u64, u32 (*)(void*), void*, u32, u32*);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT HANDLE CreateSemaphoreW(void*, i32, i32, const u16*);
IMPORT u32 NtCreateJobObject(HANDLE*, u32, void*);
IMPORT u32 NtSetInformationJobObject(HANDLE, u32, void*, u32);
IMPORT u32 NtClose(HANDLE);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, Startup*, ProcessInfo*);
IMPORT int GetExitCodeProcess(HANDLE, u32*);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT u16* GetCommandLineW(void);

typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 size; HANDLE root; const String* name; u32 attributes; void *sd, *qos; } Attributes;

#define THREADS 6
#define ROUNDS 15000
static volatile u32 bad;

static u32 busy(void* arg) {
    static const u16 job[] = L"\\BaseNamedObjects\\cells-job";
    const String name = {sizeof job - 2, sizeof job, job};
    Attributes a = {sizeof a, 0, &name, 0x80};  // OBJ_OPENIF
    for (u32 i = 0; i < ROUNDS; ++i) {
        HANDLE h = 0, e = CreateEventW(0, 1, 0, i & 1 ? L"cells-event" : L"cells-other"), s = CreateSemaphoreW(0, 0, 9, L"cells-semaphore");
        u32 ui = 1, r = NtCreateJobObject(&h, 0x1F003F, &a);
        if (!e || !s || r >> 30 == 3 || NtSetInformationJobObject(h, 4 /*UI limits*/, &ui, 4)) ++bad;
        NtClose(h), NtClose(e), NtClose(s);
    }
    return 0;
}

static u32 all(void) {
    HANDLE t[THREADS];
    for (u32 i = 0; i < THREADS; ++i) t[i] = CreateThread(0, 0, busy, 0, 0, 0);
    for (u32 i = 0; i < THREADS; ++i)
        if (WaitForSingleObject(t[i], 60000)) return 99;
    return bad;
}

void start(void) {
    const u16* line = GetCommandLineW();
    while (line[1]) ++line;
    if (*line == 'N') ExitProcess(all());
    say("one process: %d wrong\n", all());
    static u16 child[] = L"C:\\t\\cells.exe N";
    Startup si = {sizeof si};
    ProcessInfo p;
    u32 code = 98;
    if (!CreateProcessW(0, child, 0, 0, 0, 0, 0, L"C:\\", &si, &p)) say("no child\n");
    say("one of two: %d wrong\n", all());
    WaitForSingleObject(p.process, 60000);
    GetExitCodeProcess(p.process, &code);
    say("the other: %d wrong\n", code);
    ExitProcess(0);
}
