// FSCTL_REQUEST_OPLOCK: granted to who has the file alone; who opens it then, in another process, waits until the holder
// has been told and lets go, by an answer, by closing the file or by dying.
// link: kernelbase.dll ntdll.dll
#include "test.h"

typedef struct { u32 status, pad; u64 information; } Status;
typedef struct { u16 length, size; const u16* text; } String;
typedef struct { u32 length; HANDLE root; String* name; u32 attributes; void *sd, *qos; } Attributes;
typedef struct { u32 size; u16 *reserved, *desktop, *title; u32 a[8]; u16 b[2]; void* c; HANDLE in, out, error; } STARTUP;
typedef struct { HANDLE process, thread; u32 pid, tid; } STARTED;
typedef struct { u16 version, length; u32 level, flags; } Request;
typedef struct { u16 version, length; u32 old, now, flags, access; u16 share, pad; } Broken;

IMPORT HANDLE CreateFileW(const u16*, u32, u32, void*, u32, u32, HANDLE);
IMPORT u32 GetFileAttributesW(const u16*);
IMPORT i32 NtFsControlFile(HANDLE, HANDLE, void*, void*, Status*, u32, void*, u32, void*, u32);
IMPORT i32 NtSetInformationFile(HANDLE, Status*, void*, u32, u32);
IMPORT i32 NtOpenFile(HANDLE*, u32, Attributes*, Status*, u32, u32);
IMPORT i32 NtClose(HANDLE);
IMPORT int CancelIoEx(HANDLE, void*);
IMPORT HANDLE CreateEventW(void*, int, int, const u16*);
IMPORT int SetEvent(HANDLE);
IMPORT int ResetEvent(HANDLE);
IMPORT u32 WaitForSingleObject(HANDLE, u32);
IMPORT void Sleep(u32);
IMPORT u16* GetCommandLineW(void);
IMPORT u32 GetModuleFileNameW(HANDLE, u16*, u32);
IMPORT int CreateProcessW(const u16*, u16*, void*, void*, int, u32, void*, const u16*, STARTUP*, STARTED*);
IMPORT int TerminateProcess(HANDLE, u32);

#define FILE_NAME L"C:\\t\\oplock.tmp"
#define OTHER_NAME L"C:\\t\\oplock2.tmp"
enum { READ = 1, HANDLE_ = 2, WRITE = 4, CODE = 0x90240, OVERLAPPED = 0x40000000, ALL = 7 };
enum { GENERIC_READ = (int)0x80000000, GENERIC_WRITE = 0x40000000, DELETE = 0x10000, ATTRIBUTES = 0x80 };

static HANDLE g_event;
static Status g_status;
static Broken g_broken;

static HANDLE open(u32 access, u32 how) { return CreateFileW(FILE_NAME, access, ALL, 0, 3, how, 0); }

static i32 ask(HANDLE f, u32 level, u32 flags) {
    Request r = {1, sizeof r, level, flags};
    g_status.status = 0x103;
    return NtFsControlFile(f, g_event, 0, 0, &g_status, CODE, &r, sizeof r, &g_broken, sizeof g_broken);
}
static int told(u32 ms) { return WaitForSingleObject(g_event, ms) == 0; }
static void broken(void) {
    say("  told: %x, %d bytes, %x is now %x, to answer: %x\n", g_status.status, (u32)g_status.information, g_broken.old, g_broken.now, g_broken.flags);
}

// The other process opens the file as it is told and says when it has it.
static HANDLE g_opened;
static STARTED start_other(const u16* how) {
    u16 path[260], line[8] = L"x ?";
    STARTUP si = {sizeof si};
    STARTED pi = {0};
    line[2] = how[0];
    GetModuleFileNameW(0, path, 260);
    ResetEvent(g_opened);
    CreateProcessW(path, line, 0, 0, 1, 0, 0, 0, &si, &pi);
    return pi;
}
static int opened(u32 ms) { return WaitForSingleObject(g_opened, ms) == 0; }
static void end(STARTED p) { WaitForSingleObject(p.process, 5000), NtClose(p.process), NtClose(p.thread); }

static void other(u16 how) {
    HANDLE f = 0;
    if (how == 'r') f = open((u32)GENERIC_READ, 0);
    if (how == 'w') f = open(GENERIC_WRITE, 0);
    if (how == 'a') f = open(ATTRIBUTES, 0);
    if (how == 'h') {  // holds one, and does not listen
        f = open((u32)GENERIC_READ, OVERLAPPED);
        ask(f, READ | HANDLE_ | WRITE, 1);
    }
    if (how == 'k') {  // knocks, and does not wait
        String name = {0, 0, L"\\??\\" FILE_NAME};
        while (name.text[name.length / 2]) name.length += 2;
        Attributes at = {sizeof at, 0, &name, 0x40, 0, 0};
        Status s;
        for (SetEvent(g_opened);;) if (NtOpenFile(&f, (u32)GENERIC_READ, &at, &s, ALL, 0x100) >= 0) NtClose(f);
    }
    if (f == (HANDLE)-1) say("  the other one cannot open it: %d\n", GetLastError());
    SetEvent(g_opened);
    if (how == 'h') Sleep(20000);
    ExitProcess(0);
}

void start(void) {
    const u16* line = GetCommandLineW();
    g_event = CreateEventW(0, 1, 0, 0);
    g_opened = CreateEventW(0, 1, 0, L"Local\\OplockOpened");
    if (line[0] == 'x') other(line[2]);
    NtClose(CreateFileW(FILE_NAME, GENERIC_WRITE, 0, 0, 2, 0, 0));

    HANDLE f = open((u32)GENERIC_READ, 0);
    say("a synchronous handle: %x\n", ask(f, ALL, 1));
    HANDLE a = open((u32)GENERIC_READ | DELETE, OVERLAPPED);
    say("another one has it open: %x, to read: %x\n", ask(a, ALL, 1), ask(a, READ | HANDLE_, 1));
    say("cancelled: %d", CancelIoEx(a, 0));
    say(", %d, %x\n", told(0), g_status.status);
    NtClose(f);
    f = open(GENERIC_WRITE, 0);
    say("another one writes: %x\n", ask(a, READ | HANDLE_, 1));
    NtClose(f);
    say("wrong level: %x, an answer to nothing: %x\n", ask(a, WRITE, 1), ask(a, 0, 2));

    say("alone: %x\n", ask(a, ALL, 1));
    STARTED p = start_other(L"a");
    say("  who looks at attributes has it: %d, told: %d\n", opened(3000), told(0));
    end(p);
    p = start_other(L"r");
    say("  one that reads: told %d\n", told(3000));
    broken();
    say("  it waits: %d", !opened(100));
    say(", the answer: %x", ask(a, 0, 2));
    say(", it has it: %d\n", opened(3000));
    end(p);

    say("with readers: %x\n", ask(a, READ | HANDLE_, 1));
    p = start_other(L"r");
    say("  one that reads has it: %d, told: %d\n", opened(3000), told(0));
    end(p);
    p = start_other(L"w");
    say("  one that writes: told %d\n", told(3000));
    broken();
    say("  it waits: %d", !opened(100));
    NtClose(a);
    say(", closed, it has it: %d\n", opened(3000));
    end(p);

    a = open((u32)GENERIC_READ | DELETE, OVERLAPPED);
    say("without waiting: %x", ask(a, ALL, 1));
    String name = {0, 0, L"\\??\\" FILE_NAME};
    while (name.text[name.length / 2]) name.length += 2;
    Attributes at = {sizeof at, 0, &name, 0x40, 0, 0};
    Status s = {0};
    i32 r = NtOpenFile(&f, (u32)GENERIC_READ, &at, &s, ALL, 0x100 /* FILE_COMPLETE_IF_OPLOCKED */);
    say(", it is open: %x, told: %d\n", r, told(3000));
    ask(a, 0, 2);
    NtClose(f);

    say("removed when nobody else has it: %x", ask(a, ALL, 1));
    u8 yes = 1;
    say(", %x", NtSetInformationFile(a, &s, &yes, 1, 13));
    NtClose(a);
    say(", the request: %x, there: %d\n", g_status.status, GetFileAttributesW(FILE_NAME) != ~0u);

    NtClose(CreateFileW(FILE_NAME, GENERIC_WRITE, 0, 0, 2, 0, 0));
    STARTED holder = start_other(L"h");
    say("another process holds it: %d", opened(3000));
    p = start_other(L"r");
    say(", one waits: %d", !opened(200));
    TerminateProcess(holder.process, 0);
    say(", the holder is dead, it has it: %d\n", opened(3000));
    end(holder), end(p);

    // While somebody knocks at another file of ours all the time: what closing a file brings has happened when it is closed.
    HANDLE b = open((u32)GENERIC_READ, OVERLAPPED);
    ask(b, ALL, 1);
    p = start_other(L"k");
    opened(3000);
    int open_requests = 0, still_there = 0, refused = 0;
    for (int i = 0; i < 3000; ++i) {
        a = CreateFileW(OTHER_NAME, (u32)GENERIC_READ | DELETE, ALL, 0, 2, OVERLAPPED, 0);
        if (ask(a, ALL, 1) != 0x103) ++refused;
        NtSetInformationFile(a, &s, &yes, 1, 13);
        NtClose(a);
        open_requests += g_status.status != 0x216;
        still_there += GetFileAttributesW(OTHER_NAME) != ~0u;
    }
    say("removed under knocking: %d refused, %d requests still open, %d files still there\n", refused, open_requests, still_there);
    TerminateProcess(p.process, 0), end(p), NtClose(b);
    a = CreateFileW(FILE_NAME, DELETE, ALL, 0, 3, 0x04000000 /* delete on close */, 0);
    NtClose(a);
    ExitProcess(0);
}
