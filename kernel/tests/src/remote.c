// The memory of another process: views of a section that its parent makes and takes away before it runs. Windows does
// that with the compatibility data of every app from a package.
// link: kernelbase.dll ntdll.dll
#include "test.h"

typedef struct { u32 size; u16 *reserved, *desktop, *title; u32 a[8]; u16 b[2]; void* c; HANDLE in, out, error; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;
typedef struct { u8* base; u8* allocation; u32 protection, pad; u64 size; u32 state, protect, type, pad2; } INFO;

IMPORT u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT u32 ResumeThread(HANDLE);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT int GetExitCodeProcess(HANDLE, u32*);
IMPORT u64 VirtualQuery(const void*, INFO*, u64);
IMPORT i32 NtCreateSection(HANDLE*, u32, void*, i64*, u32, u32, HANDLE);
IMPORT i32 NtMapViewOfSection(HANDLE, HANDLE, void**, u64, u64, i64*, u64*, u32, u32, u32);
IMPORT i32 NtUnmapViewOfSection(HANDLE, void*);
IMPORT i32 NtQueryInformationProcess(HANDLE, u32, void*, u32, u32*);
IMPORT i32 NtReadVirtualMemory(HANDLE, const void*, void*, u64, u64*);
IMPORT i32 NtAllocateVirtualMemory(HANDLE, void**, u64, u64*, u32, u32);
IMPORT i32 NtTerminateProcess(HANDLE, u32);
IMPORT i32 NtCreateEvent(HANDLE*, u32, void*, u32, u8);

enum { SIZE = 0x40000, PART = 0x10000, READ = 2, WRITE = 4, UNMAP = 2, SUSPENDED = 4, FREE = 0x10000 };
#define SELF ((HANDLE)-1)
#define KEPT ((u8*)0x500000000)
#define GONE ((u8*)0x510000000)

static u32 child(void) {
    INFO i = {0};
    VirtualQuery(GONE, &i, sizeof i);
    if (i.state != FREE) return 2;
    VirtualQuery(KEPT, &i, sizeof i);
    if (i.size != PART || i.protect != READ) return 3;
    return *(u32*)KEPT == 0x1234 ? 77 : 4;
}

static i32 view(HANDLE section, HANDLE process, u8* where, i64 offset, u32 protection, u64* size) {
    void* base = where;
    *size = PART;
    i32 s = NtMapViewOfSection(section, process, &base, 0, 0, &offset, size, UNMAP, 0, protection);
    if (s >= 0 && base != where) say("the view is at %p\n", base);
    return s;
}

void start(void) {
    u16 self[260], line[] = L"remote child", *l = GetCommandLineW();
    u32 n = 0, code = 0;
    while (l[n]) ++n;
    if (n > 5 && l[n - 1] == 'd' && l[n - 5] == 'c') ExitProcess(child());

    HANDLE section;
    i64 whole = SIZE;
    u64 size = 0;
    void* mine = 0;
    say("section: %x\n", NtCreateSection(&section, 0xF001F, 0, &whole, WRITE, 0x8000000, 0));
    say("here: %x\n", NtMapViewOfSection(section, SELF, &mine, 0, 0, 0, &size, UNMAP, 0, WRITE));
    *(u32*)((u8*)mine + PART) = 0x1234;

    STARTUP s = {sizeof s};
    STARTED p;
    GetModuleFileNameW(0, self, 260);
    if (!CreateProcessW(self, line, 0, 0, 0, SUSPENDED, 0, 0, &s, &p)) say("CreateProcess: error %d\n", GetLastError());
    i32 r = view(section, p.process, KEPT, PART, READ, &size);
    say("there: %x, size %x\n", r, (u32)size);
    say("again at the same place: %x\n", view(section, p.process, KEPT, 0, READ, &size));
    say("another one: %x\n", view(section, p.process, GONE, 0, WRITE, &size));
    say("taken away: %x\n", NtUnmapViewOfSection(p.process, GONE));
    say("twice: %x\n", NtUnmapViewOfSection(p.process, GONE));
    ResumeThread(p.thread);
    WaitForSingleObject(p.process, 10000);
    GetExitCodeProcess(p.process, &code);
    say("the child: %d (77: it sees what it should)\n", code);
    say("when it has ended: %x\n", view(section, p.process, KEPT, 0, READ, &size));
    say("no process: %x\n", view(section, (HANDLE)0x7770, KEPT, 0, READ, &size));
    say("the view here is still there: %x\n", *(u32*)((u8*)mine + PART));
    // A handle to something else, and one that is none: programs ask GetLastError() what it was.
    HANDLE event, none = (HANDLE)0x7770, wrong[3];
    u64 times[4], one = 0x1000;
    void* at = 0;
    NtCreateEvent(&event, 0x1F0003, 0, 0, 0);
    wrong[0] = none, wrong[1] = event, wrong[2] = (HANDLE)-2;
    for (u32 i = 0; i < 3; ++i)
        say("%s: its times %x, its memory %x, more of it %x, its end %x\n", i == 0 ? "no handle" : i == 1 ? "an event" : "this thread",
            NtQueryInformationProcess(wrong[i], 4, times, sizeof times, 0), NtReadVirtualMemory(wrong[i], times, times, 8, 0),
            NtAllocateVirtualMemory(wrong[i], &at, 0, &one, 0x1000, WRITE), NtTerminateProcess(wrong[i], 1));
    ExitProcess(0);
}
